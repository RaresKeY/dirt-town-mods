/* Dirt Town 16-Player Co-op & Stock-Safe Wire Extensions (mp_cap_16p.cpp)
 *
 * Part of multiplayer_optimizations.dll. Expands multiplayer from 4 (stock) /
 * 8 (internal fixed-array ceiling) to 16 players on supported Steam builds, and
 * adds two stock-safe out-of-band wire extensions (>= 0xE0):
 *   - 0xF1 (ExtP2pMaskPacket): full 16-bit direct-P2P connectivity bitmask sync
 *     (including high-byte-only changes for slots 8..15 and periodic status resync)
 *   - 0xF2 (ExtBedSeqHeader): authoritative bed deposit_seq[8..15] broadcast
 *     before pkt 0x08, plus 16-slot BedDepositApply & BedReconcile hooks
 */

#include "mp_cap_16p.h"

namespace {

// Stock addresses and expected bytes for each supported Steam build.
struct MpCapProfile {
    uint32_t admission_cmp;
    uint32_t admission_host_log_arg;
    uint32_t admission_refuse_arg;
    uint32_t remote_right_hand_cmp;
    uint32_t avatar_loop_check;
    uint32_t avatar_loop_exit;
    uint32_t call_set_avatar_name;
    uint32_t set_machine_name;
    size_t avatar_reset_off;
    uint32_t steam_id_write;
    uint32_t steam_id_dup_check;
    uint32_t steam_id_clear;
    uint32_t steam_id_read1;
    uint32_t steam_id_read2_guard;
    uint32_t steam_id_read2;
    uint32_t steam_id_lookup_guard;
    uint32_t steam_id_lookup_cont;
    uint32_t rebuild_roster_trees;
    uint32_t call_rebuild_roster_a;
    uint32_t call_rebuild_roster_b;
    uint32_t destroy_rbtree_nodes;
    uint32_t clone_rbtree;
    uint32_t roster_slot_cmp;
    uint32_t roster_select_tree;
    uint32_t hold_write_guard;
    uint32_t hold_write_store;
    uint32_t clear_player_hold_pairs;
    uint32_t call_clear_hold[4];
    uint32_t hold_hash_call_site;
    uint32_t hold_hash_target;
    uint32_t hold_hp2_site;
    uint32_t hold_hp2_match;
    uint32_t hold_hp3_cmp;
    uint32_t hold_hp3_load;
    uint32_t hold_hp4_step;
    uint32_t hold_hp4_exit;
    uint32_t hold_hp5_step;
    uint32_t hold_hp5_loop;
    uint32_t hold_hp6_dump;
    uint32_t fprintf_fn;
    uint32_t replay_window_accept;
    uint32_t check_replay_ch2_guard;
    uint32_t replay_ch0_check;
    uint32_t replay_ch0_accept;
    uint32_t replay_ch0_reject;
    uint32_t replay_ch0_dup;
    uint32_t replay_ch1_check;
    uint32_t replay_ch1_accept;
    uint32_t replay_ch1_reject;
    uint32_t replay_ch2_check;
    uint32_t replay_ch2_accept;
    uint32_t replay_ch2_reject;
    uint32_t replay_ch3_check;
    uint32_t replay_ch3_accept;
    uint32_t replay_ch3_reject;
    uint32_t remote_grain_guard;
    uint32_t remote_grain_store;
    uint32_t sum_bed_grain_mass;
    uint32_t call_sum_bed_grain[9];
    uint32_t p2p_relayable_table;
    uint32_t compute_p2p_mask;
    uint32_t call_compute_p2p[4];
    uint32_t should_accept_p2p;
    uint32_t send_status_pkt6;
    uint32_t net_recv_dispatch;
    uint32_t bed_deposit_apply_guard;
    uint32_t bed_deposit_apply_accept_cont;
    uint32_t bed_deposit_apply_reject;
    uint32_t bed_reconcile_guard;
    uint32_t bed_reconcile_stock_lo;
    uint32_t bed_reconcile_cont_hi;
    size_t off_world_local_slot;
    uint8_t exp_avatar_loop[10];
    uint8_t exp_sid_write[8];
    uint8_t exp_sid_dup[8];
    uint8_t exp_sid_clear[12];
    uint8_t exp_sid_read1[8];
    uint8_t exp_sid_read2[8];
    uint8_t exp_sid_lookup[9];
    uint32_t exp_sid_lookup_len;
    uint8_t exp_roster_select[12];
    uint8_t exp_hold_store[16];
    uint32_t exp_hold_store_len;
    uint8_t exp_rep0[9];
    uint8_t exp_rep1[9];
    uint8_t exp_rep2[9];
    uint8_t exp_rep3[9];
    uint8_t exp_grain_guard[8];
    uint8_t new_grain_guard[8];
    uint8_t exp_grain_store[24];
    uint8_t exp_net_recv_dispatch[19];
    uint8_t exp_bed_deposit_guard[9];
    uint8_t exp_hp2[14];
    uint8_t exp_hp3_load[8];
    uint8_t exp_hp5_step[13];
    uint8_t exp_hp6_dump[16];
    uint8_t exp_accept_p2p[11];
    uint32_t welcome_slot_guard;
    uint32_t welcome_capacity_log;
    uint32_t peer_identity_slot_guard;
    uint32_t player_ownership_slot_guard;
    uint32_t roster_slot_filters[8];
    uint32_t roster_capacity_warning;
    uint32_t replay_ch0_empty_guard;
    uint8_t exp_admission[4];
    uint8_t new_admission[4];
    uint8_t exp_read2_guard[4];
    uint8_t new_read2_guard[4];
    uint32_t read2_guard_len;
    uint8_t exp_roster_cmp[3];
    uint8_t new_roster_cmp[3];
    uint32_t avatar_loop_len;
    uint8_t exp_empty_replay[9];
    uint8_t new_empty_replay[9];
};

constexpr MpCapProfile kMpCap27700264 = {
    0xB68A7Eu, 0xB6D0ADu, 0xB6D0C3u,
    0xD0B0A6u,
    0xE7CAB4u, 0xE7CE84u, 0xE7CA69u, 0xE18340u, 0xEE50u,
    0xB6D1BBu, 0xB6CDEBu, 0xB59C64u,
    0xC640C0u, 0xF71F40u, 0xF721BBu,
    0u, 0u,
    0xB556F0u, 0xB56533u, 0xB67D28u,
    0xB30B60u, 0xB551D0u, 0xF7202Du, 0xEF2B6Eu,
    0xB6FB49u, 0xB6FB8Bu, 0x114E3C0u,
    {0xB59CDCu, 0xB6101Au, 0xB67BDFu, 0xB6A302u},
    0xD98152u, 0xD73E50u,
    0xEB5FDFu, 0xEB6050u,
    0xEBD244u, 0xEBD190u,
    0xEBDBC8u, 0xEBDC7Au,
    0xF7A496u, 0xF7A370u,
    0x105E918u, 0x1896060u,
    0xB2F100u, 0x103B9DAu,
    0xB7226Fu, 0xB722ABu, 0xB7216Fu, 0xB7255Bu,
    0xB718CDu, 0xB7190Bu, 0xB737EBu,
    0xB72E3Cu, 0xB72E7Au, 0xB73011u,
    0xB73230u, 0xB7326Eu, 0xB7331Fu,
    0xB719B9u, 0xB71C1Fu, 0x10CADE0u,
    {0xC26C3Fu, 0x10A01F0u, 0x10A0D2Cu, 0x10A10AEu, 0x10A142Eu, 0x10A896Eu, 0x10E65D0u, 0x10E6B76u, 0x10E701Du},
    0x1BF5D60u, 0xB3C6D0u, {0xB3C852u, 0xB3CB83u, 0xB78672u, 0xB5080Bu}, 0xB3C7A0u,
    0xB3C870u, 0xB67640u,
    0x10E77C2u, 0x10E782Au, 0x10E7F10u,
    0x10E94A5u, 0x10E94C8u, 0x10E94D2u,
    0x11B14u,
    {0x48u, 0x83u, 0xFFu, 0x08u, 0x0Fu, 0x84u, 0xC6u, 0x03u, 0x00u, 0x00u},
    {0x49u, 0x89u, 0xB4u, 0xC4u, 0x10u, 0x1Eu, 0x01u, 0x00u},
    {0x4Bu, 0x3Bu, 0xB4u, 0xC4u, 0x10u, 0x1Eu, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xEBu, 0x10u, 0x1Eu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x10u, 0x1Eu, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xC6u, 0x10u, 0x1Eu, 0x01u, 0x00u},
    {},
    0u,
    {0x4Cu, 0x8Du, 0xA4u, 0x01u, 0x50u, 0x1Eu, 0x01u, 0x00u},
    {0x89u, 0x54u, 0xC1u, 0x58u, 0x44u, 0x89u, 0x44u, 0xC1u, 0x5Cu},
    9u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xF7u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x15u, 0x1Fu, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0xCCu, 0x01u, 0x00u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xE6u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x10u, 0x0Fu, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x10u, 0x0Fu, 0x00u, 0x00u, 0x0Fu},
    // Build 27700264 grain_store is 25 bytes (uses SIB disp32 on r12); installed from local array.
    {},
    // Build 27700264 net_recv_dispatch is 25 bytes (uses __chkstk); installed from local array.
    {},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x45u, 0x07u, 0x00u, 0x00u},
    {0x8Bu, 0x80u, 0x14u, 0x1Bu, 0x01u, 0x00u, 0x85u, 0xC0u, 0x0Fu, 0x84u, 0x46u, 0x03u, 0x00u, 0x00u},
    {},
    {0x49u, 0x83u, 0xC3u, 0x08u, 0x49u, 0x39u, 0xFBu, 0x0Fu, 0x85u, 0xCDu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x00u, 0x01u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0xA8u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xB63091u, 0xB6375Du, 0xB683FBu, 0xB6F6E8u,
    {0xB34DE3u},
    0xB67AC0u, 0xB67C05u,
    {0x41u, 0x83u, 0xF8u, 0x03u}, {0x41u, 0x83u, 0xF8u, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {}, {}, 10u,
    {},
    {},
};

constexpr MpCapProfile kMpCap27634278 = {
    0xBCBCFEu, 0xBD0725u, 0xBD0753u,
    0xD7B822u,
    0xF1A7AEu, 0xF1A816u, 0xF1A782u, 0xE9DB10u, 0xEEA0u,
    0xBCFC46u, 0xBCF362u, 0xBC3301u,
    0xCC9F00u, 0x102AF40u, 0x102B1F3u,
    0u, 0u,
    0xBA4650u, 0xBBFA73u, 0xBCAF2Eu,
    0xB8D510u, 0xB8D4B0u, 0x102B03Du, 0xF9BBEEu,
    0xBD1FA8u, 0xBD1FDFu, 0x121AF30u,
    {0xBC336Bu, 0xBC4A64u, 0xBCAE0Fu, 0xBCCD9Bu},
    0xE0C09Fu, 0xDE3940u,
    0xF5A93Fu, 0xF5A9B0u,
    0xF61E44u, 0xF61D80u,
    0xF62808u, 0xF62914u,
    0x1031376u, 0x1031250u,
    0x111B3E8u, 0x1970820u,
    0xB8A6B0u, 0x10F1E99u,
    0xBD139Fu, 0xBD13DBu, 0xBD12B2u, 0xBD14ECu,
    0xBD31B1u, 0xBD31EFu, 0xBD3294u,
    0xBD1AFAu, 0xBD1B38u, 0xBD1C98u,
    0xBD2F27u, 0xBD2F65u, 0xBD3013u,
    0xBD331Du, 0xBD3545u, 0x11927A0u,
    {0xC8EE8Fu, 0x1163070u, 0x1165974u, 0x1165B61u, 0x1165D61u, 0x116B63Fu, 0x11AA8F0u, 0x11AAE96u, 0x11AB4CDu},
    0x1D650A0u, 0xB97CD0u, {0xB97E52u, 0xB98183u, 0xBC7230u, 0xBD85A9u}, 0xB97DA0u,
    0xB97E70u, 0xBCA8F0u,
    0x11B1E12u, 0x11B1E7Au, 0x11B2550u,
    0x11B3AE5u, 0x11B3B08u, 0x11B3B12u,
    0x11B34u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x74u, 0x62u},
    {0x48u, 0x89u, 0xBCu, 0xC3u, 0x30u, 0x1Eu, 0x01u, 0x00u},
    {0x4Au, 0x3Bu, 0xBCu, 0xD3u, 0x30u, 0x1Eu, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xEBu, 0x30u, 0x1Eu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x30u, 0x1Eu, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xA4u, 0xC6u, 0x30u, 0x1Eu, 0x01u, 0x00u},
    {},
    0u,
    {0x4Cu, 0x8Du, 0xA4u, 0x01u, 0x70u, 0x1Eu, 0x01u, 0x00u},
    {0x89u, 0x54u, 0xC1u, 0x58u, 0x44u, 0x89u, 0x44u, 0xC1u, 0x5Cu},
    9u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x0Au, 0xFFu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xDAu, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x95u, 0x01u, 0x00u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xE3u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x90u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x90u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x48u, 0x03u, 0x83u, 0xC8u, 0x23u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0x18u, 0x0Bu, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x35u, 0x07u, 0x00u, 0x00u},
    {0x8Bu, 0x80u, 0x34u, 0x1Bu, 0x01u, 0x00u, 0x85u, 0xC0u, 0x0Fu, 0x84u, 0x46u, 0x03u, 0x00u, 0x00u},
    {},
    {0x49u, 0x83u, 0xC2u, 0x08u, 0x49u, 0x39u, 0xFAu, 0x0Fu, 0x85u, 0xCDu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x00u, 0x01u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0x68u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xBABEBAu, 0xBAC1D3u, 0xBCB5EDu, 0xBD4A81u,
    {0xB90CA3u},
    0xBCAD00u, 0xBCAE36u,
    {0x41u, 0x83u, 0xFDu, 0x03u}, {0x41u, 0x83u, 0xFDu, 0x0Fu},
    {0x41u, 0x83u, 0xFEu, 0x07u}, {0x41u, 0x83u, 0xFEu, 0x0Fu}, 4u,
    {}, {}, 6u,
    {},
    {},
};

constexpr MpCapProfile kMpCap27601761 = {
    0xBC56BEu, 0xBC9FF8u, 0xBCA026u,
    0xDAC252u,
    0xF4FE35u, 0xF4FE9Du, 0xF4FE09u, 0xEB8060u, 0x10BE0u,
    0xBC9516u, 0xBC8C62u, 0xBBCCC1u,
    0xCE1680u, 0x102628Fu, 0x1026532u,
    0u, 0u,
    0xB9E010u, 0xBB9473u, 0xBC48EEu,
    0xB86790u, 0xB86730u, 0x102630Du, 0x102634Eu,
    0xBCB88Du, 0xBCB8BBu, 0x11F8CF0u,
    {0xBBCD20u, 0xBBE424u, 0xBC47CFu, 0xBC675Bu},
    0xE44A2Eu, 0xE11F80u,
    0xF7AE5Eu, 0xF7AED0u,
    0xF84474u, 0xF843B0u,
    0xF84E3Du, 0xF84F34u,
    0x102BC36u, 0x102BB10u,
    0x10EEEE2u, 0x194E7E0u,
    0xB83930u, 0xCBC26Au,
    0xBCAC67u, 0xBCACA3u, 0xBCAB7Au, 0xBCADB4u,
    0xBCCC15u, 0xBCCC53u, 0xBCCCF1u,
    0xBCB3C2u, 0xBCB400u, 0xBCB560u,
    0xBCD509u, 0xBCD547u, 0xBCD5F1u,
    0xBCCD7Au, 0xBCCFA2u, 0x1160BA0u,
    {0xC8DF0Fu, 0x113F5CFu, 0x114208Au, 0x1142481u, 0x1142681u, 0x1147C69u, 0x117CC70u, 0x117D216u, 0x117D84Du},
    0x1D3FF60u, 0xB91690u, {0xB91812u, 0xB91B43u, 0xBC0CC0u, 0xBD1E69u}, 0xB91760u,
    0xB91830u, 0xBC42B0u,
    0x1184192u, 0x11841FAu, 0x11848D0u,
    0x1185E65u, 0x1185E88u, 0x1185E92u,
    0x13A74u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x74u, 0x62u},
    {0x48u, 0x89u, 0xBCu, 0xC3u, 0x70u, 0x3Du, 0x01u, 0x00u},
    {0x4Au, 0x3Bu, 0xBCu, 0xD3u, 0x70u, 0x3Du, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xEBu, 0x70u, 0x3Du, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x70u, 0x3Du, 0x01u, 0x00u},
    {0x48u, 0x8Bu, 0xACu, 0xC3u, 0x70u, 0x3Du, 0x01u, 0x00u},
    {},
    0u,
    {0x48u, 0x8Du, 0x84u, 0x03u, 0xB0u, 0x3Du, 0x01u, 0x00u, 0x4Cu, 0x0Fu, 0x45u, 0xF0u},
    {0x89u, 0x94u, 0xC3u, 0x10u, 0xF8u, 0x00u, 0x00u, 0x89u, 0x8Cu, 0xC3u, 0x14u, 0xF8u, 0x00u, 0x00u},
    14u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x0Au, 0xFFu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xD3u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x95u, 0x01u, 0x00u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xDFu, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x90u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x90u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x48u, 0x03u, 0x83u, 0xC8u, 0x44u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0x18u, 0x0Bu, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x35u, 0x07u, 0x00u, 0x00u},
    {0x8Bu, 0x82u, 0x74u, 0x3Au, 0x01u, 0x00u, 0x85u, 0xC0u, 0x0Fu, 0x84u, 0x46u, 0x03u, 0x00u, 0x00u},
    {0x49u, 0x8Bu, 0xBCu, 0xF4u, 0x10u, 0xF8u, 0x00u, 0x00u},
    {0x49u, 0x83u, 0xC2u, 0x08u, 0x4Du, 0x39u, 0xDAu, 0x0Fu, 0x85u, 0xCDu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0xE0u, 0x00u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0x78u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xBA589Au, 0xBA5BB3u, 0xBC4FADu, 0xBCE357u,
    {0xB89F23u},
    0xBC46C0u, 0xBC47F6u,
    {0x41u, 0x83u, 0xFDu, 0x03u}, {0x41u, 0x83u, 0xFDu, 0x0Fu},
    {0x83u, 0xFEu, 0x07u}, {0x83u, 0xFEu, 0x0Fu}, 3u,
    {0x83u, 0xFEu, 0x07u}, {0x83u, 0xFEu, 0x0Fu}, 6u,
    {},
    {},
};

constexpr MpCapProfile kMpCap27535554 = {
    0xC1E23Eu, 0xC22B7Au, 0xC22BA8u,
    0xE19E12u,
    0xFCC660u, 0xFCC6C8u, 0xFCC639u, 0xF2BF50u, 0x12360u,
    0xC22096u, 0xC217E2u, 0xC15901u,
    0xD4CDE0u, 0x109EF2Fu, 0x109F1D2u,
    0u, 0u,
    0xBF8250u, 0xC137F5u, 0xC1D45Eu,
    0xBE07F0u, 0xBF7CA0u, 0x109EFADu, 0x109EFEEu,
    0xC2440Fu, 0xC2443Du, 0x126F670u,
    {0xC15960u, 0xC17084u, 0xC1D33Fu, 0xC1F2DBu},
    0xEB1BA4u, 0xE7FA60u,
    0xFF87BEu, 0xFF8830u,
    0x1001954u, 0x1001890u,
    0x100231Du, 0x1002414u,
    0x10A51B6u, 0x10A5090u,
    0x116501Au, 0x19C1460u,
    0xBDD8B0u, 0xD7AE9Au,
    0xC237E9u, 0xC23825u, 0xC236FCu, 0xC23936u,
    0xC25797u, 0xC257D5u, 0xC25873u,
    0xC23F44u, 0xC23F82u, 0xC240E2u,
    0xC26090u, 0xC260CAu, 0xC26151u,
    0xC258FCu, 0xC25B24u, 0x11D5390u,
    {0xCFD20Fu, 0x11B44AFu, 0x11B6FCAu, 0x11B71C1u, 0x11B75C1u, 0x11BCBFEu, 0x11EC7D0u, 0x11ECD76u, 0x11ED3ADu},
    0x1E0C1E0u, 0xBEB4A0u, {0xBEB612u, 0xBEB943u, 0xC19DD0u, 0xC2A999u}, 0xBEB560u,
    0xBEB630u, 0xC1CE20u,
    0x11F95A2u, 0x11F960Au, 0x11F9CF0u,
    0x11FB285u, 0x11FB2A8u, 0x11FB2B2u,
    0x15C14u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x74u, 0x62u},
    {0x48u, 0x89u, 0xBCu, 0xC3u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x4Au, 0x3Bu, 0xBCu, 0xD3u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xEBu, 0x10u, 0x5Fu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x48u, 0x8Bu, 0xACu, 0xC3u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {},
    0u,
    {0x48u, 0x8Du, 0x84u, 0x03u, 0x50u, 0x5Fu, 0x01u, 0x00u, 0x4Cu, 0x0Fu, 0x45u, 0xE8u},
    {0x89u, 0x94u, 0xC3u, 0xD0u, 0x10u, 0x01u, 0x00u, 0x89u, 0x8Cu, 0xC3u, 0xD4u, 0x10u,
     0x01u, 0x00u},
    14u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x0Au, 0xFFu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xD3u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x95u, 0x01u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xB8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x90u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x90u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x48u, 0x03u, 0x83u, 0x10u, 0x67u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0x18u, 0x0Bu, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x45u, 0x07u, 0x00u, 0x00u},
    {0x8Bu, 0x82u, 0x14u, 0x5Cu, 0x01u, 0x00u, 0x85u, 0xC0u, 0x0Fu, 0x84u, 0x46u, 0x03u,
     0x00u, 0x00u},
    {0x49u, 0x8Bu, 0xBCu, 0xF4u, 0xD0u, 0x10u, 0x01u, 0x00u},
    {0x49u, 0x83u, 0xC2u, 0x08u, 0x49u, 0x39u, 0xDAu, 0x0Fu, 0x85u, 0xCDu, 0xFEu, 0xFFu,
     0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x00u, 0x01u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0x58u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xBFF9DAu, 0xBFFD23u, 0xC1DB2Du, 0xC26EBFu,
    {0xBE3F63u},
    0xC1D230u, 0xC1D366u,
    {0x41u, 0x83u, 0xFDu, 0x03u}, {0x41u, 0x83u, 0xFDu, 0x0Fu},
    {0x83u, 0xFEu, 0x07u}, {0x83u, 0xFEu, 0x0Fu}, 3u,
    {0x83u, 0xFEu, 0x07u}, {0x83u, 0xFEu, 0x0Fu}, 6u,
    {},
    {},
};

constexpr MpCapProfile kMpCap27489676 = {
    0xC4610Eu, 0xC4AF92u, 0xC4AFBBu,
    0xE4A566u,
    0x1009E02u, 0x1009E75u, 0x1009DD1u, 0xF6C860u, 0x120A0u,
    0xC4A421u, 0xC49B56u, 0xC3C331u,
    0xD7134Au, 0x10F6F37u, 0x10F7252u,
    0u, 0u,
    0xC1DAD0u, 0xC3A2FDu, 0xC4666Du,
    0xC05510u, 0xC1D510u, 0x10F701Du, 0x10F705Eu,
    0xC4CB97u, 0xC4CBD8u, 0x12D8E50u,
    {0xC3C390u, 0xC3DAA3u, 0xC45870u, 0xC46E21u},
    0xEDCDF1u, 0xEAC1A0u,
    0x103FAFDu, 0x103F890u,
    0x10497B4u, 0x1049750u,
    0x104A180u, 0x104A244u,
    0x10F91D4u, 0x10F90C0u,
    0x11C9A21u, 0x1A212E0u,
    0xC01320u, 0xD9F7CDu,
    0xC5032Fu, 0xC5037Cu, 0xC501F5u, 0xC50487u,
    0xC4F5FDu, 0xC4F643u, 0xC509D6u,
    0xC50029u, 0xC5006Fu, 0xC5115Bu,
    0xC4F48Cu, 0xC4F4CEu, 0xC4F55Du,
    0xC4F6F4u, 0xC50F8Au, 0x123C520u,
    {0xD2947Fu, 0x121992Du, 0x121A27Bu, 0x121A65Bu, 0x121AA3Bu, 0x12200DEu, 0x1253E30u, 0x1254422u, 0x12549FEu},
    0x1E0A7C0u, 0xC0FCE0u, {0xC0FE52u, 0xC10193u, 0xC174B9u, 0xC400E8u}, 0xC0FDA0u,
    0xC0FE70u, 0xC44D20u,
    0x1260EBFu, 0x1260F1Du, 0x1261630u,
    0x1262E95u, 0x1262EB8u, 0x1262EC2u,
    0x15954u,
    {0x48u, 0x83u, 0xFEu, 0x08u, 0x74u, 0x6Du},
    {0x49u, 0x89u, 0xBCu, 0xC5u, 0x50u, 0x5Cu, 0x01u, 0x00u},
    {0x4Bu, 0x3Bu, 0xBCu, 0xCDu, 0x50u, 0x5Cu, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xDDu, 0x50u, 0x5Cu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0xB4u, 0xC1u, 0x50u, 0x5Cu, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xC6u, 0x50u, 0x5Cu, 0x01u, 0x00u},
    {},
    0u,
    {0x48u, 0x8Du, 0x84u, 0x06u, 0x90u, 0x5Cu, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xE8u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0x10u, 0x0Eu, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u,
     0x14u, 0x0Eu, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xD0u, 0x13u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x29u, 0x11u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x80u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x80u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0x50u, 0x64u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0x08u, 0x0Bu, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x68u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0xC0u, 0x0Du, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0xB8u, 0x0Du,
     0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0x10u, 0x0Eu, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xE7u, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu,
     0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0xE0u, 0x00u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0xF8u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xC2267Cu, 0xC22914u, 0xC4544Cu, 0xC4C38Cu,
    {0xC456EFu, 0xC456FDu, 0xC4570Au, 0xC4571Cu, 0xC4572Cu, 0xC45739u, 0xC45749u, 0xC46F19u},
    0xC45765u, 0xC5047Eu,
    {0x41u, 0x83u, 0xFAu, 0x03u}, {0x41u, 0x83u, 0xFAu, 0x0Fu},
    {0x83u, 0xFBu, 0x07u}, {0x83u, 0xFBu, 0x0Fu}, 3u,
    {0x83u, 0xFBu, 0x07u}, {0x83u, 0xFBu, 0x0Fu}, 6u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0xB1u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x86u, 0xA8u, 0xFEu, 0xFFu, 0xFFu},
};

constexpr MpCapProfile kMpCap27427751 = {
    0xC3BA4Eu, 0xC408D2u, 0xC408FBu,
    0xE3A2E6u,
    0xFF88AAu, 0xFF891Du, 0xFF8879u, 0xF5C750u, 0x12048u,
    0xC3FD61u, 0xC3F496u, 0xC31C71u,
    0xD6594Au, 0x10E4937u, 0x10E4C52u,
    0u, 0u,
    0xC13410u, 0xC2FC3Du, 0xC3BFADu,
    0xBFAE50u, 0xC12E50u, 0x10E4A1Du, 0x10E4A5Eu,
    0xC424D7u, 0xC42518u, 0x12C35D0u,
    {0xC31CD0u, 0xC333E3u, 0xC3B1B0u, 0xC3C761u},
    0xECD3B1u, 0xE9BFA0u,
    0x102E63Du, 0x102E3D0u,
    0x10382F4u, 0x1038290u,
    0x1038CC0u, 0x1038D84u,
    0x10E6BD4u, 0x10E6AC0u,
    0x11B4EA1u, 0x1A0AF20u,
    0xBF6C60u, 0xD93CEDu,
    0xC45C6Fu, 0xC45CBCu, 0xC45B35u, 0xC45DC7u,
    0xC44F3Du, 0xC44F83u, 0xC46316u,
    0xC45969u, 0xC459AFu, 0xC46A9Bu,
    0xC44DCCu, 0xC44E0Eu, 0xC44E9Du,
    0xC45034u, 0xC468CAu, 0x1226CA0u,
    {0xD1DDBFu, 0x12045ADu, 0x1204EFBu, 0x12052DBu, 0x12056BBu, 0x120AF5Eu, 0x123E5B0u, 0x123EBA2u, 0x123F17Eu},
    0x1DF2AA0u, 0xC05620u, {0xC05792u, 0xC05AD3u, 0xC0CDF9u, 0xC35A28u}, 0xC056E0u,
    0xC057B0u, 0xC3A660u,
    0x124B63Fu, 0x124B69Du, 0x124BDB0u,
    0x124D615u, 0x124D638u, 0x124D642u,
    0x158B4u,
    {0x48u, 0x83u, 0xFEu, 0x08u, 0x74u, 0x6Du},
    {0x49u, 0x89u, 0xBCu, 0xC5u, 0xB0u, 0x5Bu, 0x01u, 0x00u},
    {0x4Bu, 0x3Bu, 0xBCu, 0xCDu, 0xB0u, 0x5Bu, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xDDu, 0xB0u, 0x5Bu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0xB4u, 0xC1u, 0xB0u, 0x5Bu, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xC6u, 0xB0u, 0x5Bu, 0x01u, 0x00u},
    {},
    0u,
    {0x48u, 0x8Du, 0x84u, 0x06u, 0xF0u, 0x5Bu, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xE8u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0xD0u, 0x0Du, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u,
     0xD4u, 0x0Du, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xD0u, 0x13u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x29u, 0x11u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x80u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x80u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0xB0u, 0x63u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0x08u, 0x0Bu, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x68u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0x80u, 0x0Du, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0x78u, 0x0Du,
     0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0xD0u, 0x0Du, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xE7u, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu,
     0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0xE0u, 0x00u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0x18u, 0x04u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xC17FBCu, 0xC18254u, 0xC3AD8Cu, 0xC41CCCu,
    {0xC3B02Fu, 0xC3B03Du, 0xC3B04Au, 0xC3B05Cu, 0xC3B06Cu, 0xC3B079u, 0xC3B089u, 0xC3C859u},
    0xC3B0A5u, 0xC45DBEu,
    {0x41u, 0x83u, 0xFAu, 0x03u}, {0x41u, 0x83u, 0xFAu, 0x0Fu},
    {0x83u, 0xFBu, 0x07u}, {0x83u, 0xFBu, 0x0Fu}, 3u,
    {0x83u, 0xFBu, 0x07u}, {0x83u, 0xFBu, 0x0Fu}, 6u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0xB1u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x86u, 0xA8u, 0xFEu, 0xFFu, 0xFFu},
};

constexpr MpCapProfile kMpCap27397682 = {
    0xC2C28Eu, 0xC31112u, 0xC3113Bu,
    0xE29526u,
    0xFE4B2Cu, 0xFE4B9Fu, 0xFE4AFBu, 0xF4B250u, 0x11EE0u,
    0xC305A1u, 0xC2FCD6u, 0xC224B1u,
    0xD560CAu, 0x10CFF37u, 0x10D0252u,
    0u, 0u,
    0xC03C10u, 0xC2047Du, 0xC2C7EDu,
    0xBEB490u, 0xC03650u, 0x10D001Du, 0x10D005Eu,
    0xC32B52u, 0xC32B8Bu, 0x12A8850u,
    {0xC22510u, 0xC23C23u, 0xC2B9F0u, 0xC2CFA1u},
    0xEBC654u, 0xE8B360u,
    0x101A03Du, 0x1019DD0u,
    0x1023CF4u, 0x1023C90u,
    0x10246C0u, 0x1024784u,
    0x10D21D4u, 0x10D20C0u,
    0x119B2A1u, 0x19E9620u,
    0xBE72A0u, 0xD844ADu,
    0xC363FAu, 0xC36447u, 0xC362C0u, 0xC36552u,
    0xC35627u, 0xC3566Du, 0xC36E62u,
    0xC36A13u, 0xC36A59u, 0xC370B8u,
    0xC354B6u, 0xC354F8u, 0xC35587u,
    0xC3571Eu, 0xC367DDu, 0x120C9A0u,
    {0xD0E41Fu, 0x11EA14Du, 0x11EAA9Bu, 0x11EAE7Bu, 0x11EB25Bu, 0x11F045Eu, 0x1223F90u, 0x1224582u, 0x1224B5Eu},
    0x1DCE320u, 0xBF5E60u, {0xBF5FD2u, 0xBF6313u, 0xBFD639u, 0xC26268u}, 0xBF5F20u,
    0xBF5FF0u, 0xC2AEA0u,
    0x12319DFu, 0x1231A3Du, 0x1232150u,
    0x12339B5u, 0x12339D8u, 0x12339E2u,
    0x156F4u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x74u, 0x6Du},
    {0x49u, 0x89u, 0xBCu, 0xC5u, 0xF0u, 0x59u, 0x01u, 0x00u},
    {0x4Bu, 0x3Bu, 0xBCu, 0xCDu, 0xF0u, 0x59u, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xDDu, 0xF0u, 0x59u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0xB4u, 0xC1u, 0xF0u, 0x59u, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xC6u, 0xF0u, 0x59u, 0x01u, 0x00u},
    {},
    0u,
    {0x48u, 0x8Du, 0x84u, 0x06u, 0x30u, 0x5Au, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xE8u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0xB0u, 0x0Cu, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u,
     0xB4u, 0x0Cu, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x32u, 0x18u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x9Cu, 0x06u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x80u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x80u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0xF0u, 0x61u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0x08u, 0x0Bu, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x68u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0x60u, 0x0Cu, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0x58u, 0x0Cu,
     0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0xB0u, 0x0Cu, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xE7u, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu,
     0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0xE0u, 0x00u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0x18u, 0x04u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xC087ECu, 0xC08A84u, 0xC2B5CCu, 0xC324B2u,
    {0xC2B86Fu, 0xC2B87Du, 0xC2B88Au, 0xC2B89Cu, 0xC2B8ACu, 0xC2B8B9u, 0xC2B8C9u, 0xC2D099u},
    0xC2B8E5u, 0xC36549u,
    {0x41u, 0x83u, 0xFAu, 0x03u}, {0x41u, 0x83u, 0xFAu, 0x0Fu},
    {0x83u, 0xFBu, 0x07u}, {0x83u, 0xFBu, 0x0Fu}, 3u,
    {0x83u, 0xFBu, 0x07u}, {0x83u, 0xFBu, 0x0Fu}, 6u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0xB1u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x86u, 0xA8u, 0xFEu, 0xFFu, 0xFFu},
};

constexpr MpCapProfile kMpCap27366926 = {
    0xBC56BEu, 0xBCAA0Cu, 0xBCAA35u,
    0xDB9F26u,
    0xF68616u, 0xF68C6Fu, 0xF685E5u, 0xED1A00u, 0x11DB0u,
    0xBC9A5Du, 0xBC9880u, 0xBBBE0Du,
    0xCEC19Bu, 0xCED45Du, 0xCED558u,
    0x10516C7u, 0x10516D0u,
    0xB9D070u, 0xBB937Du, 0xBC5BF3u,
    0xB86670u, 0xB9CA30u, 0xCF3E69u, 0xCF3BBDu,
    0xBCADDFu, 0xBCAE18u, 0x121F050u,
    {0xBBBE5Fu, 0xBBD564u, 0xBC4E30u, 0xBC63A1u},
    0xE41F44u, 0xE1A260u,
    0xF9CC3Du, 0xF9C9D0u,
    0xFA68F4u, 0xFA6890u,
    0xFA72C0u, 0xFA7384u,
    0x1047BF4u, 0x1047AE0u,
    0x1118509u, 0x19481E0u,
    0xB80F20u, 0xCCF15Du,
    0xBCF041u, 0xBCF08Eu, 0xBCEF07u, 0xBCF195u,
    0xBCE3C9u, 0xBCE40Fu, 0xBCF967u,
    0xBCDF75u, 0xBCDFBBu, 0xBCE122u,
    0xBCDDCCu, 0xBCDE0Eu, 0xBCDE9Du,
    0xBCE4C0u, 0xBCF426u, 0x1183980u,
    {0xCA609Fu, 0x11604CAu, 0x1160E1Bu, 0x11611FBu, 0x11615DBu, 0x11661DEu},
    0x1D102E0u, 0xB8FEA0u, {0xB90012u, 0xB90353u, 0xB97339u, 0xBBF84Au}, 0xB8FF60u,
    0xB90030u, 0xBC42E0u,
    0x119E7FFu, 0x119E85Du, 0x119EF50u,
    0x11A07B5u, 0x11A07D8u, 0x11A07E2u,
    0x155B4u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0x4Fu, 0x06u, 0x00u, 0x00u},
    {0x49u, 0x89u, 0xBCu, 0xC5u, 0xB0u, 0x58u, 0x01u, 0x00u},
    {0x4Bu, 0x3Bu, 0xBCu, 0xCDu, 0xB0u, 0x58u, 0x01u, 0x00u},
    {0x49u, 0xC7u, 0x84u, 0xDCu, 0xB0u, 0x58u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0xB0u, 0x58u, 0x01u, 0x00u},
    {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0xB0u, 0x58u, 0x01u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x86u, 0x80u, 0x00u, 0x00u, 0x00u},
    9u,
    {0x48u, 0x8Du, 0x94u, 0x16u, 0xF0u, 0x58u, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0xF0u, 0x0Bu, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u,
     0xF4u, 0x0Bu, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x95u, 0x15u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0xA4u, 0x01u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0x00u, 0x60u,
     0x01u, 0x00u, 0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
     0x48u, 0x81u, 0xECu, 0xE8u, 0x0Au, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x48u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0xA0u, 0x0Bu, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0x98u, 0x0Bu,
     0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0xF0u, 0x0Bu, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xEFu, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu,
     0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x30u, 0x01u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x8Cu, 0x24u,
     0xE8u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xBA1AECu, 0xBA1D84u, 0xBC4A0Cu, 0xBCCF41u,
    {0xBC4CAFu, 0xBC4CBDu, 0xBC4CCAu, 0xBC4CDCu, 0xBC4CECu, 0xBC4CF9u, 0xBC4D09u, 0xBC6499u},
    0xBC4D25u, 0xBCF18Cu,
    {0x41u, 0x83u, 0xFAu, 0x03u}, {0x41u, 0x83u, 0xFAu, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {0x80u, 0xFAu, 0x07u}, {0x80u, 0xFAu, 0x0Fu}, 10u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0xB5u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x86u, 0xACu, 0xFEu, 0xFFu, 0xFFu},
};

constexpr MpCapProfile kMpCap27314317 = {
    0xB68F48u, 0xB6E68Cu, 0xB6E6ADu,
    0xD5DB26u,
    0xF0C2CEu, 0xF0C91Au, 0xF0C29Du, 0xE754C0u, 0x12430u,
    0xB69023u, 0xB6EFA1u, 0xB5FECDu,
    0xC903BBu, 0xC9165Du, 0xC91758u,
    0xFF4947u, 0xFF4950u,
    0xB43830u, 0xB5D43Du, 0xB6A0C3u,
    0xB2C210u, 0xB431F0u, 0xC98029u, 0xC97D7Du,
    0xB720E4u, 0xB7211Du, 0x11C35D0u,
    {0xB5FF1Fu, 0xB61664u, 0xB699D0u, 0xB6A79Au},
    0xDE5C84u, 0xDBDF20u,
    0xF4013Du, 0xF3FED0u,
    0xF49DF4u, 0xF49D90u,
    0xF4A7C0u, 0xF4A884u,
    0xFEAE74u, 0xFEAD60u,
    0x10BCDC9u, 0x18E0F20u,
    0xB26AE0u, 0xC7321Du,
    0xB70ED4u, 0xB70F21u, 0xB70D9Au, 0xB71028u,
    0xB71166u, 0xB711ACu, 0xB722ECu,
    0xB6F75Fu, 0xB6F7A5u, 0xB71A75u,
    0xB713F7u, 0xB71439u, 0xB714C8u,
    0xB7125Du, 0xB71882u, 0x1127840u,
    {0xC4A55Fu, 0x110492Au, 0x110509Du, 0x110547Bu, 0x110585Du, 0x110A8DFu, 0x0u},
    0x1CA04A0u, 0xB34680u, {0xB347F2u, 0xB34B33u, 0xB3BAF9u, 0xB6394Au}, 0xB34740u,
    0xB34810u, 0xB683E0u,
    0x1142D9Fu, 0x1142DFDu, 0x11434F0u,
    0x1144D55u, 0x1144D78u, 0x1144D82u,
    0x15C34u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0x42u, 0x06u, 0x00u, 0x00u},
    {0x49u, 0x89u, 0xB4u, 0xC5u, 0x30u, 0x5Fu, 0x01u, 0x00u},
    {0x49u, 0x3Bu, 0xB4u, 0xCDu, 0x30u, 0x5Fu, 0x01u, 0x00u},
    {0x49u, 0xC7u, 0x84u, 0xDCu, 0x30u, 0x5Fu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x30u, 0x5Fu, 0x01u, 0x00u},
    {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0x30u, 0x5Fu, 0x01u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x86u, 0x80u, 0x00u, 0x00u, 0x00u},
    9u,
    {0x48u, 0x8Du, 0x94u, 0x16u, 0x70u, 0x5Fu, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0x70u, 0x12u, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u, 0x74u, 0x12u, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x7Du, 0x11u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x0Du, 0x23u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0x80u, 0x66u, 0x01u, 0x00u,
     0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
     0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0xE8u, 0x0Au, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x48u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0x20u, 0x12u, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0x18u, 0x12u, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0x70u, 0x12u, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xEFu, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x50u, 0x01u, 0x00u, 0x00u,
     0x48u, 0x8Bu, 0x8Cu, 0x24u, 0xE8u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xB46CCBu, 0xB47058u, 0xB6A459u, 0xB73889u,
    {0xB69893u, 0xB698A1u, 0xB698AEu, 0xB69C20u, 0xB69C30u, 0xB69C3Du, 0xB69C4Du, 0xB6A714u},
    0xB698C7u,
    0xB7101Fu,
    {0x41u, 0x83u, 0xF8u, 0x03u}, {0x41u, 0x83u, 0xF8u, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {0x80u, 0xFAu, 0x07u}, {0x80u, 0xFAu, 0x0Fu}, 10u,
    {}, {},
};

constexpr MpCapProfile kMpCap27290801 = {
    0xB51108u, 0xB5684Cu, 0xB5686Du,
    0xD509A6u,
    0xEFEFFEu, 0xEFF64Eu, 0xEFEFCDu, 0xE684C0u, 0x12410u,
    0xB511E3u, 0xB57161u, 0xB4808Du,
    0xC84ADBu, 0xC85D9Du, 0xC85E98u,
    0xFE75C7u, 0xFE75D0u,
    0xB2B9F0u, 0xB455FDu, 0xB52283u,
    0xB143D0u, 0xB2B3B0u, 0xC8C769u, 0xC8C4BDu,
    0xB5A2A4u, 0xB5A2DDu, 0x11B48D0u,
    {0xB480DFu, 0xB49824u, 0xB51B90u, 0xB5295Au},
    0xDD8D15u, 0xDB1020u,
    0xF32D7Du, 0xF32B10u,
    0xF3CA34u, 0xF3C9D0u,
    0xF3D400u, 0xF3D4C4u,
    0xFDDAF4u, 0xFDD9E0u,
    0x10AE689u, 0x18D2620u,
    0xB0ECA0u, 0xC66FDDu,
    0xB59094u, 0xB590E1u, 0xB58F5Au, 0xB591E8u,
    0xB59326u, 0xB5936Cu, 0xB5A4ACu,
    0xB5791Fu, 0xB57965u, 0xB59C35u,
    0xB595B7u, 0xB595F9u, 0xB59688u,
    0xB5941Du, 0xB59A42u, 0x1118B80u,
    {0xC3E29Fu, 0x10F5B4Au, 0x10F62BBu, 0x10F669Bu, 0x10F6A7Bu, 0x10FB49Eu, 0x0u},
    0x1C8D340u, 0xB1C840u, {0xB1C9B2u, 0xB1CCF3u, 0xB23CB9u, 0xB4BB0Au}, 0xB1C900u,
    0xB1C9D0u, 0xB505A0u,
    0x11340AFu, 0x113410Du, 0x11347F0u,
    0x1136055u, 0x1136078u, 0x1136082u,
    0x15C14u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0x46u, 0x06u, 0x00u, 0x00u},
    {0x49u, 0x89u, 0xB4u, 0xC5u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x49u, 0x3Bu, 0xB4u, 0xCDu, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x49u, 0xC7u, 0x84u, 0xDCu, 0x10u, 0x5Fu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0x10u, 0x5Fu, 0x01u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x86u, 0x80u, 0x00u, 0x00u, 0x00u},
    9u,
    {0x48u, 0x8Du, 0x94u, 0x16u, 0x50u, 0x5Fu, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0x50u, 0x12u, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u, 0x54u, 0x12u, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x7Du, 0x11u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x0Du, 0x23u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0x60u, 0x66u, 0x01u, 0x00u,
     0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
     0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0xE8u, 0x0Au, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x38u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0x00u, 0x12u, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0xF8u, 0x11u, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0x50u, 0x12u, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xEFu, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x50u, 0x01u, 0x00u, 0x00u,
     0x48u, 0x8Bu, 0x8Cu, 0x24u, 0xE8u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xB2EE8Bu, 0xB2F218u, 0xB52619u, 0xB5BA49u,
    {0xB51A53u, 0xB51A61u, 0xB51A6Eu, 0xB51DE0u, 0xB51DF0u, 0xB51DFDu, 0xB51E0Du, 0xB528D4u},
    0xB51A87u,
    0xB591DFu,
    {0x41u, 0x83u, 0xF8u, 0x03u}, {0x41u, 0x83u, 0xF8u, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {0x80u, 0xFAu, 0x07u}, {0x80u, 0xFAu, 0x0Fu}, 10u,
    {}, {},
};

constexpr MpCapProfile kMpCap27267753 = {
    0xB17148u, 0xB1C88Cu, 0xB1C8ADu,
    0xD161E6u,
    0xEC478Eu, 0xEC4E08u, 0xEC475Du, 0xE2DA40u, 0x123F0u,
    0xB17223u, 0xB1D1A1u, 0xB0E0CDu,
    0xC4A7FBu, 0xC4BA9Du, 0xC4BB98u,
    0xFACDC7u, 0xFACDD0u,
    0xAF1A30u, 0xB0B63Du, 0xB182C3u,
    0xADA410u, 0xAF13F0u, 0xC52469u, 0xC521BDu,
    0xB202E4u, 0xB2031Du, 0x1178610u,
    {0xB0E11Fu, 0xB0F864u, 0xB17BD0u, 0xB1899Au},
    0xD9E295u, 0xD765A0u,
    0xEF86FDu, 0xEF8490u,
    0xF023B4u, 0xF02350u,
    0xF02D80u, 0xF02E44u,
    0xFA32F4u, 0xFA31E0u,
    0x1073A89u, 0x18930A0u,
    0xAD4CE0u, 0xC2CE9Du,
    0xB1F0D4u, 0xB1F121u, 0xB1EF9Au, 0xB1F228u,
    0xB1F366u, 0xB1F3ACu, 0xB204ECu,
    0xB1D95Fu, 0xB1D9A5u, 0xB1FC75u,
    0xB1F5F7u, 0xB1F639u, 0xB1F6C8u,
    0xB1F45Du, 0xB1FA82u, 0x10DD400u,
    {0xC007A8u, 0xC2FE90u, 0x10BA40Au, 0x10BA9BEu, 0x10BAD9Bu, 0x10BB17Bu, 0x10BB55Bu},
    0x1C49180u, 0xAE2880u, {0xAE29F2u, 0xAE2D33u, 0xAE9CF9u, 0xB11B4Au}, 0xAE2940u,
    0xAE2A10u, 0xB165E0u,
    0x10F877Fu, 0x10F87DDu, 0x10F8ED0u,
    0x10FA735u, 0x10FA758u, 0x10FA762u,
    0x15BF4u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0x70u, 0x06u, 0x00u, 0x00u},
    {0x49u, 0x89u, 0xB4u, 0xC5u, 0xF0u, 0x5Eu, 0x01u, 0x00u},
    {0x49u, 0x3Bu, 0xB4u, 0xCDu, 0xF0u, 0x5Eu, 0x01u, 0x00u},
    {0x49u, 0xC7u, 0x84u, 0xDCu, 0xF0u, 0x5Eu, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0xF0u, 0x5Eu, 0x01u, 0x00u},
    {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0xF0u, 0x5Eu, 0x01u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x86u, 0x80u, 0x00u, 0x00u, 0x00u},
    9u,
    {0x48u, 0x8Du, 0x94u, 0x16u, 0x30u, 0x5Fu, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u},
    {0x41u, 0x89u, 0x94u, 0xC5u, 0x30u, 0x12u, 0x01u, 0x00u, 0x41u, 0x89u, 0x8Cu, 0xC5u, 0x34u, 0x12u, 0x01u, 0x00u},
    16u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xBDu, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x7Du, 0x11u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x0Du, 0x23u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xC8u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x60u, 0x06u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u, 0x49u, 0x03u, 0x85u, 0x40u, 0x66u, 0x01u, 0x00u,
     0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x18u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
     0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0xE8u, 0x0Au, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x48u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0xE0u, 0x11u, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0xD8u, 0x11u, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0x30u, 0x12u, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xEFu, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0x50u, 0x01u, 0x00u, 0x00u,
     0x48u, 0x8Bu, 0x8Cu, 0x24u, 0xE8u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x51u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0xAF4ECBu, 0xAF5258u, 0xB18659u, 0xB21A89u,
    {0xB17A93u, 0xB17AA1u, 0xB17AAEu, 0xB17E20u, 0xB17E30u, 0xB17E3Du, 0xB17E4Du, 0xB18914u},
    0xB17AC7u,
    0xB1F21Fu,
    {0x41u, 0x83u, 0xF8u, 0x03u}, {0x41u, 0x83u, 0xF8u, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {0x80u, 0xFAu, 0x07u}, {0x80u, 0xFAu, 0x0Fu}, 10u,
    {}, {},
};

constexpr MpCapProfile kMpCap27184849 = {
    0xB9487Au, 0xB97050u, 0xB97070u,
    0xD8C1A6u,
    0xF2FC8Bu, 0xF3028Du, 0xF2FC5Fu, 0xEA0010u, 0x11DB0u,
    0xB94941u, 0xB969DFu, 0xB89C4Du,
    0xCC45BBu, 0xCC589Du, 0xCC5998u,
    0x1029F3Bu, 0x1029F44u,
    0xB6D1D0u, 0xB871BDu, 0xB923A3u,
    0xB53C10u, 0xB6CB90u, 0xCCCBE4u, 0xCCC55Au,
    0xB97B84u, 0xB97BC5u, 0x1219010u,
    {0xB89C9Fu, 0xB8B314u, 0xB92070u, 0xB92A4Au},
    0xE0CA4Fu, 0xDE8E60u,
    0xF6F27Du, 0xF6F010u,
    0xF78F34u, 0xF78ED0u,
    0xF79900u, 0xF799C4u,
    0x101D914u, 0x101D800u,
    0x10F580Du, 0x18C3C20u,
    0xB4E420u, 0xCA940Du,
    0xB98CB5u, 0xB98CF5u, 0xB98B81u, 0xB98DFFu,
    0xB998DAu, 0xB99918u, 0xB9A358u,
    0xB99277u, 0xB992B5u, 0xB9943Eu,
    0xB978D3u, 0xB9790Du, 0xB97995u,
    0xB999BAu, 0xB99E17u, 0x116E070u,
    {0xC7CAE8u, 0xCAC210u, 0x11491AAu, 0x114991Fu, 0x1149CFFu, 0x114A0DFu, 0x114C738u},
    0x1C55860u, 0xB5E3C0u, {0xB5E4CBu, 0xB5E853u, 0xB66739u, 0xB8DD5Au}, 0xB5E480u,
    0xB5E530u, 0xB91780u,
    0x118F7BFu, 0x118F81Du, 0x118FF10u,
    0x1191755u, 0x1191778u, 0x1191782u,
    0x153B4u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0xF8u, 0x05u, 0x00u, 0x00u},
    {0x48u, 0x89u, 0xB4u, 0xC5u, 0xB0u, 0x56u, 0x01u, 0x00u},
    {0x4Au, 0x3Bu, 0xB4u, 0xC5u, 0xB0u, 0x56u, 0x01u, 0x00u},
    {0x49u, 0xC7u, 0x84u, 0xDCu, 0xB0u, 0x56u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0xB0u, 0x56u, 0x01u, 0x00u},
    {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0xB0u, 0x56u, 0x01u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x86u, 0x8Cu, 0x00u, 0x00u, 0x00u},
    9u,
    {0x49u, 0x8Du, 0x94u, 0x12u, 0xF0u, 0x56u, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u},
    {0x89u, 0x94u, 0xC5u, 0xD0u, 0x0Fu, 0x01u, 0x00u, 0x89u, 0x8Cu, 0xC5u, 0xD4u, 0x0Fu, 0x01u, 0x00u, 0x00u, 0x00u},
    14u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xC3u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x75u, 0x0Au, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0xBEu, 0x01u, 0x00u, 0x00u},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0xB9u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x10u, 0x05u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x10u, 0x05u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x60u, 0x03u, 0x00u, 0x00u, 0x48u, 0x03u, 0x85u, 0xE0u, 0x5Du, 0x01u, 0x00u,
     0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x28u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
     0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0x68u, 0x08u, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x48u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0x80u, 0x0Fu, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0x78u, 0x0Fu, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0xD0u, 0x0Fu, 0x01u, 0x00u},
    {0x48u, 0x83u, 0xC7u, 0x08u, 0x4Cu, 0x39u, 0xEFu, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0xC0u, 0x00u, 0x00u, 0x00u,
     0x48u, 0x8Bu, 0x8Cu, 0x24u, 0xE0u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x49u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0u, 0u, 0u, 0u,
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    0u, 0u,
    {0x41u, 0x83u, 0xF8u, 0x03u}, {0x41u, 0x83u, 0xF8u, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {0x80u, 0xFAu, 0x07u}, {0x80u, 0xFAu, 0x0Fu}, 10u,
    {}, {},
};

constexpr MpCapProfile kMpCap27140130 = {
    0xB53D8Bu, 0xB55A82u, 0xB55A9Fu,
    0xD418A6u,
    0xED73D3u, 0xED793Cu, 0xED73A7u, 0xE4A250u, 0x11B70u,
    0xB53E4Fu, 0xB55CFEu, 0xB4AD44u,
    0xC7A45Bu, 0xC7B75Du, 0xC7B858u,
    0xFC2A2Fu, 0xFC2A40u,
    0xB2CFE0u, 0xB4753Du, 0xB518FBu,
    0xB147F0u, 0xB2C9A0u, 0xC82A64u, 0xC823DAu,
    0xB58044u, 0xB5807Du, 0x11B0010u,
    {0xB4A604u, 0xB4AA4Au, 0xB515F0u, 0xB51FAAu},
    0xDB9C4Du, 0xD962A0u,
    0xF1643Du, 0xF161D0u,
    0xF200F4u, 0xF20090u,
    0xF20AC0u, 0xF20B84u,
    0xFC7334u, 0xFC7220u,
    0x1097715u, 0x18508A0u,
    0xB0EEE0u, 0xC60EBBu,
    0xB5AFBAu, 0xB5AFFAu, 0xB5AE86u, 0xB5B103u,
    0xB578F7u, 0xB57935u, 0xB57F02u,
    0xB56DDEu, 0xB56E1Cu, 0xB5879Fu,
    0xB58564u, 0xB5859Eu, 0xB58626u,
    0xB579D4u, 0xB57CFAu, 0x110F7F0u,
    {0xC353B8u, 0xC63A30u, 0x10EAFAAu, 0x10EB71Du, 0x10EBAFDu, 0x10EBEDDu, 0x10EE58Du},
    0x1BD5E80u, 0xB1E6F0u, {0xB1E80Bu, 0xB1EB83u, 0xB268F9u, 0xB4D3DAu}, 0xB1E7C0u,
    0xB1E870u, 0xB50DB0u,
    0x1130D3Fu, 0x1130D9Cu, 0x11314A0u,
    0x1132CB5u, 0x1132CD8u, 0x1132CE2u,
    0x15134u,
    {0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0x5Fu, 0x05u, 0x00u, 0x00u},
    {0x48u, 0x89u, 0xB4u, 0xC5u, 0x30u, 0x54u, 0x01u, 0x00u},
    {0x48u, 0x39u, 0xB4u, 0xCDu, 0x30u, 0x54u, 0x01u, 0x00u},
    {0x48u, 0xC7u, 0x84u, 0xC6u, 0x30u, 0x54u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x30u, 0x54u, 0x01u, 0x00u},
    {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0x30u, 0x54u, 0x01u, 0x00u},
    {0x41u, 0x83u, 0xF8u, 0x07u, 0x77u, 0x0Bu, 0x00u, 0x00u, 0x00u},
    6u,
    {0x49u, 0x8Du, 0x94u, 0x12u, 0x70u, 0x54u, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u},
    {0x89u, 0x94u, 0xC5u, 0x10u, 0x0Eu, 0x01u, 0x00u, 0x89u, 0x8Cu, 0xC5u, 0x14u, 0x0Eu, 0x01u, 0x00u, 0x00u, 0x00u},
    14u,
    {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xC3u, 0xFEu, 0xFFu, 0xFFu},
    {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x02u, 0x06u, 0x00u, 0x00u},
    {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0xB8u, 0x19u, 0x00u, 0x00u},
    {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xB9u, 0x00u, 0x00u, 0x00u},
    {0x83u, 0xBCu, 0x24u, 0x10u, 0x05u, 0x00u, 0x00u, 0x07u},
    {0x83u, 0xBCu, 0x24u, 0x10u, 0x05u, 0x00u, 0x00u, 0x0Fu},
    {0x48u, 0x69u, 0xC0u, 0x60u, 0x03u, 0x00u, 0x00u, 0x48u, 0x03u, 0x85u, 0x40u, 0x5Au, 0x01u, 0x00u,
     0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x28u, 0x03u, 0x00u, 0x00u},
    {0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
     0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0x88u, 0x08u, 0x00u, 0x00u},
    {0x83u, 0xFBu, 0x07u, 0x0Fu, 0x87u, 0x58u, 0x07u, 0x00u, 0x00u},
    {0x48u, 0x8Bu, 0x88u, 0xC0u, 0x0Du, 0x01u, 0x00u, 0x48u, 0x8Bu, 0x80u, 0xB8u, 0x0Du, 0x01u, 0x00u},
    {0x4Cu, 0x8Bu, 0xACu, 0xF7u, 0x10u, 0x0Eu, 0x01u, 0x00u},
    {0x49u, 0x83u, 0xC3u, 0x08u, 0x4Du, 0x39u, 0xEBu, 0x0Fu, 0x85u, 0xDFu, 0xFEu, 0xFFu, 0xFFu},
    {0x48u, 0x8Bu, 0x94u, 0x24u, 0xC0u, 0x00u, 0x00u, 0x00u,
     0x48u, 0x8Bu, 0x8Cu, 0x24u, 0xE0u, 0x03u, 0x00u, 0x00u},
    {0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x49u, 0x08u, 0x4Cu, 0x8Bu, 0x01u},
    0u, 0u, 0u, 0u,
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    0u, 0u,
    {0x41u, 0x83u, 0xF8u, 0x03u}, {0x41u, 0x83u, 0xF8u, 0x0Fu},
    {0x41u, 0x83u, 0xFCu, 0x07u}, {0x41u, 0x83u, 0xFCu, 0x0Fu}, 4u,
    {0x80u, 0xFAu, 0x07u}, {0x80u, 0xFAu, 0x0Fu}, 10u,
    {}, {},
};

size_t g_off_world_local_slot = kMpCap27184849.off_world_local_slot;

struct StdString {
    char* data;
    size_t length;
    char sso_buf[16];
};

struct StdVecU8 {
    uint8_t* begin;
    uint8_t* end;
    uint8_t* cap;
};

struct RecycleState {
    void* root;
    void* cursor;
    void* tree;
};

using SetMachineNameFn = void (DT_WIN_ABI *)(void*, StdString*);
using RebuildRosterFn = void (DT_WIN_ABI *)(uint8_t*, const void*);
using DestroyRbTreeFn = void (DT_WIN_ABI *)(void*);
using CloneRbTreeFn = void* (DT_WIN_ABI *)(void*, void*, RecycleState*);
using ClearHoldPairsFn = void (DT_WIN_ABI *)(void*, int32_t);
using HashRecordFn = void (DT_WIN_ABI *)(void*, int64_t, uint64_t, uint64_t);
using StockFprintfFn = int (DT_WIN_ABI *)(void*, const char*, ...);
using ReplayAcceptFn = uint8_t (DT_WIN_ABI *)(dt_mp_opt::ReplayWindow*, uint32_t);
using SumBedGrainFn = float (DT_WIN_ABI *)(void*, int32_t);
using ConnIsConnectedFn = uint8_t (DT_WIN_ABI *)(void*);
using ConnSendFn = void (DT_WIN_ABI *)(void*, uint8_t, const uint8_t*, size_t);
using NetRecvDispatchFn = void (DT_WIN_ABI *)(uint8_t*, uint8_t*, uint8_t*, const StdVecU8*);

SetMachineNameFn g_stock_set_machine_name = nullptr;
RebuildRosterFn g_stock_rebuild_roster[2] = {};
DestroyRbTreeFn g_destroy_rbtree = nullptr;
CloneRbTreeFn g_clone_rbtree = nullptr;
ClearHoldPairsFn g_stock_clear_hold[4] = {};
HashRecordFn g_stock_hash_record = nullptr;
StockFprintfFn g_stock_fprintf = nullptr;
ReplayAcceptFn g_stock_replay_accept = nullptr;
SumBedGrainFn g_stock_sum_bed_grain = nullptr;
NetRecvDispatchFn g_net_recv_dispatch_orig = nullptr;
const uint8_t* g_p2p_relayable_table = nullptr;

dt_mp_opt::ReplayWindow g_ext_replay[dt_mp_opt::kReplayChannels][dt_mp_opt::kExtSlots] = {};
bool g_in_send_status_pkt6 = false;

// .bss scratch buffers for 0xF2 delta & full-snapshot transmission (zero stack pressure on Win64).
constexpr size_t kExtBedSeqTxBufCap =
    sizeof(dt_mp_opt::ExtBedSeqHeader) + dt_mp_opt::kMaxExtBeds * sizeof(dt_mp_opt::ExtBedSeqEntry);
uint8_t g_ext_bed_seq_tx_buf[kExtBedSeqTxBufCap] = {};
uint8_t g_ext_bed_seq_full_tx_buf[kExtBedSeqTxBufCap] = {};

} // namespace

// Symbols shared with inline assembly trampolines.
extern "C" {
uint64_t dt_cap_ext_steam_ids[dt_mp_opt::kExtSlots] = {};
uint64_t dt_cap_reload_steam_ids[dt_mp_opt::kExtSlots] = {};
dt_mp_opt::RbTreeHeader dt_cap_ext_roster[dt_mp_opt::kExtSlots] = {};
dt_mp_opt::HoldPair dt_cap_ext_hold_pairs[dt_mp_opt::kExtSlots] = {};
void* dt_cap_ext_hold_pairs_end = &dt_cap_ext_hold_pairs[dt_mp_opt::kExtSlots];
float dt_cap_ext_grain_mass[dt_mp_opt::kMaxGrainBeds * dt_mp_opt::kExtSlots] = {};
uint8_t dt_cap_ext_grain_any = 0u;
uint32_t* dt_cap_ext_bed_seq_ptr = nullptr;

void* dt_cap_avatar_loop_next = nullptr;
void* dt_cap_avatar_loop_exit = nullptr;
uint64_t dt_cap_avatar_reset_off = 0x11DB0u;

void* dt_cap_steamid_write_cont = nullptr;
void* dt_cap_steamid_dup_cont = nullptr;
void* dt_cap_steamid_clear_cont = nullptr;
void* dt_cap_steamid_read1_cont = nullptr;
void* dt_cap_steamid_read2_cont = nullptr;
void* dt_cap_steamid_lookup_cont = nullptr;

void* dt_cap_roster_get_cont = nullptr;
void* dt_cap_hold_write_cont = nullptr;
void* dt_cap_hp2_cont = nullptr;
__attribute__((used)) void* dt_cap_hp2_match = nullptr;
__attribute__((used)) void* dt_cap_hp2_zero_exit = nullptr;
void* dt_cap_hp3_cont = nullptr;
void* dt_cap_hp4_cont = nullptr;
__attribute__((used)) void* dt_cap_hp4_exit = nullptr;
__attribute__((used)) void* dt_cap_empty_replay_stock = nullptr;
__attribute__((used)) void* dt_cap_empty_replay_cont = nullptr;
void* dt_cap_hp5_loop = nullptr;
void* dt_cap_hp5_exit = nullptr;
void* dt_cap_hp6_cont = nullptr;
void* dt_cap_sid1_cont = nullptr;
void* dt_cap_sid1_skip = nullptr;
void* dt_cap_sid2_cont = nullptr;
void* dt_cap_sid2_oob = nullptr;
void* dt_cap_sid2_not_host = nullptr;
void* dt_cap_sid3_cont = nullptr;
void* dt_cap_sid4_snap_cont = nullptr;
void* dt_cap_sid4_rest_cont = nullptr;
void* dt_cap_grain_store_cont = nullptr;

__attribute__((used)) void* dt_cap_replay_ch0_stock = nullptr;
__attribute__((used)) void* dt_cap_replay_ch0_accept = nullptr;
__attribute__((used)) void* dt_cap_replay_ch0_reject = nullptr;
__attribute__((used)) void* dt_cap_replay_ch0_dup = nullptr;

__attribute__((used)) void* dt_cap_replay_ch1_stock = nullptr;
__attribute__((used)) void* dt_cap_replay_ch1_accept = nullptr;
__attribute__((used)) void* dt_cap_replay_ch1_reject = nullptr;

__attribute__((used)) void* dt_cap_replay_ch2_stock = nullptr;
__attribute__((used)) void* dt_cap_replay_ch2_accept = nullptr;
__attribute__((used)) void* dt_cap_replay_ch2_reject = nullptr;

__attribute__((used)) void* dt_cap_replay_ch3_stock = nullptr;
__attribute__((used)) void* dt_cap_replay_ch3_accept = nullptr;
__attribute__((used)) void* dt_cap_replay_ch3_reject = nullptr;

void* dt_cap_send_status_pkt6_cont = nullptr;
void* dt_cap_net_recv_dispatch_cont = nullptr;

__attribute__((used)) void* dt_cap_bed_deposit_stock = nullptr;
__attribute__((used)) void* dt_cap_bed_deposit_accept_cont = nullptr;
__attribute__((used)) void* dt_cap_bed_deposit_reject = nullptr;

void* dt_cap_bed_reconcile_ret = nullptr;
void* dt_cap_bed_reconcile_stock_lo = nullptr;
void* dt_cap_bed_reconcile_cont_hi = nullptr;

// Trampoline to execute stolen 19-byte prologue of SendStatusPkt6 (0xB1E870).
__attribute__((naked)) void DT_WIN_ABI dt_cap_send_status_pkt6_orig(
    uint8_t* /*net*/,
    void* /*world*/,
    uint32_t /*tick*/,
    uint8_t* /*target_peer*/,
    uint8_t /*throttle_flag*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0xb8, %%rsp\n\t"
        "jmp *dt_cap_send_status_pkt6_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline to execute stolen 19-byte prologue of SendStatusPkt6 (build 27700264: sub 0xA8).
__attribute__((naked)) void DT_WIN_ABI dt_cap_send_status_pkt6_orig_27700264(
    uint8_t* /*net*/,
    void* /*world*/,
    uint32_t /*tick*/,
    uint8_t* /*target_peer*/,
    uint8_t /*throttle_flag*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0xa8, %%rsp\n\t"
        "jmp *dt_cap_send_status_pkt6_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline for NetRecvDispatch on build 27700264 (25-byte prologue with __chkstk probe of 0x1398).
void* dt_cap_chkstk_27700264 = nullptr;
__attribute__((naked)) void DT_WIN_ABI dt_cap_net_recv_dispatch_orig_27700264(
    uint8_t* /*net*/,
    uint8_t* /*world*/,
    uint8_t* /*peer*/,
    const StdVecU8* /*pkt*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "movl $0x1398, %%eax\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "call *dt_cap_chkstk_27700264(%%rip)\n\t"
        "subq %%rax, %%rsp\n\t"
        "jmp *dt_cap_net_recv_dispatch_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline to execute stolen 19-byte prologue of NetRecvDispatch (build 27601761: sub 0xB18).
__attribute__((naked)) void DT_WIN_ABI dt_cap_net_recv_dispatch_orig_27601761(
    uint8_t* /*net*/,
    uint8_t* /*world*/,
    uint8_t* /*peer*/,
    const StdVecU8* /*pkt*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0xb18, %%rsp\n\t"
        "jmp *dt_cap_net_recv_dispatch_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline to execute stolen 19-byte prologue of NetRecvDispatch (build 27397682: sub 0xB08).
__attribute__((naked)) void DT_WIN_ABI dt_cap_net_recv_dispatch_orig_27397682(
    uint8_t* /*net*/,
    uint8_t* /*world*/,
    uint8_t* /*peer*/,
    const StdVecU8* /*pkt*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0xb08, %%rsp\n\t"
        "jmp *dt_cap_net_recv_dispatch_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline to execute stolen 19-byte prologue of NetRecvDispatch (build 27267753: sub 0xAE8).
__attribute__((naked)) void DT_WIN_ABI dt_cap_net_recv_dispatch_orig_27267753(
    uint8_t* /*net*/,
    uint8_t* /*world*/,
    uint8_t* /*peer*/,
    const StdVecU8* /*pkt*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0xae8, %%rsp\n\t"
        "jmp *dt_cap_net_recv_dispatch_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline to execute stolen 19-byte prologue of NetRecvDispatch (build 27184849: sub 0x868).
__attribute__((naked)) void DT_WIN_ABI dt_cap_net_recv_dispatch_orig_27184849(
    uint8_t* /*net*/,
    uint8_t* /*world*/,
    uint8_t* /*peer*/,
    const StdVecU8* /*pkt*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0x868, %%rsp\n\t"
        "jmp *dt_cap_net_recv_dispatch_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Trampoline to execute stolen 19-byte prologue of NetRecvDispatch (build 27140130: sub 0x888).
__attribute__((naked)) void DT_WIN_ABI dt_cap_net_recv_dispatch_orig_27140130(
    uint8_t* /*net*/,
    uint8_t* /*world*/,
    uint8_t* /*peer*/,
    const StdVecU8* /*pkt*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0x888, %%rsp\n\t"
        "jmp *dt_cap_net_recv_dispatch_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((used)) uint8_t DT_WIN_ABI dt_cap_replay_accept_ext(uint32_t channel, uint32_t slot, uint32_t seq) {
    if (channel >= dt_mp_opt::kReplayChannels)
        return 0u;
    const dt_mp_opt::BankRoute r = dt_mp_opt::route_slot(slot);
    if (r.kind != dt_mp_opt::BankKind::Extended)
        return 0u;
    dt_mp_opt::ReplayWindow& w = g_ext_replay[channel][r.index];
    if (w.active == 0u) {
        dt_mp_opt::init_replay_window(w, seq);
        return 1u;
    }
    return g_stock_replay_accept ? g_stock_replay_accept(&w, seq) : 0u;
}

__attribute__((used, target("general-regs-only")))
void DT_WIN_ABI dt_cap_reset_ext_replay_slot(uint32_t slot) {
    const dt_mp_opt::BankRoute r = dt_mp_opt::route_slot(slot);
    if (r.kind != dt_mp_opt::BankKind::Extended)
        return;
    for (uint32_t ch = 0u; ch < dt_mp_opt::kReplayChannels; ++ch)
        dt_mp_opt::reset_replay_window(g_ext_replay[ch][r.index]);
}

__attribute__((used, target("general-regs-only")))
uint8_t DT_WIN_ABI dt_cap_bed_deposit_check_ext(uint32_t bed_idx, uint32_t slot, const uint8_t* pkt) {
    if (!pkt)
        return 0u;
    const uint32_t pkt_seq = *reinterpret_cast<const uint32_t*>(pkt);
    const bool allow_jump = (pkt[4] != 0u);
    return dt_mp_opt::ext_bed_deposit_accept(dt_mp_opt::g_mp_state, bed_idx, slot, pkt_seq, allow_jump) ? 1u : 0u;
}

// 1. Avatar spawn loop continuation (wraps rdi once at rbx == 8 so slots 8..15 cycle templates 0..7).
__attribute__((naked)) void dt_cap_avatar_loop_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "je 3f\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "3:\n\t"
        "movq dt_cap_avatar_reset_off(%%rip), %%rdi\n\t"
        "addq %%r14, %%rdi\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_avatar_loop_27366926_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "je 3f\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "3:\n\t"
        "movq dt_cap_avatar_reset_off(%%rip), %%rdi\n\t"
        "addq %%r12, %%rdi\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27700264 carries avatar loop index in %rdi, descriptor cursor in %r14, World* in %rbp.
__attribute__((naked)) void dt_cap_avatar_loop_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rdi\n\t"
        "je 3f\n\t"
        "cmpq $16, %%rdi\n\t"
        "jae 2f\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "3:\n\t"
        "movq dt_cap_avatar_reset_off(%%rip), %%r14\n\t"
        "addq %%rbp, %%r14\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27535554 carries avatar loop index in %rbx, descriptor cursor in %rsi, World* in %r14.
__attribute__((naked)) void dt_cap_avatar_loop_27535554_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "je 3f\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "3:\n\t"
        "movq dt_cap_avatar_reset_off(%%rip), %%rsi\n\t"
        "addq %%r14, %%rsi\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27601761 carries avatar loop index in %rbx, descriptor cursor in %rbp, World* in %r14.
__attribute__((naked)) void dt_cap_avatar_loop_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "je 3f\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "3:\n\t"
        "movq dt_cap_avatar_reset_off(%%rip), %%rbp\n\t"
        "addq %%r14, %%rbp\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27427751 carries the avatar loop index in %rsi (with World* in %r14).
__attribute__((naked)) void dt_cap_avatar_loop_27427751_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rsi\n\t"
        "je 3f\n\t"
        "cmpq $16, %%rsi\n\t"
        "jae 2f\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "3:\n\t"
        "movq dt_cap_avatar_reset_off(%%rip), %%rdi\n\t"
        "addq %%r14, %%rdi\n\t"
        "jmp *dt_cap_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

// 2. SteamID write on join (27267753: r13 + 0x15EF0; 27184849: rbp + 0x156B0; 27140130: rbp + 0x15430).
__attribute__((naked)) void dt_cap_steamid_write_27184849_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rsi, 0x156B0(%%rbp,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rsi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_write_27140130_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rsi, 0x15430(%%rbp,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rsi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 3. SteamID duplicate check (27267753: r13+rcx+0x15EF0; 27184849: rbp+r8+0x156B0; 27140130: rbp+rcx+0x15430).
// Preserves ZF for the immediately following jne (popq does not touch EFLAGS).
__attribute__((naked)) void dt_cap_steamid_dup_27184849_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r8\n\t"
        "jae 1f\n\t"
        "cmpq 0x156B0(%%rbp,%%r8,8), %%rsi\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r8\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "cmpq -64(%%rcx,%%r8,8), %%rsi\n\t"
        "popq %%rcx\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_dup_27140130_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rcx\n\t"
        "jae 1f\n\t"
        "cmpq %%rsi, 0x15430(%%rbp,%%rcx,8)\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rcx\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq %%rsi, -64(%%rax,%%rcx,8)\n\t"
        "popq %%rax\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 4. SteamID clear on disconnect (27267753: r12/rbx/0x15EF0; 27184849: r12/rbx/0x156B0; 27140130: rsi/rax/0x15430).
__attribute__((naked)) void dt_cap_steamid_clear_27184849_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "jae 1f\n\t"
        "movq $0, 0x156B0(%%r12,%%rbx,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "movq $0, -64(%%rax,%%rbx,8)\n\t"
        "popq %%rax\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_clear_27140130_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq $0, 0x15430(%%rsi,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq $0, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 5. SteamID read site 1 (27267753: 0x15EF0; 27184849: 0x156B0; 27140130: 0x15430).
__attribute__((naked)) void dt_cap_steamid_read1_27184849_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x156B0(%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_read1_27140130_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x15430(%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 6. SteamID read site 2 (27267753: 0x15EF0; 27184849: 0x156B0; 27140130: 0x15430).
__attribute__((naked)) void dt_cap_steamid_read2_27184849_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r12\n\t"
        "jae 1f\n\t"
        "movq 0x156B0(%%rbx,%%r12,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r12\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r13\n\t"
        "movq -64(%%r13,%%r12,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r13d, %%r13d\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_read2_27140130_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r12\n\t"
        "jae 1f\n\t"
        "movq 0x15430(%%rbx,%%r12,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r12\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r13\n\t"
        "movq -64(%%r13,%%r12,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r13d, %%r13d\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 7. LookupSteamIdBySlot guard+load (27267753: esi, rbx+0x15EF0 -> r10; 27184849: 0x156B0; 27140130: 0x15430).
__attribute__((naked)) void dt_cap_steamid_lookup_27184849_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%esi\n\t"
        "jae 1f\n\t"
        "movl %%esi, %%eax\n\t"
        "movq 0x156B0(%%rbx,%%rax,8), %%r10\n\t"
        "jmp *dt_cap_steamid_lookup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%esi\n\t"
        "jae 2f\n\t"
        "movl %%esi, %%eax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r10\n\t"
        "movq -64(%%r10,%%rax,8), %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_lookup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_lookup_27140130_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%r8d\n\t"
        "jae 1f\n\t"
        "movl %%r8d, %%eax\n\t"
        "movq 0x15430(%%rcx,%%rax,8), %%rdi\n\t"
        "jmp *dt_cap_steamid_lookup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%r8d\n\t"
        "jae 2f\n\t"
        "movl %%r8d, %%eax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rdi\n\t"
        "movq -64(%%rdi,%%rax,8), %%rdi\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_lookup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 8. Roster RB-tree slot selection (27267753: rsi+0x15F30; 27184849: r10+0x156F0; 27140130: r10+0x15470).
__attribute__((naked)) void dt_cap_roster_get_27184849_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%ecx\n\t"
        "jae 2f\n\t"
        "leaq 0x156F0(%%r10,%%rdx), %%rax\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%ecx\n\t"
        "jae 1f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%rax\n\t"
        "leaq -0x180(%%rax,%%rdx), %%rax\n\t"
        "1:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_roster_get_27140130_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%ecx\n\t"
        "jae 2f\n\t"
        "leaq 0x15470(%%r10,%%rdx), %%rax\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%ecx\n\t"
        "jae 1f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%rax\n\t"
        "leaq -0x180(%%rax,%%rdx), %%rax\n\t"
        "1:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 9. Hold pair write (27267753: r13+0x11230/4; 27184849: rbp+0x10FD0/4; 27140130: rbp+0x10E10/4).
__attribute__((naked)) void dt_cap_hold_write_27184849_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, 0x10FD0(%%rbp,%%rax,8)\n\t"
        "movl %%ecx, 0x10FD4(%%rbp,%%rax,8)\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r8\n\t"
        "leaq dt_cap_ext_hold_pairs(%%rip), %%r8\n\t"
        "movl %%edx, -64(%%r8,%%rax,8)\n\t"
        "movl %%ecx, -60(%%r8,%%rax,8)\n\t"
        "popq %%r8\n\t"
        "2:\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_hold_write_27140130_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, 0x10E10(%%rbp,%%rax,8)\n\t"
        "movl %%ecx, 0x10E14(%%rbp,%%rax,8)\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r8\n\t"
        "leaq dt_cap_ext_hold_pairs(%%rip), %%r8\n\t"
        "movl %%edx, -64(%%r8,%%rax,8)\n\t"
        "movl %%ecx, -60(%%r8,%%rax,8)\n\t"
        "popq %%r8\n\t"
        "2:\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 10. Remote bed grain mass store (27267753: r13+0x16640, stride 0x340, off 0x318; 27184849: 0x15DE0; 27140130: 0x15A40).
__attribute__((naked)) void dt_cap_grain_store_27184849_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "imulq $0x360, %%rax, %%rax\n\t"
        "addq 0x15DE0(%%rbp), %%rax\n\t"
        "vmovss %%xmm0, 0x328(%%rax,%%r9,4)\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_cap_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r9, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "movb $1, dt_cap_ext_grain_any(%%rip)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_grain_store_27140130_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "imulq $0x360, %%rax, %%rax\n\t"
        "addq 0x15A40(%%rbp), %%rax\n\t"
        "vmovss %%xmm0, 0x328(%%rax,%%r9,4)\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_cap_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r9, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "movb $1, dt_cap_ext_grain_any(%%rip)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 11a..11d & 12: Replay window channels 0..3 and BedDepositApply slot guards.
// Leaf fast-path guards (slot < 8 or slot >= 16) incur zero stack traffic; extended slots 8..15
// jump to paired SEH-annotated .seh_proc frames covering the 0x20-byte Win64 shadow-space call.
void dt_cap_replay_ch0_asm();
void dt_cap_replay_ch0_27267753_asm();
void dt_cap_replay_ch0_27397682_asm();
void dt_cap_replay_ch0_27601761_asm();
void dt_cap_replay_ch0_27634278_asm();
void dt_cap_replay_ch0_27700264_asm();
void dt_cap_replay_ch1_asm();
void dt_cap_replay_ch1_27267753_asm();
void dt_cap_replay_ch1_27397682_asm();
void dt_cap_replay_ch1_27601761_asm();
void dt_cap_replay_ch1_27634278_asm();
void dt_cap_replay_ch1_27700264_asm();
void dt_cap_replay_ch2_asm();
void dt_cap_replay_ch2_27267753_asm();
void dt_cap_replay_ch2_27397682_asm();
void dt_cap_replay_ch2_27601761_asm();
void dt_cap_replay_ch2_27634278_asm();
void dt_cap_replay_ch2_27700264_asm();
void dt_cap_replay_ch3_27267753_asm();
void dt_cap_replay_ch3_27397682_asm();
void dt_cap_replay_ch3_27535554_asm();
void dt_cap_replay_ch3_27601761_asm();
void dt_cap_replay_ch3_27634278_asm();
void dt_cap_replay_ch3_27700264_asm();
void dt_cap_replay_ch3_27184849_asm();
void dt_cap_replay_ch3_27140130_asm();
void dt_cap_empty_replay_27601761_asm();
void dt_cap_bed_deposit_apply_27267753_asm();
void dt_cap_bed_deposit_apply_27290801_asm();
void dt_cap_bed_deposit_apply_27314317_asm();
void dt_cap_bed_deposit_apply_27366926_asm();
void dt_cap_bed_deposit_apply_27397682_asm();
void dt_cap_bed_deposit_apply_27427751_asm();
void dt_cap_bed_deposit_apply_27489676_asm();
void dt_cap_bed_deposit_apply_27535554_asm();
void dt_cap_bed_deposit_apply_27601761_asm();
void dt_cap_bed_deposit_apply_27634278_asm();
void dt_cap_bed_deposit_apply_27700264_asm();
void dt_cap_bed_deposit_apply_27184849_asm();
void dt_cap_bed_deposit_apply_27140130_asm();

__asm__(
    ".text\n"
    // 11a. Replay window channel 0 (0xB5AFBA, 9 bytes: slot in eax, seq at pre-sub [rsp+0x294] == post-sub [rsp+0x2B4]).
    ".globl dt_cap_replay_ch0_asm\n"
    ".def dt_cap_replay_ch0_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_replay_ch0_asm:\n"
    "  cmpl $8, %eax\n"
    "  jb 1f\n"
    "  cmpl $16, %eax\n"
    "  jae 2f\n"
    "  jmp dt_cap_replay_ch0_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_replay_ch0_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch0_reject(%rip)\n"

    ".def dt_cap_replay_ch0_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_replay_ch0_ext_call\n"
    "dt_cap_replay_ch0_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl $0, %ecx\n"
    "  movl %eax, %edx\n"
    "  movl 0x2b4(%rsp), %r8d\n"
    "  call dt_cap_replay_accept_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 3f\n"
    "  jmp *dt_cap_replay_ch0_accept(%rip)\n"
    "3:\n"
    "  jmp *dt_cap_replay_ch0_dup(%rip)\n"
    ".seh_endproc\n"

    // 11b. Replay window channel 1 (0xB578F7, 9 bytes: slot in esi, seq at pre-sub [rsp+0x514] == post-sub [rsp+0x534]).
    ".globl dt_cap_replay_ch1_asm\n"
    ".def dt_cap_replay_ch1_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_replay_ch1_asm:\n"
    "  cmpl $8, %esi\n"
    "  jb 1f\n"
    "  cmpl $16, %esi\n"
    "  jae 2f\n"
    "  jmp dt_cap_replay_ch1_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_replay_ch1_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch1_reject(%rip)\n"

    ".def dt_cap_replay_ch1_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_replay_ch1_ext_call\n"
    "dt_cap_replay_ch1_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl $1, %ecx\n"
    "  movl %esi, %edx\n"
    "  movl 0x534(%rsp), %r8d\n"
    "  call dt_cap_replay_accept_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  jmp *dt_cap_replay_ch1_accept(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch1_reject(%rip)\n"
    ".seh_endproc\n"

    // 11c. Replay window channel 2 (0xB56DDE, 9 bytes: slot in edx, seq at pre-sub [rsp+0x514] == post-sub [rsp+0x534]).
    ".globl dt_cap_replay_ch2_asm\n"
    ".def dt_cap_replay_ch2_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_replay_ch2_asm:\n"
    "  cmpl $8, %edx\n"
    "  jb 1f\n"
    "  cmpl $16, %edx\n"
    "  jae 2f\n"
    "  jmp dt_cap_replay_ch2_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_replay_ch2_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch2_reject(%rip)\n"

    ".def dt_cap_replay_ch2_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_replay_ch2_ext_call\n"
    "dt_cap_replay_ch2_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl $2, %ecx\n"
    "  movl 0x534(%rsp), %r8d\n"
    "  call dt_cap_replay_accept_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  jmp *dt_cap_replay_ch2_accept(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch2_reject(%rip)\n"
    ".seh_endproc\n"

    // 11d. Replay window channel 3 (27184849: slot in esi; 27140130: slot in edi; seq at pre-sub [rsp+0x514] == post-sub [rsp+0x534]).
    ".globl dt_cap_replay_ch3_27184849_asm\n"
    ".def dt_cap_replay_ch3_27184849_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_replay_ch3_27184849_asm:\n"
    "  cmpl $8, %esi\n"
    "  jb 1f\n"
    "  cmpl $16, %esi\n"
    "  jae 2f\n"
    "  jmp dt_cap_replay_ch3_27184849_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_replay_ch3_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch3_reject(%rip)\n"

    ".def dt_cap_replay_ch3_27184849_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_replay_ch3_27184849_ext_call\n"
    "dt_cap_replay_ch3_27184849_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl $3, %ecx\n"
    "  movl %esi, %edx\n"
    "  movl 0x534(%rsp), %r8d\n"
    "  call dt_cap_replay_accept_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  jmp *dt_cap_replay_ch3_accept(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch3_reject(%rip)\n"
    ".seh_endproc\n"

    ".globl dt_cap_replay_ch3_27140130_asm\n"
    ".def dt_cap_replay_ch3_27140130_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_replay_ch3_27140130_asm:\n"
    "  cmpl $8, %edi\n"
    "  jb 1f\n"
    "  cmpl $16, %edi\n"
    "  jae 2f\n"
    "  jmp dt_cap_replay_ch3_27140130_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_replay_ch3_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch3_reject(%rip)\n"

    ".def dt_cap_replay_ch3_27140130_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_replay_ch3_27140130_ext_call\n"
    "dt_cap_replay_ch3_27140130_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl $3, %ecx\n"
    "  movl %edi, %edx\n"
    "  movl 0x534(%rsp), %r8d\n"
    "  call dt_cap_replay_accept_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  jmp *dt_cap_replay_ch3_accept(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_replay_ch3_reject(%rip)\n"
    ".seh_endproc\n"

    // 12. BedDepositApply slot guard (27184849: r12=bed_ptr, 0x15DE0; 27140130: r13=bed_ptr, 0x15A40).
    ".globl dt_cap_bed_deposit_apply_27184849_asm\n"
    ".def dt_cap_bed_deposit_apply_27184849_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_bed_deposit_apply_27184849_asm:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp dt_cap_bed_deposit_apply_27184849_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"

    ".def dt_cap_bed_deposit_apply_27184849_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_bed_deposit_apply_27184849_ext_call\n"
    "dt_cap_bed_deposit_apply_27184849_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %edi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rsi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x360, %rdi, %r12\n"
    "  addq 0x15de0(%r15), %r12\n"
    "  leaq 0x108(%r12), %rdi\n"
    "  movq 0x10(%rsi), %rax\n"
    "  movq 0x8(%rsi), %r14\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"

    ".globl dt_cap_bed_deposit_apply_27140130_asm\n"
    ".def dt_cap_bed_deposit_apply_27140130_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_bed_deposit_apply_27140130_asm:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp dt_cap_bed_deposit_apply_27140130_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"

    ".def dt_cap_bed_deposit_apply_27140130_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_bed_deposit_apply_27140130_ext_call\n"
    "dt_cap_bed_deposit_apply_27140130_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %edi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rsi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x360, %rdi, %r13\n"
    "  addq 0x15a40(%r15), %r13\n"
    "  leaq 0x108(%r13), %rdi\n"
    "  movq 0x10(%rsi), %rax\n"
    "  movq 0x8(%rsi), %r14\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"

    // Sequence offsets include the 32-byte call home area. Channel 0 has a separate duplicate path.
    ".macro emit_dt_cap_replay symbol, ext_call, slot, channel, seq, stock, accept, reject, duplicate\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    "\\symbol:\n"
    "  cmpl $8, \\slot\n"
    "  jb 1f\n"
    "  cmpl $16, \\slot\n"
    "  jae 2f\n"
    "  jmp \\ext_call\n"
    "1:\n"
    "  jmp *\\stock(%rip)\n"
    "2:\n"
    "  jmp *\\reject(%rip)\n"
    ".def \\ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc \\ext_call\n"
    "\\ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl $\\channel, %ecx\n"
    "  movl \\slot, %edx\n"
    "  movl \\seq(%rsp), %r8d\n"
    "  call dt_cap_replay_accept_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 3f\n"
    "  jmp *\\accept(%rip)\n"
    "3:\n"
    "  jmp *\\duplicate(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_replay dt_cap_replay_ch0_27267753_asm, dt_cap_replay_ch0_27267753_ext_call, %eax, 0, 0x2d4, "
    "dt_cap_replay_ch0_stock, dt_cap_replay_ch0_accept, dt_cap_replay_ch0_reject, dt_cap_replay_ch0_dup\n"
    "emit_dt_cap_replay dt_cap_replay_ch1_27267753_asm, dt_cap_replay_ch1_27267753_ext_call, %esi, 1, 0x684, "
    "dt_cap_replay_ch1_stock, dt_cap_replay_ch1_accept, dt_cap_replay_ch1_reject, dt_cap_replay_ch1_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch2_27267753_asm, dt_cap_replay_ch2_27267753_ext_call, %edx, 2, 0x684, "
    "dt_cap_replay_ch2_stock, dt_cap_replay_ch2_accept, dt_cap_replay_ch2_reject, dt_cap_replay_ch2_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch3_27267753_asm, dt_cap_replay_ch3_27267753_ext_call, %edi, 3, 0x684, "
    "dt_cap_replay_ch3_stock, dt_cap_replay_ch3_accept, dt_cap_replay_ch3_reject, dt_cap_replay_ch3_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch0_27397682_asm, dt_cap_replay_ch0_27397682_ext_call, %eax, 0, 0x2f4, "
    "dt_cap_replay_ch0_stock, dt_cap_replay_ch0_accept, dt_cap_replay_ch0_reject, dt_cap_replay_ch0_dup\n"
    "emit_dt_cap_replay dt_cap_replay_ch1_27397682_asm, dt_cap_replay_ch1_27397682_ext_call, %esi, 1, 0x6a4, "
    "dt_cap_replay_ch1_stock, dt_cap_replay_ch1_accept, dt_cap_replay_ch1_reject, dt_cap_replay_ch1_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch2_27397682_asm, dt_cap_replay_ch2_27397682_ext_call, %edx, 2, 0x6a4, "
    "dt_cap_replay_ch2_stock, dt_cap_replay_ch2_accept, dt_cap_replay_ch2_reject, dt_cap_replay_ch2_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch3_27397682_asm, dt_cap_replay_ch3_27397682_ext_call, %edi, 3, 0x6a4, "
    "dt_cap_replay_ch3_stock, dt_cap_replay_ch3_accept, dt_cap_replay_ch3_reject, dt_cap_replay_ch3_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch0_27601761_asm, dt_cap_replay_ch0_27601761_ext_call, %eax, 0, 0x304, "
    "dt_cap_replay_ch0_stock, dt_cap_replay_ch0_accept, dt_cap_replay_ch0_reject, dt_cap_replay_ch0_dup\n"
    "emit_dt_cap_replay dt_cap_replay_ch1_27601761_asm, dt_cap_replay_ch1_27601761_ext_call, %esi, 1, 0x6b4, "
    "dt_cap_replay_ch1_stock, dt_cap_replay_ch1_accept, dt_cap_replay_ch1_reject, dt_cap_replay_ch1_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch2_27601761_asm, dt_cap_replay_ch2_27601761_ext_call, %edx, 2, 0x6b4, "
    "dt_cap_replay_ch2_stock, dt_cap_replay_ch2_accept, dt_cap_replay_ch2_reject, dt_cap_replay_ch2_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch3_27601761_asm, dt_cap_replay_ch3_27601761_ext_call, %esi, 3, 0x6b4, "
    "dt_cap_replay_ch3_stock, dt_cap_replay_ch3_accept, dt_cap_replay_ch3_reject, dt_cap_replay_ch3_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch0_27634278_asm, dt_cap_replay_ch0_27634278_ext_call, %eax, 0, 0x304, "
    "dt_cap_replay_ch0_stock, dt_cap_replay_ch0_accept, dt_cap_replay_ch0_reject, dt_cap_replay_ch0_dup\n"
    "emit_dt_cap_replay dt_cap_replay_ch1_27634278_asm, dt_cap_replay_ch1_27634278_ext_call, %esi, 1, 0x6b4, "
    "dt_cap_replay_ch1_stock, dt_cap_replay_ch1_accept, dt_cap_replay_ch1_reject, dt_cap_replay_ch1_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch2_27634278_asm, dt_cap_replay_ch2_27634278_ext_call, %edx, 2, 0x6b4, "
    "dt_cap_replay_ch2_stock, dt_cap_replay_ch2_accept, dt_cap_replay_ch2_reject, dt_cap_replay_ch2_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch3_27535554_asm, dt_cap_replay_ch3_27535554_ext_call, %edi, 3, 0x6b4, "
    "dt_cap_replay_ch3_stock, dt_cap_replay_ch3_accept, dt_cap_replay_ch3_reject, dt_cap_replay_ch3_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch3_27634278_asm, dt_cap_replay_ch3_27634278_ext_call, %esi, 3, 0x6b4, "
    "dt_cap_replay_ch3_stock, dt_cap_replay_ch3_accept, dt_cap_replay_ch3_reject, dt_cap_replay_ch3_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch0_27700264_asm, dt_cap_replay_ch0_27700264_ext_call, %eax, 0, 0xb84, "
    "dt_cap_replay_ch0_stock, dt_cap_replay_ch0_accept, dt_cap_replay_ch0_reject, dt_cap_replay_ch0_dup\n"
    "emit_dt_cap_replay dt_cap_replay_ch1_27700264_asm, dt_cap_replay_ch1_27700264_ext_call, %esi, 1, 0xf34, "
    "dt_cap_replay_ch1_stock, dt_cap_replay_ch1_accept, dt_cap_replay_ch1_reject, dt_cap_replay_ch1_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch2_27700264_asm, dt_cap_replay_ch2_27700264_ext_call, %edx, 2, 0xf34, "
    "dt_cap_replay_ch2_stock, dt_cap_replay_ch2_accept, dt_cap_replay_ch2_reject, dt_cap_replay_ch2_reject\n"
    "emit_dt_cap_replay dt_cap_replay_ch3_27700264_asm, dt_cap_replay_ch3_27700264_ext_call, %esi, 3, 0xf34, "
    "dt_cap_replay_ch3_stock, dt_cap_replay_ch3_accept, dt_cap_replay_ch3_reject, dt_cap_replay_ch3_reject\n"

    // Build 27601761 empty channel-0 replay reset (@ 0xBC47F6, slot in %rax).
    ".globl dt_cap_empty_replay_27601761_asm\n"
    ".def dt_cap_empty_replay_27601761_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_empty_replay_27601761_asm:\n"
    "  cmpq $7, %rax\n"
    "  jbe 1f\n"
    "  cmpq $16, %rax\n"
    "  jae 2f\n"
    "  jmp dt_cap_empty_replay_27601761_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_empty_replay_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_empty_replay_cont(%rip)\n"
    ".def dt_cap_empty_replay_27601761_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_empty_replay_27601761_ext_call\n"
    "dt_cap_empty_replay_27601761_ext_call:\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %rdx\n"
    "  .seh_pushreg %rdx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %eax, %ecx\n"
    "  call dt_cap_reset_ext_replay_slot\n"
    "  addq $0x20, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_empty_replay_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27700264 BedDepositApply (@ 0x10E77C2): %r12 = World*, %rdi = pkt*, %rsi = bed_idx, %ebx = slot.
    ".globl dt_cap_bed_deposit_apply_27700264_asm\n"
    ".def dt_cap_bed_deposit_apply_27700264_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_bed_deposit_apply_27700264_asm:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp dt_cap_bed_deposit_apply_27700264_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".def dt_cap_bed_deposit_apply_27700264_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_bed_deposit_apply_27700264_ext_call\n"
    "dt_cap_bed_deposit_apply_27700264_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %esi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rdi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x340, %rsi, %rbp\n"
    "  addq 0x12390(%r12), %rbp\n"
    "  movq 0x8(%rdi), %rax\n"
    "  movq 0x10(%rdi), %rdx\n"
    "  leaq 0x108(%rbp), %rsi\n"
    "  movq %rsi, 0x40(%rsp)\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 BedDepositApply (@ 0x11B1E12): %r12 = World*, %rdi = pkt*, %rsi = bed_idx, %ebx = slot.
    ".globl dt_cap_bed_deposit_apply_27634278_asm\n"
    ".def dt_cap_bed_deposit_apply_27634278_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_bed_deposit_apply_27634278_asm:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp dt_cap_bed_deposit_apply_27634278_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".def dt_cap_bed_deposit_apply_27634278_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_bed_deposit_apply_27634278_ext_call\n"
    "dt_cap_bed_deposit_apply_27634278_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %esi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rdi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x340, %rsi, %rbp\n"
    "  addq 0x123c8(%r12), %rbp\n"
    "  movq 0x8(%rdi), %rax\n"
    "  movq 0x10(%rdi), %rdx\n"
    "  leaq 0x108(%rbp), %rsi\n"
    "  movq %rsi, 0x40(%rsp)\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"

    // Build 27535554 BedDepositApply (@ 0x11F95A2): %r12 = World*, %rdi = pkt*, %rsi = bed_idx, %ebx = slot.
    // Extended slots skip the stock deposit_seq write at 0x11F95F2 and jump to 0x11F960A with {rax=data, rdx=count, rbp=bed}.
    ".globl dt_cap_bed_deposit_apply_27535554_asm\n"
    ".def dt_cap_bed_deposit_apply_27535554_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_bed_deposit_apply_27535554_asm:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp dt_cap_bed_deposit_apply_27535554_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".def dt_cap_bed_deposit_apply_27535554_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_bed_deposit_apply_27535554_ext_call\n"
    "dt_cap_bed_deposit_apply_27535554_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %esi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rdi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x340, %rsi, %rbp\n"
    "  addq 0x16710(%r12), %rbp\n"
    "  movq 0x8(%rdi), %rax\n"
    "  movq 0x10(%rdi), %rdx\n"
    "  leaq 0x108(%rbp), %rsi\n"
    "  movq %rsi, 0x40(%rsp)\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 BedDepositApply (@ 0x1184192): %r12 = World*, %rdi = pkt*, %rsi = bed_idx, %ebx = slot.
    // Extended slots skip the stock deposit_seq write at 0x11841E2 and jump to 0x11841FA with {rax=data, rdx=count, rbp=bed}.
    ".globl dt_cap_bed_deposit_apply_27601761_asm\n"
    ".def dt_cap_bed_deposit_apply_27601761_asm; .scl 2; .type 32; .endef\n"
    "dt_cap_bed_deposit_apply_27601761_asm:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp dt_cap_bed_deposit_apply_27601761_ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".def dt_cap_bed_deposit_apply_27601761_ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc dt_cap_bed_deposit_apply_27601761_ext_call\n"
    "dt_cap_bed_deposit_apply_27601761_ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %esi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rdi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x340, %rsi, %rbp\n"
    "  addq 0x144c8(%r12), %rbp\n"
    "  movq 0x8(%rdi), %rax\n"
    "  movq 0x10(%rdi), %rdx\n"
    "  leaq 0x108(%rbp), %rsi\n"
    "  movq %rsi, 0x40(%rsp)\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"

    // Staging BedDepositApply uses %r14 for the World and a 0x340-byte bed stride.
    ".macro emit_dt_cap_bed_deposit_apply symbol, ext_call, beds\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    "\\symbol:\n"
    "  cmpl $8, %ebx\n"
    "  jb 1f\n"
    "  cmpl $16, %ebx\n"
    "  jae 2f\n"
    "  jmp \\ext_call\n"
    "1:\n"
    "  jmp *dt_cap_bed_deposit_stock(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"

    ".def \\ext_call; .scl 3; .type 32; .endef\n"
    ".seh_proc \\ext_call\n"
    "\\ext_call:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %edi, %ecx\n"
    "  movl %ebx, %edx\n"
    "  movq %rsi, %r8\n"
    "  call dt_cap_bed_deposit_check_ext\n"
    "  addq $0x20, %rsp\n"
    "  testb %al, %al\n"
    "  je 2f\n"
    "  imulq $0x340, %rdi, %r12\n"
    "  addq \\beds(%r14), %r12\n"
    "  leaq 0x108(%r12), %rdi\n"
    "  movq 0x10(%rsi), %rax\n"
    "  movq 0x8(%rsi), %r15\n"
    "  jmp *dt_cap_bed_deposit_accept_cont(%rip)\n"
    "2:\n"
    "  jmp *dt_cap_bed_deposit_reject(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27267753_asm, dt_cap_bed_deposit_apply_27267753_ext_call, 0x16640\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27290801_asm, dt_cap_bed_deposit_apply_27290801_ext_call, 0x16660\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27314317_asm, dt_cap_bed_deposit_apply_27314317_ext_call, 0x16680\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27366926_asm, dt_cap_bed_deposit_apply_27366926_ext_call, 0x16000\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27397682_asm, dt_cap_bed_deposit_apply_27397682_ext_call, 0x161F0\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27427751_asm, dt_cap_bed_deposit_apply_27427751_ext_call, 0x163B0\n"
    "emit_dt_cap_bed_deposit_apply dt_cap_bed_deposit_apply_27489676_asm, dt_cap_bed_deposit_apply_27489676_ext_call, 0x16450\n"
);

// 13. BedReconcile local-slot guard (27267753: world->tick 0x17384; 27184849: 0x16A58; 27140130: 0x164D8).
__attribute__((naked)) void dt_cap_bed_reconcile_27184849_asm() {
    __asm__ __volatile__(
        "cmpl $7, %%eax\n\t"
        "jbe 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl 0x16a58(%%rcx), %%edi\n\t"
        "xorl %%ebp, %%ebp\n\t"
        "cmpl $512, %%edx\n\t"
        "jae 3f\n\t"
        "subl $8, %%eax\n\t"
        "shll $3, %%edx\n\t"
        "addl %%eax, %%edx\n\t"
        "movq dt_cap_ext_bed_seq_ptr(%%rip), %%rax\n\t"
        "movl (%%rax,%%rdx,4), %%ebp\n\t"
        "3:\n\t"
        "jmp *dt_cap_bed_reconcile_cont_hi(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_cap_bed_reconcile_stock_lo(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_bed_reconcile_ret(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_bed_reconcile_27140130_asm() {
    __asm__ __volatile__(
        "cmpl $7, %%eax\n\t"
        "jbe 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl 0x164d8(%%rcx), %%edi\n\t"
        "xorl %%ebp, %%ebp\n\t"
        "cmpl $512, %%edx\n\t"
        "jae 3f\n\t"
        "subl $8, %%eax\n\t"
        "shll $3, %%edx\n\t"
        "addl %%eax, %%edx\n\t"
        "movq dt_cap_ext_bed_seq_ptr(%%rip), %%rax\n\t"
        "movl (%%rax,%%rdx,4), %%ebp\n\t"
        "3:\n\t"
        "jmp *dt_cap_bed_reconcile_cont_hi(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_cap_bed_reconcile_stock_lo(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_bed_reconcile_ret(%%rip)\n\t"
        ::: "memory"
    );
}

void DT_WIN_ABI dt_cap_dump_ext_hold_pairs(void* fp) {
    if (!fp || !g_stock_fprintf)
        return;
    for (uint32_t i = 0u; i < dt_mp_opt::kExtSlots; ++i) {
        const dt_mp_opt::HoldPair& hp = dt_cap_ext_hold_pairs[i];
        if (hp.machine_idx >= 0) {
            g_stock_fprintf(
                fp,
                " %zu:%d/%d",
                static_cast<size_t>(dt_mp_opt::kBaseSlots + i),
                hp.machine_idx,
                hp.part_idx
            );
        }
    }
}

void dt_cap_hp2_27267753_asm();
void dt_cap_hp2_27290801_asm();
void dt_cap_hp2_27314317_asm();
void dt_cap_hp2_27366926_asm();
void dt_cap_hp2_27397682_asm();
void dt_cap_hp2_27427751_asm();
void dt_cap_hp2_27489676_asm();
void dt_cap_hp2_27535554_asm();
void dt_cap_hp2_27601761_asm();
void dt_cap_hp2_27634278_asm();
void dt_cap_hp2_27700264_asm();
void dt_cap_hp2_27184849_asm();
void dt_cap_hp2_27140130_asm();
void dt_cap_hp3_27267753_asm();
void dt_cap_hp3_27290801_asm();
void dt_cap_hp3_27314317_asm();
void dt_cap_hp3_27366926_asm();
void dt_cap_hp3_27397682_asm();
void dt_cap_hp3_27427751_asm();
void dt_cap_hp3_27489676_asm();
void dt_cap_hp3_27535554_asm();
void dt_cap_hp3_27601761_asm();
void dt_cap_hp3_27634278_asm();
void dt_cap_hp3_27700264_asm();
void dt_cap_hp3_27184849_asm();
void dt_cap_hp3_27140130_asm();
void dt_cap_hp4_asm();
void dt_cap_hp4_27601761_asm();
void dt_cap_hp4_27634278_asm();
void dt_cap_hp4_27700264_asm();
void dt_cap_hp5_27184849_asm();
void dt_cap_hp5_27397682_asm();
void dt_cap_hp5_27535554_asm();
void dt_cap_hp5_27601761_asm();
void dt_cap_hp5_27634278_asm();
void dt_cap_hp5_27700264_asm();
void dt_cap_hp5_27140130_asm();
void dt_cap_hp6_asm();
void dt_cap_hp6_27267753_asm();
void dt_cap_hp6_27366926_asm();
void dt_cap_hp6_27397682_asm();
void dt_cap_hp6_27489676_asm();
void dt_cap_hp6_27535554_asm();
void dt_cap_hp6_27601761_asm();
void dt_cap_hp6_27634278_asm();
void dt_cap_hp6_27700264_asm();
void dt_cap_sid1_ban_ui_asm();
void dt_cap_sid1_ban_ui_27267753_asm();
void dt_cap_sid1_ban_ui_27290801_asm();
void dt_cap_sid1_ban_ui_27314317_asm();
void dt_cap_sid1_ban_ui_27366926_asm();
void dt_cap_sid1_ban_ui_27397682_asm();
void dt_cap_sid1_ban_ui_27427751_asm();
void dt_cap_sid1_ban_ui_27489676_asm();
void dt_cap_sid1_ban_ui_27535554_asm();
void dt_cap_sid1_ban_ui_27601761_asm();
void dt_cap_sid1_ban_ui_27634278_asm();
void dt_cap_sid1_ban_ui_27700264_asm();
void dt_cap_sid2_ban_backend_asm();
void dt_cap_sid2_ban_backend_27267753_asm();
void dt_cap_sid2_ban_backend_27290801_asm();
void dt_cap_sid2_ban_backend_27314317_asm();
void dt_cap_sid2_ban_backend_27366926_asm();
void dt_cap_sid2_ban_backend_27397682_asm();
void dt_cap_sid2_ban_backend_27427751_asm();
void dt_cap_sid2_ban_backend_27489676_asm();
void dt_cap_sid2_ban_backend_27535554_asm();
void dt_cap_sid2_ban_backend_27601761_asm();
void dt_cap_sid2_ban_backend_27634278_asm();
void dt_cap_sid2_ban_backend_27700264_asm();
void dt_cap_sid3_peer_status_asm();
void dt_cap_sid3_peer_status_27267753_asm();
void dt_cap_sid3_peer_status_27290801_asm();
void dt_cap_sid3_peer_status_27314317_asm();
void dt_cap_sid3_peer_status_27366926_asm();
void dt_cap_sid3_peer_status_27397682_asm();
void dt_cap_sid3_peer_status_27427751_asm();
void dt_cap_sid3_peer_status_27489676_asm();
void dt_cap_sid3_peer_status_27535554_asm();
void dt_cap_sid3_peer_status_27601761_asm();
void dt_cap_sid3_peer_status_27634278_asm();
void dt_cap_sid3_peer_status_27700264_asm();
void dt_cap_sid4_snap_asm();
void dt_cap_sid4_rest_asm();

} // extern "C"

namespace {

// Encode the verified World offsets as immediates to preserve the registers at each site.
template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_write_staging_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rsi, %c[SteamIds](%%r13,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rsi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_dup_staging_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rcx\n\t"
        "jae 1f\n\t"
        "cmpq %c[SteamIds](%%r13,%%rcx,8), %%rsi\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rcx\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq -64(%%rax,%%rcx,8), %%rsi\n\t"
        "popq %%rax\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_clear_staging_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "jae 1f\n\t"
        "movq $0, %c[SteamIds](%%r12,%%rbx,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "movq $0, -64(%%rax,%%rbx,8)\n\t"
        "popq %%rax\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_read1_staging_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %c[SteamIds](%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_read2_staging_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r12\n\t"
        "jae 1f\n\t"
        "movq %c[SteamIds](%%rbx,%%r12,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r12\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r13\n\t"
        "movq -64(%%r13,%%r12,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r13d, %%r13d\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_lookup_staging_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%esi\n\t"
        "jae 1f\n\t"
        "movl %%esi, %%eax\n\t"
        "movq %c[SteamIds](%%rbx,%%rax,8), %%r10\n\t"
        "jmp *dt_cap_steamid_lookup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%esi\n\t"
        "jae 2f\n\t"
        "movl %%esi, %%eax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r10\n\t"
        "movq -64(%%r10,%%rax,8), %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_lookup_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t Roster>
__attribute__((naked)) void dt_cap_roster_get_staging_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%ecx\n\t"
        "jae 2f\n\t"
        "leaq %c[Roster](%%rsi,%%rdx), %%rax\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%ecx\n\t"
        "jae 1f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%rax\n\t"
        "leaq -0x180(%%rax,%%rdx), %%rax\n\t"
        "1:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        :: [Roster] "i" (Roster) : "memory"
    );
}

// The v0.2 join path carries the incoming ID in rdi and the peer slot in r9.
template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_write_v02_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rdi, %c[SteamIds](%%r13,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rdi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_dup_v02_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "cmpq %c[SteamIds](%%r13,%%r9,8), %%rdi\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq -64(%%rax,%%r9,8), %%rdi\n\t"
        "popq %%rax\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

// Staging 3 also changed register allocation for leave, lookup and roster selection.
template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_clear_27397682_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "jae 1f\n\t"
        "movq $0, %c[SteamIds](%%rbp,%%rbx,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "movq $0, -64(%%rax,%%rbx,8)\n\t"
        "popq %%rax\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_read1_27397682_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %c[SteamIds](%%rcx,%%rax,8), %%rsi\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rsi\n\t"
        "movq -64(%%rsi,%%rax,8), %%rsi\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%esi, %%esi\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t SteamIds>
__attribute__((naked)) void dt_cap_steamid_read2_27397682_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %c[SteamIds](%%rsi,%%rax,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r13\n\t"
        "movq -64(%%r13,%%rax,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r13d, %%r13d\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        :: [SteamIds] "i" (SteamIds) : "memory"
    );
}

template<uint32_t Roster>
__attribute__((naked)) void dt_cap_roster_get_27397682_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%ebx\n\t"
        "jae 2f\n\t"
        "leaq %c[Roster](%%rsi,%%rax), %%rbp\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%ebx\n\t"
        "jae 1f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%rbp\n\t"
        "leaq -0x180(%%rbp,%%rax), %%rbp\n\t"
        "1:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        :: [Roster] "i" (Roster) : "memory"
    );
}

template<uint32_t HoldPairs>
__attribute__((naked)) void dt_cap_hold_write_staging_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, %c[HoldPairs](%%r13,%%rax,8)\n\t"
        "movl %%ecx, %c[HoldPairsPart](%%r13,%%rax,8)\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r8\n\t"
        "leaq dt_cap_ext_hold_pairs(%%rip), %%r8\n\t"
        "movl %%edx, -64(%%r8,%%rax,8)\n\t"
        "movl %%ecx, -60(%%r8,%%rax,8)\n\t"
        "popq %%r8\n\t"
        "2:\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        :: [HoldPairs] "i" (HoldPairs), [HoldPairsPart] "i" (HoldPairs + 4u) : "memory"
    );
}

template<uint32_t Beds>
__attribute__((naked)) void dt_cap_grain_store_staging_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "imulq $0x340, %%rax, %%rax\n\t"
        "addq %c[Beds](%%r13), %%rax\n\t"
        "vmovss %%xmm0, 0x318(%%rax,%%r9,4)\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_cap_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r9, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "movb $1, dt_cap_ext_grain_any(%%rip)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        :: [Beds] "i" (Beds) : "memory"
    );
}

template<uint32_t Tick>
__attribute__((naked)) void dt_cap_bed_reconcile_staging_asm() {
    __asm__ __volatile__(
        "cmpl $7, %%eax\n\t"
        "jbe 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl %c[Tick](%%rcx), %%edi\n\t"
        "xorl %%ebp, %%ebp\n\t"
        "cmpl $512, %%edx\n\t"
        "jae 3f\n\t"
        "subl $8, %%eax\n\t"
        "shll $3, %%edx\n\t"
        "addl %%eax, %%edx\n\t"
        "movq dt_cap_ext_bed_seq_ptr(%%rip), %%rax\n\t"
        "movl (%%rax,%%rdx,4), %%ebp\n\t"
        "3:\n\t"
        "jmp *dt_cap_bed_reconcile_cont_hi(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_cap_bed_reconcile_stock_lo(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_bed_reconcile_ret(%%rip)\n\t"
        :: [Tick] "i" (Tick) : "memory"
    );
}

// Build 27700264 BedReconcile loads world->tick (0x129E4) into %ebp and deposit_seq into %edi.
__attribute__((naked)) void dt_cap_bed_reconcile_27700264_asm() {
    __asm__ __volatile__(
        "cmpl $7, %%eax\n\t"
        "jbe 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl 0x129E4(%%rcx), %%ebp\n\t"
        "xorl %%edi, %%edi\n\t"
        "cmpl $512, %%edx\n\t"
        "jae 3f\n\t"
        "subl $8, %%eax\n\t"
        "shll $3, %%edx\n\t"
        "addl %%eax, %%edx\n\t"
        "movq dt_cap_ext_bed_seq_ptr(%%rip), %%rax\n\t"
        "movl (%%rax,%%rdx,4), %%edi\n\t"
        "3:\n\t"
        "jmp *dt_cap_bed_reconcile_cont_hi(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_cap_bed_reconcile_stock_lo(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_bed_reconcile_ret(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27700264 SteamID / Roster / HoldPair / GrainStore trampolines (0x11E10, 0x11E50, [rcx+0xDF58]+0x58, 0x12390).
__attribute__((naked)) void dt_cap_steamid_write_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rsi, 0x11E10(%%r12,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rsi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_dup_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r8\n\t"
        "jae 1f\n\t"
        "cmpq 0x11E10(%%r12,%%r8,8), %%rsi\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r8\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq -64(%%rax,%%r8,8), %%rsi\n\t"
        "popq %%rax\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_clear_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbp\n\t"
        "jae 1f\n\t"
        "movq $0, 0x11E10(%%rbx,%%rbp,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rbp\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "movq $0, -64(%%rax,%%rbp,8)\n\t"
        "popq %%rax\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_read1_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x11E10(%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27700264 read2 (@ 0xF721BB): World* in %rsi, slot in %rax, out in %r13.
__attribute__((naked)) void dt_cap_steamid_read2_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x11E10(%%rsi,%%rax,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r13\n\t"
        "movq -64(%%r13,%%rax,8), %%r13\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r13d, %%r13d\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27700264 outlined roster_select_tree (@ 0xEF2B6E): %r8 = slot, %rax = slot*0x30, %rcx = World*, out %r12.
__attribute__((naked)) void dt_cap_roster_get_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r8\n\t"
        "jae 1f\n\t"
        "leaq 0x11E50(%%rcx,%%rax), %%r12\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r8\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%r12\n\t"
        "leaq -0x180(%%r12,%%rax), %%r12\n\t"
        "2:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27700264 hold_write (@ 0xB6FB8B): %rcx holds [World+0xDF58]; %rax = slot, %edx = mach, %r8d = part.
__attribute__((naked)) void dt_cap_hold_write_27700264_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, 0x58(%%rcx,%%rax,8)\n\t"
        "movl %%r8d, 0x5C(%%rcx,%%rax,8)\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r9\n\t"
        "leaq dt_cap_ext_hold_pairs(%%rip), %%r9\n\t"
        "movl %%edx, -64(%%r9,%%rax,8)\n\t"
        "movl %%r8d, -60(%%r9,%%rax,8)\n\t"
        "popq %%r9\n\t"
        "2:\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27700264 grain_store (@ 0xB71C1F): %r12 = World*, %r8 = slot, %rax = bed_idx, %xmm0 = mass.
__attribute__((naked)) void dt_cap_grain_store_27700264_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r8\n\t"
        "jae 1f\n\t"
        "imulq $0x340, %%rax, %%rax\n\t"
        "addq 0x12390(%%r12), %%rax\n\t"
        "vmovss %%xmm0, 0x318(%%rax,%%r8,4)\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r8\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_cap_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r8, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "movb $1, dt_cap_ext_grain_any(%%rip)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27634278 BedReconcile loads world->tick (0x12C04) into %ebp and deposit_seq into %edi.
__attribute__((naked)) void dt_cap_bed_reconcile_27634278_asm() {
    __asm__ __volatile__(
        "cmpl $7, %%eax\n\t"
        "jbe 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl 0x12C04(%%rcx), %%ebp\n\t"
        "xorl %%edi, %%edi\n\t"
        "cmpl $512, %%edx\n\t"
        "jae 3f\n\t"
        "subl $8, %%eax\n\t"
        "shll $3, %%edx\n\t"
        "addl %%eax, %%edx\n\t"
        "movq dt_cap_ext_bed_seq_ptr(%%rip), %%rax\n\t"
        "movl (%%rax,%%rdx,4), %%edi\n\t"
        "3:\n\t"
        "jmp *dt_cap_bed_reconcile_cont_hi(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_cap_bed_reconcile_stock_lo(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_bed_reconcile_ret(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27634278 SteamID / Roster / HoldPair / GrainStore trampolines (0x11E30, 0x11E70, [rbx+0xDF98]+0x58, 0x123C8).
__attribute__((naked)) void dt_cap_steamid_write_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rdi, 0x11E30(%%rbx,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rdi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_dup_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r10\n\t"
        "jae 1f\n\t"
        "cmpq 0x11E30(%%rbx,%%r10,8), %%rdi\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r10\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq -64(%%rax,%%r10,8), %%rdi\n\t"
        "popq %%rax\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_clear_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbp\n\t"
        "jae 1f\n\t"
        "movq $0, 0x11E30(%%rbx,%%rbp,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rbp\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "movq $0, -64(%%rax,%%rbp,8)\n\t"
        "popq %%rax\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_steamid_read1_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x11E30(%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27634278 read2 (@ 0x102B1F3): World* in %rsi, slot in %rax, out in %r12.
__attribute__((naked)) void dt_cap_steamid_read2_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x11E30(%%rsi,%%rax,8), %%r12\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%r12\n\t"
        "movq -64(%%r12,%%rax,8), %%r12\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r12d, %%r12d\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27634278 outlined roster_select_tree (@ 0xF9BBEE): %r8 = slot, %rax = slot*0x30, %rcx = World*, out %r12.
__attribute__((naked)) void dt_cap_roster_get_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r8\n\t"
        "jae 1f\n\t"
        "leaq 0x11E70(%%rcx,%%rax), %%r12\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r8\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%r12\n\t"
        "leaq -0x180(%%r12,%%rax), %%r12\n\t"
        "2:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27634278 hold_write (@ 0xBD1FDF): %rcx already holds [World+0xDF98]; %rax = slot, %edx = mach, %r8d = part.
__attribute__((naked)) void dt_cap_hold_write_27634278_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, 0x58(%%rcx,%%rax,8)\n\t"
        "movl %%r8d, 0x5C(%%rcx,%%rax,8)\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r9\n\t"
        "leaq dt_cap_ext_hold_pairs(%%rip), %%r9\n\t"
        "movl %%edx, -64(%%r9,%%rax,8)\n\t"
        "movl %%r8d, -60(%%r9,%%rax,8)\n\t"
        "popq %%r9\n\t"
        "2:\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_grain_store_27634278_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "imulq $0x340, %%rax, %%rax\n\t"
        "addq 0x123C8(%%rbx), %%rax\n\t"
        "vmovss %%xmm0, 0x318(%%rax,%%r9,4)\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_cap_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r9, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "movb $1, dt_cap_ext_grain_any(%%rip)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Build 27601761 BedReconcile loads world->tick into %ebp and deposit_seq into %edi (swapped vs earlier staging).
template<uint32_t Offset>
__attribute__((naked)) void dt_cap_bed_reconcile_27601761_asm() {
    __asm__ __volatile__(
        "cmpl $7, %%eax\n\t"
        "jbe 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl %c[Offset](%%rcx), %%ebp\n\t"
        "xorl %%edi, %%edi\n\t"
        "cmpl $512, %%edx\n\t"
        "jae 3f\n\t"
        "subl $8, %%eax\n\t"
        "shll $3, %%edx\n\t"
        "addl %%eax, %%edx\n\t"
        "movq dt_cap_ext_bed_seq_ptr(%%rip), %%rax\n\t"
        "movl (%%rax,%%rdx,4), %%edi\n\t"
        "3:\n\t"
        "jmp *dt_cap_bed_reconcile_cont_hi(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_cap_bed_reconcile_stock_lo(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_cap_bed_reconcile_ret(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

// Builds 27535554 and 27601761 share register assignments except for roster selection.
template<uint32_t Offset>
__attribute__((naked)) void dt_cap_steamid_write_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rdi, %c[Offset](%%rbx,%%rax,8)\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rdi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_write_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

template<uint32_t Offset>
__attribute__((naked)) void dt_cap_steamid_dup_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r10\n\t"
        "jae 1f\n\t"
        "cmpq %c[Offset](%%rbx,%%r10,8), %%rdi\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r10\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq -64(%%rax,%%r10,8), %%rdi\n\t"
        "popq %%rax\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_cap_steamid_dup_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

template<uint32_t Offset>
__attribute__((naked)) void dt_cap_steamid_clear_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbp\n\t"
        "jae 1f\n\t"
        "movq $0, %c[Offset](%%rbx,%%rbp,8)\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rbp\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rax\n\t"
        "movq $0, -64(%%rax,%%rbp,8)\n\t"
        "popq %%rax\n\t"
        "2:\n\t"
        "jmp *dt_cap_steamid_clear_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

template<uint32_t Offset>
__attribute__((naked)) void dt_cap_steamid_read1_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %c[Offset](%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_cap_steamid_read1_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

template<uint32_t Offset>
__attribute__((naked)) void dt_cap_steamid_read2_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %c[Offset](%%rbx,%%rax,8), %%rbp\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_cap_ext_steam_ids(%%rip), %%rbp\n\t"
        "movq -64(%%rbp,%%rax,8), %%rbp\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebp, %%ebp\n\t"
        "jmp *dt_cap_steamid_read2_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

__attribute__((naked)) void dt_cap_roster_get_27535554_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%esi\n\t"
        "jae 2f\n\t"
        "leaq 0x15F50(%%rbx,%%rax), %%r13\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%esi\n\t"
        "jae 1f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%r13\n\t"
        "leaq -0x180(%%r13,%%rax), %%r13\n\t"
        "1:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void dt_cap_roster_get_27601761_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%esi\n\t"
        "jae 2f\n\t"
        "leaq 0x13DB0(%%rbx,%%rax), %%r14\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%esi\n\t"
        "jae 1f\n\t"
        "leaq dt_cap_ext_roster(%%rip), %%r14\n\t"
        "leaq -0x180(%%r14,%%rax), %%r14\n\t"
        "1:\n\t"
        "jmp *dt_cap_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

template<uint32_t Offset>
__attribute__((naked)) void dt_cap_hold_write_27601761_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, %c[Offset](%%rbx,%%rax,8)\n\t"
        "movl %%ecx, %c[Part](%%rbx,%%rax,8)\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r8\n\t"
        "leaq dt_cap_ext_hold_pairs(%%rip), %%r8\n\t"
        "movl %%edx, -64(%%r8,%%rax,8)\n\t"
        "movl %%ecx, -60(%%r8,%%rax,8)\n\t"
        "popq %%r8\n\t"
        "2:\n\t"
        "jmp *dt_cap_hold_write_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset), [Part] "i" (Offset + 4u) : "memory"
    );
}

template<uint32_t Offset>
__attribute__((naked)) void dt_cap_grain_store_27601761_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "imulq $0x340, %%rax, %%rax\n\t"
        "addq %c[Offset](%%rbx), %%rax\n\t"
        "vmovss %%xmm0, 0x318(%%rax,%%r9,4)\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_cap_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r9, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "movb $1, dt_cap_ext_grain_any(%%rip)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_cap_grain_store_cont(%%rip)\n\t"
        :: [Offset] "i" (Offset) : "memory"
    );
}

} // namespace

// Win64 SEH-annotated trampolines for 16p hold_pairs[8..15] readers and steam_ids[8..15] sites.
__asm__(
    ".text\n"
    // HP2 (27184849): scan ext hold_pairs[0..7] skipping local_slot (%edx) for (%r12d, %esi).
    ".globl dt_cap_hp2_27184849_asm\n"
    ".def dt_cap_hp2_27184849_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp2_27184849_asm\n"
    "dt_cap_hp2_27184849_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %edx, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %r12d\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq 0x10F80(%rax), %rcx\n"
    "  movq 0x10F78(%rax), %rax\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    ".seh_endproc\n"

    // HP2 (27140130): same scan, stolen movqs use +0x10DC0 / +0x10DB8.
    ".globl dt_cap_hp2_27140130_asm\n"
    ".def dt_cap_hp2_27140130_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp2_27140130_asm\n"
    "dt_cap_hp2_27140130_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %edx, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %r12d\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq 0x10DC0(%rax), %rcx\n"
    "  movq 0x10DB8(%rax), %rax\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    ".seh_endproc\n"

    // HP3 (27184849): indexed load of hold_pairs[%rsi] into %r13 for %rsi in 0..15.
    ".globl dt_cap_hp3_27184849_asm\n"
    ".def dt_cap_hp3_27184849_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp3_27184849_asm\n"
    "dt_cap_hp3_27184849_asm:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rsi\n"
    "  jae 1f\n"
    "  movq 0x10FD0(%rdi,%rsi,8), %r13\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r13\n"
    "  movq -64(%r13,%rsi,8), %r13\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"

    // HP3 (27140130): indexed load of hold_pairs[%rsi] into %r13 (+0x10E10).
    ".globl dt_cap_hp3_27140130_asm\n"
    ".def dt_cap_hp3_27140130_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp3_27140130_asm\n"
    "dt_cap_hp3_27140130_asm:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rsi\n"
    "  jae 1f\n"
    "  movq 0x10E10(%rdi,%rsi,8), %r13\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r13\n"
    "  movq -64(%r13,%rsi,8), %r13\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"

    // HP4 (both builds): pointer-walk step (%r9 .. %r12) seamlessly continues across dt_cap_ext_hold_pairs[0..7].
    ".globl dt_cap_hp4_asm\n"
    ".def dt_cap_hp4_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp4_asm\n"
    "dt_cap_hp4_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r9\n"
    "  cmpq %r9, %r12\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r9\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r9\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "2:\n"
    "  movq %r12, %r9\n"
    "  jmp *dt_cap_hp4_exit(%rip)\n"
    ".seh_endproc\n"

    // HP5 continues across the extended hold pairs. Staging 3 keeps the end pointer in r12.
    ".macro emit_dt_cap_hp5 symbol, end_reg\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  .seh_endprologue\n"
    "  addq $8, %rdi\n"
    "  cmpq \\end_reg, %rdi\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %rdi\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %rdi\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "2:\n"
    "  movq \\end_reg, %rdi\n"
    "  jmp *dt_cap_hp5_exit(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_hp5 dt_cap_hp5_27184849_asm, %r13\n"
    "emit_dt_cap_hp5 dt_cap_hp5_27397682_asm, %r12\n"

    // HP5 (27140130): pointer-walk step (%r11 .. %r13) continues across dt_cap_ext_hold_pairs[0..7].
    ".globl dt_cap_hp5_27140130_asm\n"
    ".def dt_cap_hp5_27140130_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp5_27140130_asm\n"
    "dt_cap_hp5_27140130_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r11\n"
    "  cmpq %r13, %r11\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r11\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r11\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "2:\n"
    "  movq %r13, %r11\n"
    "  jmp *dt_cap_hp5_exit(%rip)\n"
    ".seh_endproc\n"

    // HP6 (both builds): dump ext hold_pairs[0..7] to FILE* at 0x3e0(%rsp) before trailing newline.
    ".globl dt_cap_hp6_asm\n"
    ".def dt_cap_hp6_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp6_asm\n"
    "dt_cap_hp6_asm:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movq 0x400(%rsp), %rcx\n"
    "  call dt_cap_dump_ext_hold_pairs\n"
    "  addq $0x20, %rsp\n"
    "  movq 0xc0(%rsp), %rdx\n"
    "  movq 0x3e0(%rsp), %rcx\n"
    "  jmp *dt_cap_hp6_cont(%rip)\n"
    ".seh_endproc\n"

    // SID1 (27184849): ESC Pause Menu -> Players UI Ban button visibility for slots 0..15.
    ".globl dt_cap_sid1_ban_ui_asm\n"
    ".def dt_cap_sid1_ban_ui_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid1_ban_ui_asm\n"
    "dt_cap_sid1_ban_ui_asm:\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rax\n"
    "  jae 1f\n"
    "  cmpq $0, 0x156B0(%rbx,%rax,8)\n"
    "  je 2f\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_cont(%rip)\n"
    "1:\n"
    "  cmpq $16, %rax\n"
    "  jae 2f\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %rcx\n"
    "  cmpq $0, -64(%rcx,%rax,8)\n"
    "  je 2f\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_cont(%rip)\n"
    "2:\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_skip(%rip)\n"
    ".seh_endproc\n"

    // SID2 (27184849): Host Ban backend lookup for slots 0..15.
    ".globl dt_cap_sid2_ban_backend_asm\n"
    ".def dt_cap_sid2_ban_backend_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid2_ban_backend_asm\n"
    "dt_cap_sid2_ban_backend_asm:\n"
    "  .seh_endprologue\n"
    "  cmpl $15, %r10d\n"
    "  ja 3f\n"
    "  testb %r9b, %r9b\n"
    "  je 4f\n"
    "  cmpl $8, %r10d\n"
    "  jae 1f\n"
    "  movq 0x156B0(%r11,%rax,8), %r8\n"
    "  jmp *dt_cap_sid2_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %r8\n"
    "  movq -64(%r8,%rax,8), %r8\n"
    "  jmp *dt_cap_sid2_cont(%rip)\n"
    "3:\n"
    "  jmp *dt_cap_sid2_oob(%rip)\n"
    "4:\n"
    "  jmp *dt_cap_sid2_not_host(%rip)\n"
    ".seh_endproc\n"

    // SID3 (27184849): Net peer status SteamID lookup (%r15 = World*, %edx = slot, out %r9).
    ".globl dt_cap_sid3_peer_status_asm\n"
    ".def dt_cap_sid3_peer_status_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid3_peer_status_asm\n"
    "dt_cap_sid3_peer_status_asm:\n"
    "  .seh_endprologue\n"
    "  cmpl $8, %edx\n"
    "  jae 1f\n"
    "  movq 0x156B0(%r15,%rdx,8), %r9\n"
    "  jmp *dt_cap_sid3_cont(%rip)\n"
    "1:\n"
    "  cmpl $16, %edx\n"
    "  jae 2f\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %r9\n"
    "  movq -64(%r9,%rdx,8), %r9\n"
    "2:\n"
    "  jmp *dt_cap_sid3_cont(%rip)\n"
    ".seh_endproc\n"

    // SID4a (27184849): World reload/transition SteamID snapshot for slots 8..15.
    ".globl dt_cap_sid4_snap_asm\n"
    ".def dt_cap_sid4_snap_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid4_snap_asm\n"
    "dt_cap_sid4_snap_asm:\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %rdx\n"
    "  .seh_pushreg %rdx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  .seh_endprologue\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %rcx\n"
    "  leaq dt_cap_reload_steam_ids(%rip), %rdx\n"
    "  movq 0(%rcx), %r8;  movq %r8, 0(%rdx)\n"
    "  movq 8(%rcx), %r8;  movq %r8, 8(%rdx)\n"
    "  movq 16(%rcx), %r8; movq %r8, 16(%rdx)\n"
    "  movq 24(%rcx), %r8; movq %r8, 24(%rdx)\n"
    "  movq 32(%rcx), %r8; movq %r8, 32(%rdx)\n"
    "  movq 40(%rcx), %r8; movq %r8, 40(%rdx)\n"
    "  movq 48(%rcx), %r8; movq %r8, 48(%rdx)\n"
    "  movq 56(%rcx), %r8; movq %r8, 56(%rdx)\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  vmovq 0x156B0(%rdi), %xmm9\n"
    "  vmovq 0x156C0(%rdi), %xmm8\n"
    "  jmp *dt_cap_sid4_snap_cont(%rip)\n"
    ".seh_endproc\n"

    // SID4b (27184849): World reload/transition SteamID restore for slots 8..15.
    ".globl dt_cap_sid4_rest_asm\n"
    ".def dt_cap_sid4_rest_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid4_rest_asm\n"
    "dt_cap_sid4_rest_asm:\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %rdx\n"
    "  .seh_pushreg %rdx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  .seh_endprologue\n"
    "  leaq dt_cap_reload_steam_ids(%rip), %rcx\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %rdx\n"
    "  movq 0(%rcx), %r8;  movq %r8, 0(%rdx)\n"
    "  movq 8(%rcx), %r8;  movq %r8, 8(%rdx)\n"
    "  movq 16(%rcx), %r8; movq %r8, 16(%rdx)\n"
    "  movq 24(%rcx), %r8; movq %r8, 24(%rdx)\n"
    "  movq 32(%rcx), %r8; movq %r8, 32(%rdx)\n"
    "  movq 40(%rcx), %r8; movq %r8, 40(%rdx)\n"
    "  movq 48(%rcx), %r8; movq %r8, 48(%rdx)\n"
    "  movq 56(%rcx), %r8; movq %r8, 56(%rdx)\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  vmovdqu %ymm4, 0x156D0(%rdi)\n"
    "  jmp *dt_cap_sid4_rest_cont(%rip)\n"
    ".seh_endproc\n"

    // Staging HP2 replays the two stolen loads at the selected World offsets.
    ".macro emit_dt_cap_hp2 symbol, hold_end, hold_begin\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %edx, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %r12d\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq \\hold_end(%rax), %rcx\n"
    "  movq \\hold_begin(%rax), %rax\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27267753_asm, 0x111E0, 0x111D8\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27290801_asm, 0x11200, 0x111F8\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27314317_asm, 0x11220, 0x11218\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27366926_asm, 0x10BA0, 0x10B98\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27397682_asm, 0x10C60, 0x10C58\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27427751_asm, 0x10D80, 0x10D78\n"
    "emit_dt_cap_hp2 dt_cap_hp2_27489676_asm, 0x10DC0, 0x10DB8\n"

    // Build 27700264 HP2 (@ 0xEB5FDF): %rax = World*, %edi/%esi = (mach, part).
    ".globl dt_cap_hp2_27700264_asm\n"
    ".def dt_cap_hp2_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp2_27700264_asm\n"
    "dt_cap_hp2_27700264_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  movl 0x11B14(%rax), %eax\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %eax, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %edi\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  testl %eax, %eax\n"
    "  je 4f\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    "4:\n"
    "  jmp *dt_cap_hp2_zero_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 HP2 (@ 0xF5A93F): %rax = World*, %edi/%esi = (mach, part).
    ".globl dt_cap_hp2_27634278_asm\n"
    ".def dt_cap_hp2_27634278_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp2_27634278_asm\n"
    "dt_cap_hp2_27634278_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  movl 0x11B34(%rax), %eax\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %eax, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %edi\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  testl %eax, %eax\n"
    "  je 4f\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    "4:\n"
    "  jmp *dt_cap_hp2_zero_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27535554 HP2 (@ 0xFF87BE): %rdx = World*, %edi/%esi = (mach, part).
    // Loads local_slot into %eax, checks ext hold_pairs[0..7] skipping %eax; match -> 0xFF8830,
    // zero local_slot -> dt_cap_hp2_zero_exit (0xFF8B12), else -> dt_cap_hp2_cont (0xFF87CC).
    ".globl dt_cap_hp2_27535554_asm\n"
    ".def dt_cap_hp2_27535554_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp2_27535554_asm\n"
    "dt_cap_hp2_27535554_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  movl 0x15C14(%rdx), %eax\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %eax, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %edi\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  testl %eax, %eax\n"
    "  je 4f\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    "4:\n"
    "  jmp *dt_cap_hp2_zero_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 HP2 (@ 0xF7AE5E): %rdx = World*, %edi/%esi = (mach, part).
    // Loads local_slot into %eax, checks ext hold_pairs[0..7] skipping %eax; match -> 0xF7AED0,
    // zero local_slot -> dt_cap_hp2_zero_exit (0xF7B1B2), else -> dt_cap_hp2_cont (0xF7AE6C).
    ".globl dt_cap_hp2_27601761_asm\n"
    ".def dt_cap_hp2_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp2_27601761_asm\n"
    "dt_cap_hp2_27601761_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  .seh_endprologue\n"
    "  movl 0x13A74(%rdx), %eax\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r8\n"
    "  movl $8, %r9d\n"
    "1:\n"
    "  cmpl %eax, %r9d\n"
    "  je 2f\n"
    "  cmpl (%r8), %edi\n"
    "  jne 2f\n"
    "  cmpl 4(%r8), %esi\n"
    "  je 3f\n"
    "2:\n"
    "  addq $8, %r8\n"
    "  incl %r9d\n"
    "  cmpl $16, %r9d\n"
    "  jb 1b\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  testl %eax, %eax\n"
    "  je 4f\n"
    "  jmp *dt_cap_hp2_cont(%rip)\n"
    "3:\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  jmp *dt_cap_hp2_match(%rip)\n"
    "4:\n"
    "  jmp *dt_cap_hp2_zero_exit(%rip)\n"
    ".seh_endproc\n"

    // Staging HP3 reads the indexed hold pair into %r13.
    ".macro emit_dt_cap_hp3 symbol, hold_pairs\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rsi\n"
    "  jae 1f\n"
    "  movq \\hold_pairs(%rdi,%rsi,8), %r13\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r13\n"
    "  movq -64(%r13,%rsi,8), %r13\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27267753_asm, 0x11230\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27290801_asm, 0x11250\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27314317_asm, 0x11270\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27366926_asm, 0x10BF0\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27397682_asm, 0x10CB0\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27427751_asm, 0x10DD0\n"
    "emit_dt_cap_hp3 dt_cap_hp3_27489676_asm, 0x10E10\n"

    // Build 27700264 HP3 (@ 0xEBD190): %r15 = hold_pairs ptr, %rsi = slot, out %rdi.
    ".globl dt_cap_hp3_27700264_asm\n"
    ".def dt_cap_hp3_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp3_27700264_asm\n"
    "dt_cap_hp3_27700264_asm:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rsi\n"
    "  jae 1f\n"
    "  movq 0x58(%r15,%rsi,8), %rdi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %rdi\n"
    "  movq -64(%rdi,%rsi,8), %rdi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27700264 HP4 (@ 0xEBDBC8): %rbx pointer walk vs %rdi.
    ".globl dt_cap_hp4_27700264_asm\n"
    ".def dt_cap_hp4_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp4_27700264_asm\n"
    "dt_cap_hp4_27700264_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %rbx\n"
    "  cmpq %rbx, %rdi\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %rbx\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %rbx\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "2:\n"
    "  movq %rdi, %rbx\n"
    "  jmp *dt_cap_hp4_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27700264 HP5 (@ 0xF7A496): %r11 pointer walk vs %rdi.
    ".globl dt_cap_hp5_27700264_asm\n"
    ".def dt_cap_hp5_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp5_27700264_asm\n"
    "dt_cap_hp5_27700264_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r11\n"
    "  cmpq %rdi, %r11\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r11\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r11\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "2:\n"
    "  movq %rdi, %r11\n"
    "  jmp *dt_cap_hp5_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 HP3 (@ 0xF61D80): [rsp+0x78] = hold_pairs ptr, %rbx = slot, out %rsi.
    ".globl dt_cap_hp3_27634278_asm\n"
    ".def dt_cap_hp3_27634278_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp3_27634278_asm\n"
    "dt_cap_hp3_27634278_asm:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rbx\n"
    "  jae 1f\n"
    "  movq 0x78(%rsp), %rax\n"
    "  movq 0x58(%rax,%rbx,8), %rsi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %rsi\n"
    "  movq -64(%rsi,%rbx,8), %rsi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 HP4 (@ 0xF62808): %r9 pointer walk vs %r12.
    ".globl dt_cap_hp4_27634278_asm\n"
    ".def dt_cap_hp4_27634278_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp4_27634278_asm\n"
    "dt_cap_hp4_27634278_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r9\n"
    "  cmpq %r9, %r12\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r9\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r9\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "2:\n"
    "  movq %r12, %r9\n"
    "  jmp *dt_cap_hp4_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 HP5 (@ 0x1031376): %r10 pointer walk vs %rdi.
    ".globl dt_cap_hp5_27634278_asm\n"
    ".def dt_cap_hp5_27634278_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp5_27634278_asm\n"
    "dt_cap_hp5_27634278_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r10\n"
    "  cmpq %rdi, %r10\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r10\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r10\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "2:\n"
    "  movq %rdi, %r10\n"
    "  jmp *dt_cap_hp5_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27535554 HP3 (@ 0x1001890): %r12 = World*, %rsi = slot, out %rdi.
    ".globl dt_cap_hp3_27535554_asm\n"
    ".def dt_cap_hp3_27535554_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp3_27535554_asm\n"
    "dt_cap_hp3_27535554_asm:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rsi\n"
    "  jae 1f\n"
    "  movq 0x110D0(%r12,%rsi,8), %rdi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %rdi\n"
    "  movq -64(%rdi,%rsi,8), %rdi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 HP3 (@ 0xF843B0): %r12 = World*, %rsi = slot, out %rdi.
    ".globl dt_cap_hp3_27601761_asm\n"
    ".def dt_cap_hp3_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp3_27601761_asm\n"
    "dt_cap_hp3_27601761_asm:\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rsi\n"
    "  jae 1f\n"
    "  movq 0xF810(%r12,%rsi,8), %rdi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %rdi\n"
    "  movq -64(%rdi,%rsi,8), %rdi\n"
    "  jmp *dt_cap_hp3_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 HP4 (@ 0xF84E3D): %r9 pointer walk vs 0x30(%rsp).
    ".globl dt_cap_hp4_27601761_asm\n"
    ".def dt_cap_hp4_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp4_27601761_asm\n"
    "dt_cap_hp4_27601761_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r9\n"
    "  cmpq %r9, 0x30(%rsp)\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r9\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r9\n"
    "  jmp *dt_cap_hp4_cont(%rip)\n"
    "2:\n"
    "  movq 0x30(%rsp), %r9\n"
    "  jmp *dt_cap_hp4_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27535554 HP5 (@ 0x10A51B6): %r10 pointer walk vs %rbx.
    ".globl dt_cap_hp5_27535554_asm\n"
    ".def dt_cap_hp5_27535554_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp5_27535554_asm\n"
    "dt_cap_hp5_27535554_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r10\n"
    "  cmpq %rbx, %r10\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r10\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r10\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "2:\n"
    "  movq %rbx, %r10\n"
    "  jmp *dt_cap_hp5_exit(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 HP5 (@ 0x102BC36): %r10 pointer walk vs %r11.
    ".globl dt_cap_hp5_27601761_asm\n"
    ".def dt_cap_hp5_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_hp5_27601761_asm\n"
    "dt_cap_hp5_27601761_asm:\n"
    "  .seh_endprologue\n"
    "  addq $8, %r10\n"
    "  cmpq %r11, %r10\n"
    "  je 1f\n"
    "  cmpq dt_cap_ext_hold_pairs_end(%rip), %r10\n"
    "  je 2f\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_hold_pairs(%rip), %r10\n"
    "  jmp *dt_cap_hp5_loop(%rip)\n"
    "2:\n"
    "  movq %r11, %r10\n"
    "  jmp *dt_cap_hp5_exit(%rip)\n"
    ".seh_endproc\n"

    // HP6 prints the extra hold pairs before the trailing newline. The file and format slots move between builds.
    ".macro emit_dt_cap_hp6 symbol, dump_out, fmt_arg, out_arg\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movq \\dump_out(%rsp), %rcx\n"
    "  call dt_cap_dump_ext_hold_pairs\n"
    "  addq $0x20, %rsp\n"
    "  movq \\fmt_arg(%rsp), %rdx\n"
    "  movq \\out_arg(%rsp), %rcx\n"
    "  jmp *dt_cap_hp6_cont(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27267753_asm, 0x408, 0x150, 0x3e8\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27366926_asm, 0x408, 0x130, 0x3e8\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27397682_asm, 0x438, 0xe0, 0x418\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27489676_asm, 0x418, 0xe0, 0x3f8\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27535554_asm, 0x378, 0x100, 0x358\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27601761_asm, 0x398, 0xe0, 0x378\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27634278_asm, 0x388, 0x100, 0x368\n"
    "emit_dt_cap_hp6 dt_cap_hp6_27700264_asm, 0x3c8, 0x100, 0x3a8\n"

    // Build 27267753 SID1: ESC Pause Menu -> Players UI Ban button visibility (0x15EF0).
    ".macro emit_dt_cap_sid1_ban_ui symbol, steam_ids\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rax\n"
    "  jae 1f\n"
    "  cmpq $0, \\steam_ids(%rbx,%rax,8)\n"
    "  je 2f\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_cont(%rip)\n"
    "1:\n"
    "  cmpq $16, %rax\n"
    "  jae 2f\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %rcx\n"
    "  cmpq $0, -64(%rcx,%rax,8)\n"
    "  je 2f\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_cont(%rip)\n"
    "2:\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_skip(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27267753_asm, 0x15EF0\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27290801_asm, 0x15F10\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27314317_asm, 0x15F30\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27366926_asm, 0x158B0\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27397682_asm, 0x159F0\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27427751_asm, 0x15BB0\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27489676_asm, 0x15C50\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27535554_asm, 0x15F10\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27601761_asm, 0x13D70\n"
    "emit_dt_cap_sid1_ban_ui dt_cap_sid1_ban_ui_27634278_asm, 0x11E30\n"
    // Build 27700264 SID1 (@ 0x118C4B9): World* in %r15, slot in %rax.
    ".globl dt_cap_sid1_ban_ui_27700264_asm\n"
    ".def dt_cap_sid1_ban_ui_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid1_ban_ui_27700264_asm\n"
    "dt_cap_sid1_ban_ui_27700264_asm:\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  .seh_endprologue\n"
    "  cmpq $8, %rax\n"
    "  jae 1f\n"
    "  cmpq $0, 0x11E10(%r15,%rax,8)\n"
    "  je 2f\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_cont(%rip)\n"
    "1:\n"
    "  cmpq $16, %rax\n"
    "  jae 2f\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %rcx\n"
    "  cmpq $0, -64(%rcx,%rax,8)\n"
    "  je 2f\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_cont(%rip)\n"
    "2:\n"
    "  popq %rcx\n"
    "  jmp *dt_cap_sid1_skip(%rip)\n"
    ".seh_endproc\n"

    // Build 27267753 SID2: Host Ban backend lookup for slots 0..15 (0x15EF0).
    ".macro emit_dt_cap_sid2_ban_backend symbol, steam_ids\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  .seh_endprologue\n"
    "  cmpl $15, %r10d\n"
    "  ja 3f\n"
    "  testb %r9b, %r9b\n"
    "  je 4f\n"
    "  cmpl $8, %r10d\n"
    "  jae 1f\n"
    "  movq \\steam_ids(%r11,%rax,8), %r8\n"
    "  jmp *dt_cap_sid2_cont(%rip)\n"
    "1:\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %r8\n"
    "  movq -64(%r8,%rax,8), %r8\n"
    "  jmp *dt_cap_sid2_cont(%rip)\n"
    "3:\n"
    "  jmp *dt_cap_sid2_oob(%rip)\n"
    "4:\n"
    "  jmp *dt_cap_sid2_not_host(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27267753_asm, 0x15EF0\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27290801_asm, 0x15F10\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27314317_asm, 0x15F30\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27366926_asm, 0x158B0\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27397682_asm, 0x159F0\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27427751_asm, 0x15BB0\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27489676_asm, 0x15C50\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27535554_asm, 0x15F10\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27601761_asm, 0x13D70\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27634278_asm, 0x11E30\n"
    "emit_dt_cap_sid2_ban_backend dt_cap_sid2_ban_backend_27700264_asm, 0x11E10\n"

    // Build 27267753+ SID3: Net peer status SteamID lookup (World* in %r15 on <=27489676, %rsi on 27601761; %edx = slot, out %r9).
    ".macro emit_dt_cap_sid3_peer_status symbol, steam_ids, world_reg=%r15\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  .seh_endprologue\n"
    "  cmpl $8, %edx\n"
    "  jae 1f\n"
    "  movq \\steam_ids(\\world_reg,%rdx,8), %r9\n"
    "  jmp *dt_cap_sid3_cont(%rip)\n"
    "1:\n"
    "  cmpl $16, %edx\n"
    "  jae 2f\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %r9\n"
    "  movq -64(%r9,%rdx,8), %r9\n"
    "2:\n"
    "  jmp *dt_cap_sid3_cont(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27267753_asm, 0x15EF0\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27290801_asm, 0x15F10\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27314317_asm, 0x15F30\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27366926_asm, 0x158B0\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27397682_asm, 0x159F0\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27427751_asm, 0x15BB0\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27489676_asm, 0x15C50\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27535554_asm, 0x15F10, %rsi\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27601761_asm, 0x13D70, %rsi\n"
    "emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27634278_asm, 0x11E30, %rsi\n"
    // Build 27700264 SID3 (@ 0xB51038): World* in %r14, slot in %edx, out in %rsi.
    ".globl dt_cap_sid3_peer_status_27700264_asm\n"
    ".def dt_cap_sid3_peer_status_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_cap_sid3_peer_status_27700264_asm\n"
    "dt_cap_sid3_peer_status_27700264_asm:\n"
    "  .seh_endprologue\n"
    "  cmpl $8, %edx\n"
    "  jae 1f\n"
    "  movq 0x11E10(%r14,%rdx,8), %rsi\n"
    "  jmp *dt_cap_sid3_cont(%rip)\n"
    "1:\n"
    "  cmpl $16, %edx\n"
    "  jae 2f\n"
    "  leaq dt_cap_ext_steam_ids(%rip), %rsi\n"
    "  movq -64(%rsi,%rdx,8), %rsi\n"
    "2:\n"
    "  jmp *dt_cap_sid3_cont(%rip)\n"
    ".seh_endproc\n"
);

namespace {

void init_all_side_tables() {
    for (uint32_t i = 0; i < dt_mp_opt::kExtSlots; ++i) {
        dt_cap_ext_steam_ids[i] = 0u;
        dt_cap_reload_steam_ids[i] = 0u;
        dt_cap_ext_hold_pairs[i] = {-1, -1};
        dt_mp_opt::init_empty_rbtree(dt_cap_ext_roster[i]);
        for (uint32_t ch = 0; ch < dt_mp_opt::kReplayChannels; ++ch)
            dt_mp_opt::reset_replay_window(g_ext_replay[ch][i]);
    }
    for (size_t i = 0; i < dt_mp_opt::kMaxGrainBeds * dt_mp_opt::kExtSlots; ++i)
        dt_cap_ext_grain_mass[i] = 0.0f;
    dt_cap_ext_grain_any = 0u;
}

// Helper for build-specific extra hook_jump installations (sites absent on build 27140130).
uint32_t install_jump_27184849(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27267753(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27290801(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27314317(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27366926(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27397682(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27427751(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

uint32_t install_jump_27489676(
    const DtHostApi* host,
    uint32_t rva,
    const uint8_t* expected,
    size_t expected_len,
    void* target,
    void** cont_out
) {
    return host->hook_jump(rva, expected, expected_len, target, cont_out);
}

// HP1: fold ext hold_pairs[0..7] into the 64-bit FNV-1a world state hash before recording.
void DT_WIN_ABI hook_hold_pairs_hash_record(void* world, int64_t tag, uint64_t idx, uint64_t hash) {
    const uint64_t combined = dt_mp_opt::fold_hold_pairs_hash(
        hash, dt_cap_ext_hold_pairs, dt_mp_opt::kExtSlots
    );
    g_stock_hash_record(world, tag, idx, combined);
}

void clear_ext_roster_trees() {
    for (uint32_t i = 0; i < dt_mp_opt::kExtSlots; ++i) {
        if (dt_cap_ext_roster[i].parent != nullptr && g_destroy_rbtree != nullptr)
            g_destroy_rbtree(dt_cap_ext_roster[i].parent);
        dt_mp_opt::init_empty_rbtree(dt_cap_ext_roster[i]);
    }
}

void send_ext_p2p_mask_to_peer(uint8_t* peer, uint16_t mask16) {
    if (!peer)
        return;
    if (*reinterpret_cast<const int32_t*>(peer + 0x08u) < 0)
        return;
    void* conn = *reinterpret_cast<void**>(peer);
    if (!conn)
        return;
    auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
    if (!vtable)
        return;
    auto send_fn = reinterpret_cast<ConnSendFn>(vtable[0x10u / 8u]);
    if (!send_fn)
        return;
    const dt_mp_opt::ExtP2pMaskPacket pkt = dt_mp_opt::make_ext_p2p_mask_packet(mask16);
    send_fn(conn, 0u, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));
}

bool send_ext_p2p_mask_to_host(const uint8_t* net, uint8_t* target_peer, uint16_t mask16) {
    if (!net)
        return false;
    if (target_peer != nullptr) {
        const uint32_t slot = *reinterpret_cast<const uint32_t*>(target_peer + 0x08u);
        if (target_peer[0x0Cu] != 0u || slot == 0u) {
            send_ext_p2p_mask_to_peer(target_peer, mask16);
            dt_mp_opt::g_mp_state.last_sent_p2p_mask16 = mask16;
            return true;
        }
        return false;
    }

    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    auto* const* end = dt_mp_opt::peer_iter_end(net, no, dt_mp_opt::g_mp_ctx.vec_size_abi);
    bool sent = false;
    for (auto* const* it = beg; it != end; ++it) {
        uint8_t* peer = *it;
        if (!peer)
            continue;
        const int32_t slot_s = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (slot_s < 0)
            continue;
        if (peer[0x0Cu] != 0u || slot_s == 0) {
            send_ext_p2p_mask_to_peer(peer, mask16);
            sent = true;
        }
    }
    if (sent)
        dt_mp_opt::g_mp_state.last_sent_p2p_mask16 = mask16;
    return sent;
}

// Fix "avatar :".."avatar @" to "avatar 10".."avatar 16" in SSO buffer before SetMachineName.
void DT_WIN_ABI hook_set_avatar_name(void* dst_str, StdString* src_str) {
    if (src_str && src_str->data == src_str->sso_buf)
        dt_mp_opt::fix_avatar_name_sso(src_str->data, src_str->length);
    g_stock_set_machine_name(dst_str, src_str);
}

// Rebuild owned-machine roster RB-trees for slots 0..7 (stock) and 8..15 (dt_cap_ext_roster).
void rebuild_roster_trees_impl(RebuildRosterFn orig, uint8_t* world, const void* roster_vec_ptr) {
    if (orig) orig(world, roster_vec_ptr);
    clear_ext_roster_trees();

    if (!world || !roster_vec_ptr || !g_clone_rbtree)
        return;

    const auto* vec = static_cast<const uintptr_t*>(roster_vec_ptr);
    const uintptr_t beg = vec[0];
    constexpr size_t kEntryStride = 0x78u;
    const size_t entry_count = dt_mp_opt::vec_elem_count(roster_vec_ptr, kEntryStride, dt_mp_opt::g_mp_ctx.vec_size_abi);
    if (entry_count == 0u)
        return;
    const uintptr_t end = beg + entry_count * kEntryStride;

    const uint32_t local_slot = *reinterpret_cast<const uint32_t*>(world + g_off_world_local_slot);

    for (uintptr_t cur = beg; cur + kEntryStride <= end; cur += kEntryStride) {
        const auto* entry = reinterpret_cast<const uint8_t*>(cur);
        const uint32_t slot = *reinterpret_cast<const uint32_t*>(entry);
        if (slot == local_slot)
            continue;
        const dt_mp_opt::BankRoute r = dt_mp_opt::route_slot(slot);
        if (r.kind != dt_mp_opt::BankKind::Extended)
            continue;

        void* src_root = *reinterpret_cast<void* const*>(entry + 0x58u);
        if (!src_root)
            continue;

        dt_mp_opt::RbTreeHeader& dst = dt_cap_ext_roster[r.index];
        RecycleState recycle{nullptr, nullptr, &dst};
        void* new_root = g_clone_rbtree(src_root, &dst.color, &recycle);
        if (!new_root)
            continue;

        void* leftmost = new_root;
        while (*reinterpret_cast<void**>(static_cast<uint8_t*>(leftmost) + 0x10u) != nullptr)
            leftmost = *reinterpret_cast<void**>(static_cast<uint8_t*>(leftmost) + 0x10u);

        void* rightmost = new_root;
        while (*reinterpret_cast<void**>(static_cast<uint8_t*>(rightmost) + 0x18u) != nullptr)
            rightmost = *reinterpret_cast<void**>(static_cast<uint8_t*>(rightmost) + 0x18u);

        dst.parent = new_root;
        dst.left = leftmost;
        dst.right = rightmost;
        dst.node_count = *reinterpret_cast<const uint64_t*>(entry + 0x70u);
    }
}

template <size_t Site>
void DT_WIN_ABI hook_rebuild_roster_trees(uint8_t* world, const void* roster_vec_ptr) {
    rebuild_roster_trees_impl(g_stock_rebuild_roster[Site], world, roster_vec_ptr);
}

dt_mp_opt::JoinTrace g_join_trace{};

// Sample before stock dispatch, which can remove the sender or replace the peer vector.
void trace_join_slots(const uint8_t* net, const void* world) {
    if (!dt_mp_opt::g_mp_ctx.verbose || !net || g_join_trace.lines >= dt_mp_opt::JoinTrace::limit)
        return;
    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    const auto begin = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    const auto end = dt_mp_opt::peer_iter_end(net, no, dt_mp_opt::g_mp_ctx.vec_size_abi);
    const uint32_t local = world
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(world) + g_off_world_local_slot)
        : UINT32_MAX;
    g_join_trace.observe(dt_mp_opt::join_snapshot(net[no.is_host] != 0u, local, begin, end), dt_mp_opt::mp_log);
}

// Clear side tables & shared extension state alongside stock ClearPlayerHoldPairs(world, slot_or_neg1).
void clear_player_hold_pairs_impl(ClearHoldPairsFn orig, void* world, int32_t slot) {
    if (orig) orig(world, slot);
    dt_mp_opt::clear_shared_state_for_slot(dt_mp_opt::g_mp_state, slot);

    if (slot < 0) {
        for (uint32_t i = 0; i < dt_mp_opt::kExtSlots; ++i) {
            dt_cap_ext_steam_ids[i] = 0u;
            dt_cap_ext_hold_pairs[i] = {-1, -1};
            for (uint32_t ch = 0; ch < dt_mp_opt::kReplayChannels; ++ch)
                dt_mp_opt::reset_replay_window(g_ext_replay[ch][i]);
        }
        for (size_t i = 0; i < dt_mp_opt::kMaxGrainBeds * dt_mp_opt::kExtSlots; ++i)
            dt_cap_ext_grain_mass[i] = 0.0f;
        dt_cap_ext_grain_any = 0u;
        clear_ext_roster_trees();
        g_join_trace = {};
        dt_mp_opt::reset_mp_terrain_session_caches();
        dt_mp_opt::reset_mp_ghost_session_caches();
        dt_mp_opt::reset_mp_chain_net_session_caches();
        return;
    }

    const dt_mp_opt::BankRoute r = dt_mp_opt::route_slot(static_cast<uint32_t>(slot));
    if (r.kind == dt_mp_opt::BankKind::Extended) {
        dt_cap_ext_steam_ids[r.index] = 0u;
        dt_cap_ext_hold_pairs[r.index] = {-1, -1};
        if (dt_cap_ext_roster[r.index].parent != nullptr && g_destroy_rbtree != nullptr)
            g_destroy_rbtree(dt_cap_ext_roster[r.index].parent);
        dt_mp_opt::init_empty_rbtree(dt_cap_ext_roster[r.index]);
        for (uint32_t ch = 0; ch < dt_mp_opt::kReplayChannels; ++ch)
            dt_mp_opt::reset_replay_window(g_ext_replay[ch][r.index]);
        for (size_t b = 0; b < dt_mp_opt::kMaxGrainBeds; ++b)
            dt_cap_ext_grain_mass[b * dt_mp_opt::kExtSlots + r.index] = 0.0f;
    }
    // Invalidate Peer*-keyed whole-block queue bitsets so reconnecting peers at reused addresses cannot alias.
    dt_mp_opt::reset_mp_terrain_peer_dedup_cache();
}

template <size_t Site>
void DT_WIN_ABI hook_clear_player_hold_pairs(void* world, int32_t slot) {
    clear_player_hold_pairs_impl(g_stock_clear_hold[Site], world, slot);
}

// Add slots 8..15 remote bed grain mass onto stock SumBedGrainMass(world, bed_idx).
float DT_WIN_ABI hook_sum_bed_grain_mass(void* world, int32_t bed_idx) {
    float total = g_stock_sum_bed_grain(world, bed_idx);
    if (__builtin_expect(dt_cap_ext_grain_any == 0u, 1))
        return total;
    if (bed_idx >= 0 && static_cast<size_t>(bed_idx) < dt_mp_opt::kMaxGrainBeds) {
        const size_t base = static_cast<size_t>(bed_idx) * dt_mp_opt::kExtSlots;
        for (uint32_t i = 0; i < dt_mp_opt::kExtSlots; ++i)
            total += dt_cap_ext_grain_mass[base + i];
    }
    return total;
}

// Compute full 16-bit direct-P2P mask across slots 0..15, update g_mp_state directly,
// and emit 0xF1 whenever mask16 != last_sent_p2p_mask16 (fixing high-byte-only changes).
uint16_t compute_p2p_mask_16(const uint8_t* net, bool allow_tx) {
    if (!net)
        return 0u;
    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    auto* const* end = dt_mp_opt::peer_iter_end(net, no, dt_mp_opt::g_mp_ctx.vec_size_abi);
    uint16_t mask = 0u;
    uint32_t active = 0u;

    for (auto* const* it = beg; it != end; ++it) {
        const uint8_t* peer = *it;
        if (!peer)
            continue;
        const int32_t slot_s = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (slot_s >= 0)
            ++active;
        const uint32_t slot = static_cast<uint32_t>(slot_s);
        if (slot < dt_mp_opt::kMaxPlayers && dt_mp_opt::g_mp_state.peer_ext_p2p_capable[slot] == 0u) {
            // Preserve low-8-bit peer-reported P2P mask for non-extended peers.
            dt_mp_opt::g_mp_state.peer_p2p_mask16[slot] = static_cast<uint16_t>(peer[0x69u]);
        }
        if (peer[0x0Cu] != 0u || slot >= dt_mp_opt::kMaxPlayers)
            continue;
        if (*reinterpret_cast<const int32_t*>(peer + 0x90u) < 0)
            continue;
        if (peer[0x68u] == 0u)
            continue;
        void* conn = *reinterpret_cast<void* const*>(peer);
        if (!conn)
            continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        if (!vtable)
            continue;
        auto is_connected = reinterpret_cast<ConnIsConnectedFn>(vtable[0x30u / 8u]);
        if (is_connected && is_connected(conn) != 0u)
            mask = static_cast<uint16_t>(mask | (1u << slot));
    }

    dt_mp_opt::g_mp_state.active_peer_count = active;
    dt_mp_opt::g_mp_state.local_p2p_mask16 = mask;

    if (allow_tx && !g_in_send_status_pkt6 && net[no.is_host] == 0u &&
        dt_mp_opt::should_trigger_p2p_mask_sync(mask, dt_mp_opt::g_mp_state.last_sent_p2p_mask16)) {
        send_ext_p2p_mask_to_host(net, nullptr, mask);
    }
    return mask;
}

uint32_t DT_WIN_ABI hook_compute_p2p_mask(const uint8_t* net) {
    return static_cast<uint32_t>(compute_p2p_mask_16(net, true) & 0xFFu);
}

// Replaces ShouldAcceptP2P with full 16-bit direct-P2P receive deduplication.
uint8_t DT_WIN_ABI hook_should_accept_p2p(const uint64_t* ctx, uint32_t src_slot) {
    if (!ctx)
        return 0u;
    auto* peer = reinterpret_cast<uint8_t*>(ctx[0]);
    const auto* net = reinterpret_cast<const uint8_t*>(ctx[1]);
    const auto* pkt = reinterpret_cast<const uint8_t*>(ctx[2]);
    if (!peer || !net || !pkt)
        return 0u;

    const uint8_t is_host = net[dt_mp_opt::g_mp_ctx.net_off.is_host];
    const uint8_t pkt_type = pkt[0];
    const uint8_t shifted = static_cast<uint8_t>(pkt_type - 1u);
    const bool relayable = shifted < dt_mp_opt::g_mp_ctx.net_off.relay_table_size
        && g_p2p_relayable_table && g_p2p_relayable_table[shifted] == 1u;

    if (*reinterpret_cast<const uint32_t*>(peer + 0x08u) == src_slot) {
        if (is_host == 0u && peer[0x0Cu] == 0u) {
            if (relayable)
                peer[0x68u] = 1u;
            return 1u;
        }
        return is_host != 0u ? 1u : (peer[0x0Cu] != 0u ? 1u : 0u);
    }

    if (is_host != 0u)
        return 0u;

    if (peer[0x0Cu] != 0u && relayable) {
        // Compute live 16-bit mask without triggering re-entrant 0xF1 TX during receive dispatch.
        const uint16_t mask16 = compute_p2p_mask_16(net, false);
        return dt_mp_opt::client_should_accept_relayed_16(true, mask16, src_slot) ? 1u : 0u;
    }
    return 0u;
}

// Wraps SendStatusPkt6 to send 0xF1 alongside status sends to host (resync after reconnect).
void DT_WIN_ABI hook_send_status_pkt6(
    uint8_t* net,
    void* world,
    uint32_t tick,
    uint8_t* target_peer,
    uint8_t throttle_flag
) {
    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    trace_join_slots(net, world);
    const int32_t prev_sent_tick = net ? *reinterpret_cast<const int32_t*>(net + no.last_status_tick) : -1;
    g_in_send_status_pkt6 = true;
    if (dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27700264)
        dt_cap_send_status_pkt6_orig_27700264(net, world, tick, target_peer, throttle_flag);
    else
        dt_cap_send_status_pkt6_orig(net, world, tick, target_peer, throttle_flag);
    g_in_send_status_pkt6 = false;

    if (!net || net[no.is_host] != 0u)
        return;

    const uint16_t mask16 = compute_p2p_mask_16(net, false);
    const int32_t cur_sent_tick = *reinterpret_cast<const int32_t*>(net + no.last_status_tick);
    const bool did_send = (throttle_flag == 0u) || (target_peer != nullptr) || (cur_sent_tick != prev_sent_tick);
    if (did_send || dt_mp_opt::should_trigger_p2p_mask_sync(mask16, dt_mp_opt::g_mp_state.last_sent_p2p_mask16)) {
        send_ext_p2p_mask_to_host(net, target_peer, mask16);
    }
}

// Wraps NetRecvDispatch to intercept 0xF1, 0xF2, and mirror stock 0x06 P2P masks.
void DT_WIN_ABI hook_net_recv_dispatch(
    uint8_t* net,
    uint8_t* world,
    uint8_t* peer,
    const StdVecU8* pkt
) {
    trace_join_slots(net, world);
    const size_t len = dt_mp_opt::vec_byte_len(pkt, dt_mp_opt::g_mp_ctx.vec_size_abi);
    if (peer && pkt && pkt->begin && len > 0u) {
        const uint8_t* data = pkt->begin;
        const int32_t slot = *reinterpret_cast<const int32_t*>(peer + 0x08u);

        if (dt_mp_opt::apply_incoming_p2p_packet(dt_mp_opt::g_mp_state, slot, peer + 0x69u, data, len))
            return;

        const bool from_host = (net != nullptr && net[dt_mp_opt::g_mp_ctx.net_off.is_host] == 0u &&
            (peer[0x0Cu] != 0u || slot == 0));
        if (dt_mp_opt::decode_and_apply_ext_bed_seq_packet(dt_mp_opt::g_mp_state, data, len, from_host))
            return;
    }
    g_net_recv_dispatch_orig(net, world, peer, pkt);
}

} // namespace

namespace dt_mp_opt {

// Emit 0xF2 on channel 0 reliable ordered immediately before host pkt 0x08 broadcasts.
// Already-synced peers receive delta-only changed/reset beds (0 bytes when idle);
// newly joined peers receive one full non-zero snapshot and then switch to delta mode.
void emit_ext_bed_seq_f2(uint8_t* net, const uint8_t* exclude_peer) {
    const auto& no = g_mp_ctx.net_off;
    if (!net || net[no.is_host] == 0u || g_mp_state.ext_bed_count == 0u)
        return;

    const size_t delta_len = encode_ext_bed_seq_delta_packet(g_mp_state, g_ext_bed_seq_tx_buf, kExtBedSeqTxBufCap);
    size_t full_len = 0u;
    bool full_encoded = false;

    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    auto* const* end = peer_iter_end(net, no, g_mp_ctx.vec_size_abi);
    for (auto* const* it = beg; it != end; ++it) {
        uint8_t* peer = *it;
        if (!peer || peer == exclude_peer)
            continue;
        const int32_t slot_s = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (slot_s < 0 || static_cast<uint32_t>(slot_s) >= kMaxPlayers)
            continue;
        const uint32_t slot = static_cast<uint32_t>(slot_s);
        const bool needs_full = (g_mp_state.peer_f2_synced[slot] == 0u);
        if (!needs_full && delta_len == 0u)
            continue;

        void* conn = *reinterpret_cast<void**>(peer);
        if (!conn)
            continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        if (!vtable)
            continue;
        auto send_fn = reinterpret_cast<ConnSendFn>(vtable[0x10u / 8u]);
        if (!send_fn)
            continue;

        if (needs_full) {
            if (!full_encoded) {
                full_len = encode_ext_bed_seq_packet(g_mp_state, g_ext_bed_seq_full_tx_buf, kExtBedSeqTxBufCap);
                full_encoded = true;
            }
            if (full_len != 0u)
                send_fn(conn, 0u, g_ext_bed_seq_full_tx_buf, full_len);
            g_mp_state.peer_f2_synced[slot] = 1u;
        } else if (delta_len != 0u) {
            send_fn(conn, 0u, g_ext_bed_seq_tx_buf, delta_len);
        }
    }

    if (delta_len != 0u)
        consume_ext_bed_zero_dirty(g_mp_state, g_ext_bed_seq_tx_buf, delta_len);
}

#define DT_CAP_CHECK_OK(expr, label)                                                  \
    do {                                                                              \
        const uint32_t _rc = (expr);                                                  \
        if (_rc != DT_MOD_OK) {                                                       \
            if (api && api->log)                                                      \
                api->log(DT_LOG_ERROR, "mp-cap-16p", "Patch/hook failed: " label);    \
            return _rc;                                                               \
        }                                                                             \
    } while (0)

static uint32_t patch_v02_slot_bytes(
    const DtHostApi* host, uint32_t rva, const uint8_t* expected, const uint8_t* replacement, size_t len
) {
    return host->patch_bytes(rva, expected, replacement, len);
}

static uint32_t patch_27397682_slot_bytes(
    const DtHostApi* host, uint32_t rva, const uint8_t* expected, const uint8_t* replacement, size_t len
) {
    return host->patch_bytes(rva, expected, replacement, len);
}

static uint32_t patch_27427751_slot_bytes(
    const DtHostApi* host, uint32_t rva, const uint8_t* expected, const uint8_t* replacement, size_t len
) {
    return host->patch_bytes(rva, expected, replacement, len);
}

static uint32_t patch_27489676_slot_bytes(
    const DtHostApi* host, uint32_t rva, const uint8_t* expected, const uint8_t* replacement, size_t len
) {
    return host->patch_bytes(rva, expected, replacement, len);
}

static uint32_t install_v02_recipient_limits(const DtHostApi* api, const MpCapProfile& p) {
    // The host occupies slot 0. Clients accept 1..15, with the wire slot decremented before the comparison.
    constexpr uint8_t kExpV02WelcomeSlot[] = {0x41u, 0x8Du, 0x41u, 0xFFu, 0x83u, 0xF8u, 0x02u, 0x0Fu, 0x87u, 0x8Bu, 0x02u, 0x00u, 0x00u};
    constexpr uint8_t kNewV02WelcomeSlot[] = {0x41u, 0x8Du, 0x41u, 0xFFu, 0x83u, 0xF8u, 0x0Eu, 0x0Fu, 0x87u, 0x8Bu, 0x02u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.welcome_slot_guard, kExpV02WelcomeSlot, kNewV02WelcomeSlot,
                                             sizeof(kExpV02WelcomeSlot)), "welcome_slot");

    constexpr uint8_t kExpV02WelcomeLog[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewV02WelcomeLog[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.welcome_capacity_log, kExpV02WelcomeLog, kNewV02WelcomeLog,
                                             sizeof(kExpV02WelcomeLog)), "welcome_capacity_log");

    constexpr uint8_t kExpV02PeerIdentity[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewV02PeerIdentity[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.peer_identity_slot_guard, kExpV02PeerIdentity, kNewV02PeerIdentity,
                                             sizeof(kExpV02PeerIdentity)), "peer_identity_slot");

    constexpr uint8_t kExpV02Ownership[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewV02Ownership[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.player_ownership_slot_guard, kExpV02Ownership, kNewV02Ownership,
                                             sizeof(kExpV02Ownership)), "player_ownership_slot");

    constexpr uint8_t kExpV02RosterFirst[] = {0x83u, 0x7Du, 0x00u, 0x07u};
    constexpr uint8_t kNewV02RosterFirst[] = {0x83u, 0x7Du, 0x00u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[0], kExpV02RosterFirst, kNewV02RosterFirst,
                                             sizeof(kExpV02RosterFirst)), "roster_first");

    constexpr uint8_t kExpV02RosterSecond[] = {0x83u, 0x3Bu, 0x07u};
    constexpr uint8_t kNewV02RosterSecond[] = {0x83u, 0x3Bu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[1], kExpV02RosterSecond, kNewV02RosterSecond,
                                             sizeof(kExpV02RosterSecond)), "roster_second");

    constexpr uint8_t kExpV02RosterThird[] = {0x83u, 0x3Bu, 0x07u};
    constexpr uint8_t kNewV02RosterThird[] = {0x83u, 0x3Bu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[2], kExpV02RosterThird, kNewV02RosterThird,
                                             sizeof(kExpV02RosterThird)), "roster_third");

    constexpr uint8_t kExpV02RosterLoop1[] = {0x83u, 0x3Bu, 0x07u};
    constexpr uint8_t kNewV02RosterLoop1[] = {0x83u, 0x3Bu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[3], kExpV02RosterLoop1, kNewV02RosterLoop1,
                                             sizeof(kExpV02RosterLoop1)), "roster_loop1");

    constexpr uint8_t kExpV02RosterLoop2[] = {0x83u, 0x38u, 0x07u};
    constexpr uint8_t kNewV02RosterLoop2[] = {0x83u, 0x38u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[4], kExpV02RosterLoop2, kNewV02RosterLoop2,
                                             sizeof(kExpV02RosterLoop2)), "roster_loop2");

    constexpr uint8_t kExpV02RosterLoop3[] = {0x83u, 0x3Bu, 0x07u};
    constexpr uint8_t kNewV02RosterLoop3[] = {0x83u, 0x3Bu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[5], kExpV02RosterLoop3, kNewV02RosterLoop3,
                                             sizeof(kExpV02RosterLoop3)), "roster_loop3");

    constexpr uint8_t kExpV02RosterLoop4[] = {0x83u, 0xB8u, 0xF0u, 0x00u, 0x00u, 0x00u, 0x07u};
    constexpr uint8_t kNewV02RosterLoop4[] = {0x83u, 0xB8u, 0xF0u, 0x00u, 0x00u, 0x00u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[6], kExpV02RosterLoop4, kNewV02RosterLoop4,
                                             sizeof(kExpV02RosterLoop4)), "roster_loop4");

    constexpr uint8_t kExpV02RosterCompact[] = {0x83u, 0x3Eu, 0x07u};
    constexpr uint8_t kNewV02RosterCompact[] = {0x83u, 0x3Eu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_slot_filters[7], kExpV02RosterCompact, kNewV02RosterCompact,
                                             sizeof(kExpV02RosterCompact)), "roster_compact");

    constexpr uint8_t kExpV02RosterWarning[] = {0x41u, 0x83u, 0xFCu, 0x03u, 0x76u, 0x15u, 0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewV02RosterWarning[] = {0x41u, 0x83u, 0xFCu, 0x0Fu, 0x76u, 0x15u, 0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.roster_capacity_warning, kExpV02RosterWarning, kNewV02RosterWarning,
                                             sizeof(kExpV02RosterWarning)), "roster_capacity_warning");

    // Route empty packets through channel 0 bank selection before indexing a replay window.
    DT_CAP_CHECK_OK(patch_v02_slot_bytes(api, p.replay_ch0_empty_guard, p.exp_empty_replay,
                                         p.new_empty_replay, sizeof(p.exp_empty_replay)), "replay_ch0_empty");
    return DT_MOD_OK;
}

static uint32_t install_machine_request_limits(const DtHostApi* api) {
    // Staging 3 stores these requests in a vector. Leave machine IDs and request validation intact.
    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_27397682_slot_bytes(api, 0xC31B27u, kExpRequestOwner, kNewRequestOwner,
                                             sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_27397682_slot_bytes(api, 0xC3408Bu, kExpRequestSender, kNewRequestSender,
                                             sizeof(kExpRequestSender)), "machine_request_sender");

    return DT_MOD_OK;
}

static uint32_t install_machine_request_limits_27427751(const DtHostApi* api) {
    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_27427751_slot_bytes(api, 0xC41327u, kExpRequestOwner, kNewRequestOwner,
                                             sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_27427751_slot_bytes(api, 0xC439F9u, kExpRequestSender, kNewRequestSender,
                                             sizeof(kExpRequestSender)), "machine_request_sender");

    return DT_MOD_OK;
}

static uint32_t install_machine_request_limits_27489676(const DtHostApi* api) {
    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(patch_27489676_slot_bytes(api, 0xC4B9E7u, kExpRequestOwner, kNewRequestOwner,
                                             sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(patch_27489676_slot_bytes(api, 0xC4E0B9u, kExpRequestSender, kNewRequestSender,
                                             sizeof(kExpRequestSender)), "machine_request_sender");

    return DT_MOD_OK;
}

static uint32_t patch_staging_slot_bytes(
    const DtHostApi* host, uint32_t rva, const uint8_t* expected, const uint8_t* replacement, size_t len
) {
    return host->patch_bytes(rva, expected, replacement, len);
}

static uint32_t install_staging_recipient_limits(const DtHostApi* api, const MpCapProfile& p) {
    static_assert(kMaxPlayers == 16u);
    // The welcome compares slot - 1. The other ingress guards compare the wire slot itself.
    constexpr uint8_t kExpWelcomeSlot[] = {0x8Du, 0x46u, 0xFFu, 0x83u, 0xF8u, 0x02u, 0x0Fu, 0x87u, 0x81u, 0x03u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeSlot[] = {0x8Du, 0x46u, 0xFFu, 0x83u, 0xF8u, 0x0Eu, 0x0Fu, 0x87u, 0x81u, 0x03u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.welcome_slot_guard, kExpWelcomeSlot, kNewWelcomeSlot,
                                             sizeof(kExpWelcomeSlot)), "welcome_slot");

    constexpr uint8_t kExpWelcomeLog[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeLog[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.welcome_capacity_log, kExpWelcomeLog, kNewWelcomeLog,
                                             sizeof(kExpWelcomeLog)), "welcome_capacity_log");

    constexpr uint8_t kExpPeerIdentity[] = {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0x9Du, 0x29u, 0x00u, 0x00u};
    constexpr uint8_t kNewPeerIdentity[] = {0x83u, 0xFAu, 0x0Fu, 0x0Fu, 0x87u, 0x9Du, 0x29u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.peer_identity_slot_guard, kExpPeerIdentity, kNewPeerIdentity,
                                             sizeof(kExpPeerIdentity)), "peer_identity_slot");

    constexpr uint8_t kExpOwnership[] = {0x41u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x67u, 0xF4u, 0xFFu, 0xFFu};
    constexpr uint8_t kNewOwnership[] = {0x41u, 0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x87u, 0x67u, 0xF4u, 0xFFu, 0xFFu};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.player_ownership_slot_guard, kExpOwnership, kNewOwnership,
                                             sizeof(kExpOwnership)), "player_ownership_slot");

    constexpr uint8_t kExpRosterFirst[] = {0x83u, 0x7Du, 0x00u, 0x07u, 0x0Fu, 0x87u, 0xCFu, 0x0Du, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterFirst[] = {0x83u, 0x7Du, 0x00u, 0x0Fu, 0x0Fu, 0x87u, 0xCFu, 0x0Du, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[0], kExpRosterFirst, kNewRosterFirst,
                                             sizeof(kExpRosterFirst)), "roster_first_slot");

    constexpr uint8_t kExpRosterSecond[] = {0x83u, 0x3Bu, 0x07u, 0x0Fu, 0x87u, 0xC2u, 0x0Du, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterSecond[] = {0x83u, 0x3Bu, 0x0Fu, 0x0Fu, 0x87u, 0xC2u, 0x0Du, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[1], kExpRosterSecond, kNewRosterSecond,
                                             sizeof(kExpRosterSecond)), "roster_second_slot");

    constexpr uint8_t kExpRosterThird[] = {0x83u, 0x3Bu, 0x07u, 0x0Fu, 0x87u, 0xB5u, 0x0Du, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterThird[] = {0x83u, 0x3Bu, 0x0Fu, 0x0Fu, 0x87u, 0xB5u, 0x0Du, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[2], kExpRosterThird, kNewRosterThird,
                                             sizeof(kExpRosterThird)), "roster_third_slot");

    constexpr uint8_t kExpRosterLoop1[] = {0x83u, 0x3Bu, 0x07u, 0x0Fu, 0x87u, 0x43u, 0x0Au, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterLoop1[] = {0x83u, 0x3Bu, 0x0Fu, 0x0Fu, 0x87u, 0x43u, 0x0Au, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[3], kExpRosterLoop1, kNewRosterLoop1,
                                             sizeof(kExpRosterLoop1)), "roster_loop_slot_1");

    constexpr uint8_t kExpRosterLoop2[] = {0x83u, 0x38u, 0x07u, 0x0Fu, 0x87u, 0x33u, 0x0Au, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterLoop2[] = {0x83u, 0x38u, 0x0Fu, 0x0Fu, 0x87u, 0x33u, 0x0Au, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[4], kExpRosterLoop2, kNewRosterLoop2,
                                             sizeof(kExpRosterLoop2)), "roster_loop_slot_2");

    constexpr uint8_t kExpRosterLoop3[] = {0x83u, 0x3Bu, 0x07u, 0x0Fu, 0x87u, 0x26u, 0x0Au, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterLoop3[] = {0x83u, 0x3Bu, 0x0Fu, 0x0Fu, 0x87u, 0x26u, 0x0Au, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[5], kExpRosterLoop3, kNewRosterLoop3,
                                             sizeof(kExpRosterLoop3)), "roster_loop_slot_3");

    constexpr uint8_t kExpRosterLoop4[] = {0x83u, 0xB8u, 0xF0u, 0x00u, 0x00u, 0x00u, 0x07u, 0x0Fu, 0x87u, 0x12u, 0x0Au, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterLoop4[] = {0x83u, 0xB8u, 0xF0u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x0Fu, 0x87u, 0x12u, 0x0Au, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[6], kExpRosterLoop4, kNewRosterLoop4,
                                             sizeof(kExpRosterLoop4)), "roster_loop_slot_4");

    constexpr uint8_t kExpRosterCompact[] = {0x83u, 0x3Eu, 0x07u, 0x77u, 0xEEu};
    constexpr uint8_t kNewRosterCompact[] = {0x83u, 0x3Eu, 0x0Fu, 0x77u, 0xEEu};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_slot_filters[7], kExpRosterCompact, kNewRosterCompact,
                                             sizeof(kExpRosterCompact)), "roster_compaction_slot");

    constexpr uint8_t kExpRosterWarning[] = {0x41u, 0x83u, 0xFCu, 0x03u, 0x76u, 0x15u, 0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterWarning[] = {0x41u, 0x83u, 0xFCu, 0x0Fu, 0x76u, 0x15u, 0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.roster_capacity_warning, kExpRosterWarning, kNewRosterWarning,
                                             sizeof(kExpRosterWarning)), "roster_capacity_warning");

    // Empty channel-0 packets enter just after the bank-selection hook in stock.
    // Route valid slots back through that hook before either replay bank is addressed.
    constexpr uint8_t kExpEmptyReplay[] = {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0xB5u, 0xFEu, 0xFFu, 0xFFu};
    constexpr uint8_t kNewEmptyReplay[] = {0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x86u, 0xACu, 0xFEu, 0xFFu, 0xFFu};
    DT_CAP_CHECK_OK(patch_staging_slot_bytes(api, p.replay_ch0_empty_guard, kExpEmptyReplay, kNewEmptyReplay,
                                             sizeof(kExpEmptyReplay)), "replay_ch0_empty");
    return DT_MOD_OK;
}


static uint32_t install_27700264_recipient_limits(const DtHostApi* api, const MpCapProfile& p) {
    constexpr uint8_t kExpWelcomeSlot[] = {
        0x8Du, 0x45u, 0xFFu, 0x83u, 0xF8u, 0x02u,
        0x0Fu, 0x87u, 0xB7u, 0x06u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewWelcomeSlot[] = {
        0x8Du, 0x45u, 0xFFu, 0x83u, 0xF8u, 0x0Eu,
        0x0Fu, 0x87u, 0xB7u, 0x06u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_slot_guard, kExpWelcomeSlot, kNewWelcomeSlot,
                                     sizeof(kExpWelcomeSlot)), "welcome_slot");

    constexpr uint8_t kExpWelcomeLog[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeLog[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_capacity_log, kExpWelcomeLog, kNewWelcomeLog,
                                     sizeof(kExpWelcomeLog)), "welcome_capacity_log");

    constexpr uint8_t kExpPeerIdentity[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewPeerIdentity[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.peer_identity_slot_guard, kExpPeerIdentity, kNewPeerIdentity,
                                     sizeof(kExpPeerIdentity)), "peer_identity_slot");

    constexpr uint8_t kExpOwnership[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewOwnership[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.player_ownership_slot_guard, kExpOwnership, kNewOwnership,
                                     sizeof(kExpOwnership)), "player_ownership_slot");

    constexpr uint8_t kExpRosterFilter[] = {
        0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xE5u, 0x00u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewRosterFilter[] = {
        0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x87u, 0xE5u, 0x00u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_filters[0], kExpRosterFilter,
                                     kNewRosterFilter, sizeof(kExpRosterFilter)),
                    "roster_filter_27700264");

    constexpr uint8_t kExpRosterWarnCmp[] = {0x83u, 0xFBu, 0x03u};
    constexpr uint8_t kNewRosterWarnCmp[] = {0x83u, 0xFBu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_capacity_warning, kExpRosterWarnCmp, kNewRosterWarnCmp,
                                     sizeof(kExpRosterWarnCmp)), "roster_capacity_warning_cmp");
    constexpr uint8_t kExpRosterWarnArg[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterWarnArg[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(0xB67AC8u, kExpRosterWarnArg, kNewRosterWarnArg,
                                     sizeof(kExpRosterWarnArg)), "roster_capacity_warning_arg");

    constexpr uint8_t kExpEmptyReplay[10] = {
        0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0x7Au, 0x1Au, 0x00u, 0x00u,
    };
    dt_cap_empty_replay_stock = api->resolve_rva(0xB69689u);
    dt_cap_empty_replay_cont = api->resolve_rva(0xB67C0Fu);
    void* unused_cont = nullptr;
    DT_CAP_CHECK_OK(api->hook_jump(p.replay_ch0_empty_guard, kExpEmptyReplay,
                                   sizeof(kExpEmptyReplay),
                                   reinterpret_cast<void*>(&dt_cap_empty_replay_27601761_asm), &unused_cont),
                    "replay_ch0_empty");

    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xB6EE23u, kExpRequestOwner, kNewRequestOwner,
                                     sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xB7086Cu, kExpRequestSender, kNewRequestSender,
                                     sizeof(kExpRequestSender)), "machine_request_sender");
    return DT_MOD_OK;
}

static uint32_t install_27634278_recipient_limits(const DtHostApi* api, const MpCapProfile& p) {
    constexpr uint8_t kExpWelcomeSlot[] = {
        0x41u, 0x8Du, 0x44u, 0x24u, 0xFFu, 0x83u, 0xF8u, 0x02u,
        0x0Fu, 0x87u, 0x0Bu, 0x03u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewWelcomeSlot[] = {
        0x41u, 0x8Du, 0x44u, 0x24u, 0xFFu, 0x83u, 0xF8u, 0x0Eu,
        0x0Fu, 0x87u, 0x0Bu, 0x03u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_slot_guard, kExpWelcomeSlot, kNewWelcomeSlot,
                                     sizeof(kExpWelcomeSlot)), "welcome_slot");

    constexpr uint8_t kExpWelcomeLog[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeLog[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_capacity_log, kExpWelcomeLog, kNewWelcomeLog,
                                     sizeof(kExpWelcomeLog)), "welcome_capacity_log");

    constexpr uint8_t kExpPeerIdentity[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewPeerIdentity[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.peer_identity_slot_guard, kExpPeerIdentity, kNewPeerIdentity,
                                     sizeof(kExpPeerIdentity)), "peer_identity_slot");

    constexpr uint8_t kExpOwnership[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewOwnership[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.player_ownership_slot_guard, kExpOwnership, kNewOwnership,
                                     sizeof(kExpOwnership)), "player_ownership_slot");

    constexpr uint8_t kExpRosterFilter[] = {
        0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xA4u, 0x00u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewRosterFilter[] = {
        0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x87u, 0xA4u, 0x00u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_filters[0], kExpRosterFilter,
                                     kNewRosterFilter, sizeof(kExpRosterFilter)),
                    "roster_filter_27634278");

    constexpr uint8_t kExpRosterWarnCmp[] = {0x83u, 0xFEu, 0x03u};
    constexpr uint8_t kNewRosterWarnCmp[] = {0x83u, 0xFEu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_capacity_warning, kExpRosterWarnCmp, kNewRosterWarnCmp,
                                     sizeof(kExpRosterWarnCmp)), "roster_capacity_warning_cmp");
    constexpr uint8_t kExpRosterWarnArg[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterWarnArg[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(0xBCCD53u, kExpRosterWarnArg, kNewRosterWarnArg,
                                     sizeof(kExpRosterWarnArg)), "roster_capacity_warning_arg");

    constexpr uint8_t kExpEmptyReplay[10] = {
        0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0x59u, 0x1Au, 0x00u, 0x00u,
    };
    dt_cap_empty_replay_stock = api->resolve_rva(0xBCC899u);
    dt_cap_empty_replay_cont = api->resolve_rva(0xBCAE40u);
    void* unused_cont = nullptr;
    DT_CAP_CHECK_OK(api->hook_jump(p.replay_ch0_empty_guard, kExpEmptyReplay,
                                   sizeof(kExpEmptyReplay),
                                   reinterpret_cast<void*>(&dt_cap_empty_replay_27601761_asm), &unused_cont),
                    "replay_ch0_empty");

    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xBD0E7Eu, kExpRequestOwner, kNewRequestOwner,
                                     sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xBD3D52u, kExpRequestSender, kNewRequestSender,
                                     sizeof(kExpRequestSender)), "machine_request_sender");
    return DT_MOD_OK;
}

static uint32_t install_27535554_recipient_limits(const DtHostApi* api, const MpCapProfile& p) {
    // Host occupies slot 0; clients accept 1..15 (wire slot - 1 compared unsigned against 14).
    constexpr uint8_t kExpWelcomeSlot[] = {0x41u, 0x8Du, 0x41u, 0xFFu, 0x83u, 0xF8u, 0x02u, 0x0Fu, 0x87u, 0x3Cu, 0x03u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeSlot[] = {0x41u, 0x8Du, 0x41u, 0xFFu, 0x83u, 0xF8u, 0x0Eu, 0x0Fu, 0x87u, 0x3Cu, 0x03u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_slot_guard, kExpWelcomeSlot, kNewWelcomeSlot,
                                     sizeof(kExpWelcomeSlot)), "welcome_slot");

    constexpr uint8_t kExpWelcomeLog[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeLog[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_capacity_log, kExpWelcomeLog, kNewWelcomeLog,
                                     sizeof(kExpWelcomeLog)), "welcome_capacity_log");

    constexpr uint8_t kExpPeerIdentity[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewPeerIdentity[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.peer_identity_slot_guard, kExpPeerIdentity, kNewPeerIdentity,
                                     sizeof(kExpPeerIdentity)), "peer_identity_slot");

    constexpr uint8_t kExpOwnership[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewOwnership[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.player_ownership_slot_guard, kExpOwnership, kNewOwnership,
                                     sizeof(kExpOwnership)), "player_ownership_slot");

    // Outlined roster slot filter (0xBE3F63): stock drops all roster entries with slot > 7.
    constexpr uint8_t kExpRosterFilter27535554[] = {
        0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xA4u, 0x00u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewRosterFilter27535554[] = {
        0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x87u, 0xA4u, 0x00u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_filters[0], kExpRosterFilter27535554,
                                     kNewRosterFilter27535554, sizeof(kExpRosterFilter27535554)),
                    "roster_filter_27535554");

    // Roster warning comparison (0xC1D230) and printed capacity argument (0xC1F293) are split on 27535554.
    constexpr uint8_t kExpRosterWarnCmp[] = {0x83u, 0xFEu, 0x03u};
    constexpr uint8_t kNewRosterWarnCmp[] = {0x83u, 0xFEu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_capacity_warning, kExpRosterWarnCmp, kNewRosterWarnCmp,
                                     sizeof(kExpRosterWarnCmp)), "roster_capacity_warning_cmp");
    constexpr uint8_t kExpRosterWarnArg[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterWarnArg[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(0xC1F293u, kExpRosterWarnArg, kNewRosterWarnArg,
                                     sizeof(kExpRosterWarnArg)), "roster_capacity_warning_arg");

    // Route empty channel-0 replay reset for slots 8..15 to g_ext_replay without overflowing stock banks.
    constexpr uint8_t kExpEmptyReplay27535554[10] = {
        0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0x69u, 0x1Au, 0x00u, 0x00u,
    };
    dt_cap_empty_replay_stock = api->resolve_rva(0xC1EDD9u);
    dt_cap_empty_replay_cont = api->resolve_rva(0xC1D370u);
    void* unused_cont = nullptr;
    DT_CAP_CHECK_OK(api->hook_jump(p.replay_ch0_empty_guard, kExpEmptyReplay27535554,
                                   sizeof(kExpEmptyReplay27535554),
                                   reinterpret_cast<void*>(&dt_cap_empty_replay_27601761_asm), &unused_cont),
                    "replay_ch0_empty");

    // Dynamic machine-ownership request queue limits (same as Staging 3).
    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xC232C8u, kExpRequestOwner, kNewRequestOwner,
                                     sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xC24DCCu, kExpRequestSender, kNewRequestSender,
                                     sizeof(kExpRequestSender)), "machine_request_sender");
    return DT_MOD_OK;
}

static uint32_t install_27601761_recipient_limits(const DtHostApi* api, const MpCapProfile& p) {
    // Host occupies slot 0; clients accept 1..15 (wire slot - 1 compared unsigned against 14).
    constexpr uint8_t kExpWelcomeSlot[] = {
        0x41u, 0x8Du, 0x44u, 0x24u, 0xFFu, 0x83u, 0xF8u, 0x02u,
        0x0Fu, 0x87u, 0x0Bu, 0x03u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewWelcomeSlot[] = {
        0x41u, 0x8Du, 0x44u, 0x24u, 0xFFu, 0x83u, 0xF8u, 0x0Eu,
        0x0Fu, 0x87u, 0x0Bu, 0x03u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_slot_guard, kExpWelcomeSlot, kNewWelcomeSlot,
                                     sizeof(kExpWelcomeSlot)), "welcome_slot");

    constexpr uint8_t kExpWelcomeLog[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewWelcomeLog[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(p.welcome_capacity_log, kExpWelcomeLog, kNewWelcomeLog,
                                     sizeof(kExpWelcomeLog)), "welcome_capacity_log");

    constexpr uint8_t kExpPeerIdentity[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewPeerIdentity[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.peer_identity_slot_guard, kExpPeerIdentity, kNewPeerIdentity,
                                     sizeof(kExpPeerIdentity)), "peer_identity_slot");

    constexpr uint8_t kExpOwnership[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewOwnership[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.player_ownership_slot_guard, kExpOwnership, kNewOwnership,
                                     sizeof(kExpOwnership)), "player_ownership_slot");

    // Outlined roster slot filter (0xB89F23): stock drops all roster entries with slot > 7.
    constexpr uint8_t kExpRosterFilter27601761[] = {
        0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xA4u, 0x00u, 0x00u, 0x00u,
    };
    constexpr uint8_t kNewRosterFilter27601761[] = {
        0x83u, 0xF8u, 0x0Fu, 0x0Fu, 0x87u, 0xA4u, 0x00u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_filters[0], kExpRosterFilter27601761,
                                     kNewRosterFilter27601761, sizeof(kExpRosterFilter27601761)),
                    "roster_filter_27601761");

    // Roster warning comparison (0xBC46C0) and printed capacity argument (0xBC6713) are split on 27601761.
    constexpr uint8_t kExpRosterWarnCmp[] = {0x83u, 0xFEu, 0x03u};
    constexpr uint8_t kNewRosterWarnCmp[] = {0x83u, 0xFEu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.roster_capacity_warning, kExpRosterWarnCmp, kNewRosterWarnCmp,
                                     sizeof(kExpRosterWarnCmp)), "roster_capacity_warning_cmp");
    constexpr uint8_t kExpRosterWarnArg[] = {0x41u, 0xB8u, 0x04u, 0x00u, 0x00u, 0x00u};
    constexpr uint8_t kNewRosterWarnArg[] = {0x41u, 0xB8u, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(0xBC6713u, kExpRosterWarnArg, kNewRosterWarnArg,
                                     sizeof(kExpRosterWarnArg)), "roster_capacity_warning_arg");

    // Route empty channel-0 replay reset for slots 8..15 to g_ext_replay without overflowing stock banks.
    constexpr uint8_t kExpEmptyReplay27601761[10] = {
        0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x86u, 0x59u, 0x1Au, 0x00u, 0x00u,
    };
    dt_cap_empty_replay_stock = api->resolve_rva(0xBC6259u);
    dt_cap_empty_replay_cont = api->resolve_rva(0xBC4800u);
    void* unused_cont = nullptr;
    DT_CAP_CHECK_OK(api->hook_jump(p.replay_ch0_empty_guard, kExpEmptyReplay27601761,
                                   sizeof(kExpEmptyReplay27601761),
                                   reinterpret_cast<void*>(&dt_cap_empty_replay_27601761_asm), &unused_cont),
                    "replay_ch0_empty");

    // Dynamic machine-ownership request queue limits (same as Staging 3).
    constexpr uint8_t kExpRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x07u};
    constexpr uint8_t kNewRequestOwner[] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xBCA746u, kExpRequestOwner, kNewRequestOwner,
                                     sizeof(kExpRequestOwner)), "machine_request_owner");

    constexpr uint8_t kExpRequestSender[] = {0x83u, 0xFAu, 0x07u};
    constexpr uint8_t kNewRequestSender[] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(0xBCC24Au, kExpRequestSender, kNewRequestSender,
                                     sizeof(kExpRequestSender)), "machine_request_sender");
    return DT_MOD_OK;
}

uint32_t init_mp_cap_16p(const DtHostApi* api) {
    if (!api)
        return DT_MOD_ERR_INVALID_ARG;

    const MpGameBuild bld = g_mp_ctx.build;
    const bool is_27700264 = (bld == MpGameBuild::Build27700264);
    const bool is_27634278 = (bld == MpGameBuild::Build27634278);
    const bool is_27535554 = (bld == MpGameBuild::Build27535554);
    const bool is_27601761 = (bld == MpGameBuild::Build27601761);
    const bool is_27489676 = (bld == MpGameBuild::Build27489676);
    const bool is_27427751 = (bld == MpGameBuild::Build27427751);
    const bool is_27397682 = (bld == MpGameBuild::Build27397682);
    const bool is_staging3 = is_27489676 || is_27427751 || is_27397682;
    const bool is_27366926 = (bld == MpGameBuild::Build27366926);
    const bool is_v02 = is_staging3 || is_27366926;
    const bool is_27314317 = (bld == MpGameBuild::Build27314317);
    const bool is_27290801 = (bld == MpGameBuild::Build27290801);
    const bool uses_expanded_slots = is_27700264 || is_27634278 || is_27601761 || is_27535554 || is_v02 || is_27314317 || is_27290801 || bld == MpGameBuild::Build27267753;
    const bool is_27184849 = (bld == MpGameBuild::Build27184849);
    const MpCapProfile& p = is_27700264 ? kMpCap27700264
                          : is_27634278 ? kMpCap27634278
                          : is_27535554 ? kMpCap27535554
                          : is_27601761 ? kMpCap27601761
                          : is_27489676 ? kMpCap27489676
                          : is_27427751 ? kMpCap27427751
                          : is_27397682 ? kMpCap27397682
                          : is_27366926 ? kMpCap27366926
                          : is_27314317 ? kMpCap27314317
                          : is_27290801 ? kMpCap27290801
                          : uses_expanded_slots ? kMpCap27267753
                          : is_27184849 ? kMpCap27184849
                                        : kMpCap27140130;
    g_off_world_local_slot = p.off_world_local_slot;
    dt_cap_avatar_reset_off = static_cast<uint64_t>(p.avatar_reset_off);
    dt_cap_chkstk_27700264 = is_27700264 ? api->resolve_rva(0x1894A10u) : nullptr;
    g_net_recv_dispatch_orig = is_27700264 ? &dt_cap_net_recv_dispatch_orig_27700264
        : (is_27634278 || is_27601761 || is_27535554) ? &dt_cap_net_recv_dispatch_orig_27601761
        : is_staging3 ? &dt_cap_net_recv_dispatch_orig_27397682
        : uses_expanded_slots
        ? &dt_cap_net_recv_dispatch_orig_27267753
        : (is_27184849 ? &dt_cap_net_recv_dispatch_orig_27184849
                       : &dt_cap_net_recv_dispatch_orig_27140130);

    init_all_side_tables();
    clear_shared_state_for_slot(g_mp_state, -1);
    dt_cap_ext_bed_seq_ptr = &g_mp_state.ext_bed_seq[0][0];

    g_destroy_rbtree = reinterpret_cast<DestroyRbTreeFn>(api->resolve_rva(p.destroy_rbtree_nodes));
    g_clone_rbtree = reinterpret_cast<CloneRbTreeFn>(api->resolve_rva(p.clone_rbtree));
    g_stock_replay_accept = reinterpret_cast<ReplayAcceptFn>(api->resolve_rva(p.replay_window_accept));
    g_stock_fprintf = reinterpret_cast<StockFprintfFn>(api->resolve_rva(p.fprintf_fn));
    g_p2p_relayable_table = static_cast<const uint8_t*>(api->resolve_rva(p.p2p_relayable_table));

    dt_cap_avatar_loop_exit = api->resolve_rva(p.avatar_loop_exit);
    dt_cap_steamid_lookup_cont = p.steam_id_lookup_cont ? api->resolve_rva(p.steam_id_lookup_cont) : nullptr;
    dt_cap_hp2_match = api->resolve_rva(p.hold_hp2_match);
    dt_cap_hp2_zero_exit = is_27700264 ? api->resolve_rva(0xEB6333u)
                         : is_27634278 ? api->resolve_rva(0xF5AC93u)
                         : is_27535554 ? api->resolve_rva(0xFF8B12u)
                         : is_27601761 ? api->resolve_rva(0xF7B1B2u)
                                       : nullptr;
    dt_cap_hp4_exit = api->resolve_rva(p.hold_hp4_exit);
    dt_cap_hp5_loop = api->resolve_rva(p.hold_hp5_loop);
    dt_cap_replay_ch0_accept = api->resolve_rva(p.replay_ch0_accept);
    dt_cap_replay_ch0_reject = api->resolve_rva(p.replay_ch0_reject);
    dt_cap_replay_ch0_dup = api->resolve_rva(p.replay_ch0_dup);
    dt_cap_replay_ch1_accept = api->resolve_rva(p.replay_ch1_accept);
    dt_cap_replay_ch1_reject = api->resolve_rva(p.replay_ch1_reject);
    dt_cap_replay_ch2_accept = api->resolve_rva(p.replay_ch2_accept);
    dt_cap_replay_ch2_reject = api->resolve_rva(p.replay_ch2_reject);
    dt_cap_replay_ch3_accept = api->resolve_rva(p.replay_ch3_accept);
    dt_cap_replay_ch3_reject = api->resolve_rva(p.replay_ch3_reject);

    dt_cap_bed_deposit_accept_cont = api->resolve_rva(p.bed_deposit_apply_accept_cont);
    dt_cap_bed_deposit_reject = api->resolve_rva(p.bed_deposit_apply_reject);
    dt_cap_bed_reconcile_stock_lo = api->resolve_rva(p.bed_reconcile_stock_lo);
    dt_cap_bed_reconcile_cont_hi = api->resolve_rva(p.bed_reconcile_cont_hi);

    // Expand ingress filters over dynamic data. Native eight-slot writes keep their stock guards.
    if (is_27700264) {
        const uint32_t result = install_27700264_recipient_limits(api, p);
        if (result != DT_MOD_OK)
            return result;
    } else if (is_27634278) {
        const uint32_t result = install_27634278_recipient_limits(api, p);
        if (result != DT_MOD_OK)
            return result;
    } else if (is_27535554) {
        const uint32_t result = install_27535554_recipient_limits(api, p);
        if (result != DT_MOD_OK)
            return result;
    } else if (is_27601761) {
        const uint32_t result = install_27601761_recipient_limits(api, p);
        if (result != DT_MOD_OK)
            return result;
    } else if (uses_expanded_slots) {
        const uint32_t result = is_v02 ? install_v02_recipient_limits(api, p) : install_staging_recipient_limits(api, p);
        if (result != DT_MOD_OK)
            return result;
    }
    if (is_27489676) {
        const uint32_t result = install_machine_request_limits_27489676(api);
        if (result != DT_MOD_OK)
            return result;
    } else if (is_27427751) {
        const uint32_t result = install_machine_request_limits_27427751(api);
        if (result != DT_MOD_OK)
            return result;
    } else if (is_27397682) {
        const uint32_t result = install_machine_request_limits(api);
        if (result != DT_MOD_OK)
            return result;
    }

    // 1. Host admission cap (4 -> 16) and full-session log/refusal strings.
    DT_CAP_CHECK_OK(api->patch_bytes(p.admission_cmp, p.exp_admission, p.new_admission, sizeof(p.exp_admission)), "admission_cmp");

    static constexpr uint8_t kExpImm4[5] = {0xBAu, 0x04u, 0x00u, 0x00u, 0x00u};
    static constexpr uint8_t kNewImm16[5] = {0xBAu, 0x10u, 0x00u, 0x00u, 0x00u};
    DT_CAP_CHECK_OK(api->patch_bytes(p.admission_host_log_arg, kExpImm4, kNewImm16, sizeof(kExpImm4)), "admission_host_log");
    DT_CAP_CHECK_OK(api->patch_bytes(p.admission_refuse_arg, kExpImm4, kNewImm16, sizeof(kExpImm4)), "admission_refuse_msg");

    // 2. Avatars (8 -> 16) + Remote RightHand slot guard.
    static constexpr uint8_t kExpHandCmp[4] = {0x41u, 0x83u, 0xF8u, 0x07u};
    static constexpr uint8_t kNewHandCmp[4] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.remote_right_hand_cmp, kExpHandCmp, kNewHandCmp, sizeof(kExpHandCmp)), "remote_right_hand");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.avatar_loop_check, p.exp_avatar_loop, p.avatar_loop_len,
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_avatar_loop_27700264_asm
                              : is_27535554 ? &dt_cap_avatar_loop_27535554_asm
                              : (is_27634278 || is_27601761) ? &dt_cap_avatar_loop_27601761_asm
                              : (is_27489676 || is_27427751) ? &dt_cap_avatar_loop_27427751_asm
                              : is_27366926 ? &dt_cap_avatar_loop_27366926_asm
                                            : &dt_cap_avatar_loop_asm), &dt_cap_avatar_loop_next), "avatar_loop");
    DT_CAP_CHECK_OK(api->hook_call(
        p.call_set_avatar_name, p.set_machine_name,
        reinterpret_cast<void*>(&hook_set_avatar_name),
        reinterpret_cast<void**>(&g_stock_set_machine_name)), "avatar_name_sso");

    // 3. SteamID table.
    DT_CAP_CHECK_OK(api->hook_jump(
        p.steam_id_write, p.exp_sid_write, sizeof(p.exp_sid_write),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_steamid_write_27700264_asm
                              : is_27634278 ? &dt_cap_steamid_write_27634278_asm
                              : is_27535554 ? &dt_cap_steamid_write_27601761_asm<0x15F10u>
                              : is_27601761 ? &dt_cap_steamid_write_27601761_asm<0x13D70u>
                              : is_27489676 ? &dt_cap_steamid_write_v02_asm<0x15C50u>
                              : is_27427751 ? &dt_cap_steamid_write_v02_asm<0x15BB0u>
                              : is_27397682 ? &dt_cap_steamid_write_v02_asm<0x159F0u>
                              : is_27366926 ? &dt_cap_steamid_write_v02_asm<0x158B0u>
                              : is_27314317 ? &dt_cap_steamid_write_staging_asm<0x15F30u>
                              : is_27290801 ? &dt_cap_steamid_write_staging_asm<0x15F10u>
                              : uses_expanded_slots ? &dt_cap_steamid_write_staging_asm<0x15EF0u>
                              : is_27184849 ? &dt_cap_steamid_write_27184849_asm
                                            : &dt_cap_steamid_write_27140130_asm),
        &dt_cap_steamid_write_cont), "steamid_write");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.steam_id_dup_check, p.exp_sid_dup, sizeof(p.exp_sid_dup),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_steamid_dup_27700264_asm
                              : is_27634278 ? &dt_cap_steamid_dup_27634278_asm
                              : is_27535554 ? &dt_cap_steamid_dup_27601761_asm<0x15F10u>
                              : is_27601761 ? &dt_cap_steamid_dup_27601761_asm<0x13D70u>
                              : is_27489676 ? &dt_cap_steamid_dup_v02_asm<0x15C50u>
                              : is_27427751 ? &dt_cap_steamid_dup_v02_asm<0x15BB0u>
                              : is_27397682 ? &dt_cap_steamid_dup_v02_asm<0x159F0u>
                              : is_27366926 ? &dt_cap_steamid_dup_v02_asm<0x158B0u>
                              : is_27314317 ? &dt_cap_steamid_dup_staging_asm<0x15F30u>
                              : is_27290801 ? &dt_cap_steamid_dup_staging_asm<0x15F10u>
                              : uses_expanded_slots ? &dt_cap_steamid_dup_staging_asm<0x15EF0u>
                              : is_27184849 ? &dt_cap_steamid_dup_27184849_asm
                                            : &dt_cap_steamid_dup_27140130_asm),
        &dt_cap_steamid_dup_cont), "steamid_dup");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.steam_id_clear, p.exp_sid_clear, sizeof(p.exp_sid_clear),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_steamid_clear_27700264_asm
                              : is_27634278 ? &dt_cap_steamid_clear_27634278_asm
                              : is_27535554 ? &dt_cap_steamid_clear_27601761_asm<0x15F10u>
                              : is_27601761 ? &dt_cap_steamid_clear_27601761_asm<0x13D70u>
                              : is_27489676 ? &dt_cap_steamid_clear_27397682_asm<0x15C50u>
                              : is_27427751 ? &dt_cap_steamid_clear_27397682_asm<0x15BB0u>
                              : is_27397682 ? &dt_cap_steamid_clear_27397682_asm<0x159F0u>
                              : is_27366926 ? &dt_cap_steamid_clear_staging_asm<0x158B0u>
                              : is_27314317 ? &dt_cap_steamid_clear_staging_asm<0x15F30u>
                              : is_27290801 ? &dt_cap_steamid_clear_staging_asm<0x15F10u>
                              : uses_expanded_slots ? &dt_cap_steamid_clear_staging_asm<0x15EF0u>
                              : is_27184849 ? &dt_cap_steamid_clear_27184849_asm
                                            : &dt_cap_steamid_clear_27140130_asm),
        &dt_cap_steamid_clear_cont), "steamid_clear");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.steam_id_read1, p.exp_sid_read1, sizeof(p.exp_sid_read1),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_steamid_read1_27700264_asm
                              : is_27634278 ? &dt_cap_steamid_read1_27634278_asm
                              : is_27535554 ? &dt_cap_steamid_read1_27601761_asm<0x15F10u>
                              : is_27601761 ? &dt_cap_steamid_read1_27601761_asm<0x13D70u>
                              : is_27489676 ? &dt_cap_steamid_read1_27397682_asm<0x15C50u>
                              : is_27427751 ? &dt_cap_steamid_read1_27397682_asm<0x15BB0u>
                              : is_27397682 ? &dt_cap_steamid_read1_27397682_asm<0x159F0u>
                              : is_27366926 ? &dt_cap_steamid_read1_staging_asm<0x158B0u>
                              : is_27314317 ? &dt_cap_steamid_read1_staging_asm<0x15F30u>
                              : is_27290801 ? &dt_cap_steamid_read1_staging_asm<0x15F10u>
                              : uses_expanded_slots ? &dt_cap_steamid_read1_staging_asm<0x15EF0u>
                              : is_27184849 ? &dt_cap_steamid_read1_27184849_asm
                                            : &dt_cap_steamid_read1_27140130_asm),
        &dt_cap_steamid_read1_cont), "steamid_read1");

    DT_CAP_CHECK_OK(api->patch_bytes(p.steam_id_read2_guard, p.exp_read2_guard, p.new_read2_guard, p.read2_guard_len), "steamid_read2_guard");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.steam_id_read2, p.exp_sid_read2, sizeof(p.exp_sid_read2),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_steamid_read2_27700264_asm
                              : is_27634278 ? &dt_cap_steamid_read2_27634278_asm
                              : is_27535554 ? &dt_cap_steamid_read2_27601761_asm<0x15F10u>
                              : is_27601761 ? &dt_cap_steamid_read2_27601761_asm<0x13D70u>
                              : is_27489676 ? &dt_cap_steamid_read2_27397682_asm<0x15C50u>
                              : is_27427751 ? &dt_cap_steamid_read2_27397682_asm<0x15BB0u>
                              : is_27397682 ? &dt_cap_steamid_read2_27397682_asm<0x159F0u>
                              : is_27366926 ? &dt_cap_steamid_read2_staging_asm<0x158B0u>
                              : is_27314317 ? &dt_cap_steamid_read2_staging_asm<0x15F30u>
                              : is_27290801 ? &dt_cap_steamid_read2_staging_asm<0x15F10u>
                              : uses_expanded_slots ? &dt_cap_steamid_read2_staging_asm<0x15EF0u>
                              : is_27184849 ? &dt_cap_steamid_read2_27184849_asm
                                            : &dt_cap_steamid_read2_27140130_asm),
        &dt_cap_steamid_read2_cont), "steamid_read2");

    // Staging 3 merged this lookup into the guarded second read.
    if (p.steam_id_lookup_guard) {
        DT_CAP_CHECK_OK(api->hook_jump(
            p.steam_id_lookup_guard, p.exp_sid_lookup, p.exp_sid_lookup_len,
            reinterpret_cast<void*>(is_27366926 ? &dt_cap_steamid_lookup_staging_asm<0x158B0u>
                                  : is_27314317 ? &dt_cap_steamid_lookup_staging_asm<0x15F30u>
                                  : is_27290801 ? &dt_cap_steamid_lookup_staging_asm<0x15F10u>
                                  : uses_expanded_slots ? &dt_cap_steamid_lookup_staging_asm<0x15EF0u>
                                  : is_27184849 ? &dt_cap_steamid_lookup_27184849_asm
                                                : &dt_cap_steamid_lookup_27140130_asm),
            nullptr), "steamid_lookup");
    }

    // 3b. Build-27184849-only SteamID sites: ESC Ban UI, Host Ban backend, net peer status, world reload snapshot/restore.
    if (is_27184849) {
        dt_cap_sid1_skip = api->resolve_rva(0x125E918u);
        dt_cap_sid2_oob = api->resolve_rva(0xB8A260u);
        dt_cap_sid2_not_host = api->resolve_rva(0xB8A269u);

        static constexpr uint8_t kExpSid1BanUi[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x49u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0xB0u, 0x56u, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x3Au, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(install_jump_27184849(
            api, 0x125EAC5u, kExpSid1BanUi, sizeof(kExpSid1BanUi),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend[27] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0xEAu, 0x01u, 0x00u, 0x00u,
            0x45u, 0x84u, 0xC9u, 0x0Fu, 0x84u, 0xEAu, 0x01u, 0x00u, 0x00u,
            0x4Du, 0x8Bu, 0x84u, 0xC3u, 0xB0u, 0x56u, 0x01u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27184849(
            api, 0xB8A06Cu, kExpSid2BanBackend, sizeof(kExpSid2BanBackend),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_asm), &dt_cap_sid2_cont), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27184849(
            api, 0xB67119u, kExpSid3PeerStatus, sizeof(kExpSid3PeerStatus),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_asm), &dt_cap_sid3_cont), "steamid_peer_status");

        static constexpr uint8_t kExpSid4Snap[16] = {
            0xC5u, 0x7Au, 0x7Eu, 0x8Fu, 0xB0u, 0x56u, 0x01u, 0x00u,
            0xC5u, 0x7Au, 0x7Eu, 0x87u, 0xC0u, 0x56u, 0x01u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27184849(
            api, 0x1265825u, kExpSid4Snap, sizeof(kExpSid4Snap),
            reinterpret_cast<void*>(&dt_cap_sid4_snap_asm), &dt_cap_sid4_snap_cont), "steamid_reload_snap");

        static constexpr uint8_t kExpSid4Rest[8] = {
            0xC5u, 0xFEu, 0x7Fu, 0xA7u, 0xD0u, 0x56u, 0x01u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27184849(
            api, 0x1265DFCu, kExpSid4Rest, sizeof(kExpSid4Rest),
            reinterpret_cast<void*>(&dt_cap_sid4_rest_asm), &dt_cap_sid4_rest_cont), "steamid_reload_rest");
    } else if (is_27366926) {
        // The expanded slots use the same host-ban and peer-status checks as stock slots.
        dt_cap_sid1_skip = api->resolve_rva(0x1268C8Eu);
        dt_cap_sid2_oob = api->resolve_rva(0xBBC236u);
        dt_cap_sid2_not_host = api->resolve_rva(0xBBC23Fu);
        dt_cap_sid2_cont = api->resolve_rva(0xBBC341u);

        static constexpr uint8_t kExpSid1BanUi27366926[25] = {0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu, 0x48u, 0x83u,
            0xBCu, 0xC3u, 0xB0u, 0x58u, 0x01u, 0x00u, 0x00u, 0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu,
            0xFFu};
        DT_CAP_CHECK_OK(install_jump_27366926(
            api, 0x1268E50u, kExpSid1BanUi27366926, sizeof(kExpSid1BanUi27366926),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27366926_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27366926[10] = {0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xFAu, 0x00u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27366926(
            api, 0xBBC22Cu, kExpSid2BanBackend27366926, sizeof(kExpSid2BanBackend27366926),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27366926_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27366926[9] = {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27366926(
            api, 0xB97D19u, kExpSid3PeerStatus27366926, sizeof(kExpSid3PeerStatus27366926),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27366926_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27700264) {
        dt_cap_sid1_skip = api->resolve_rva(0x118C4CEu);
        dt_cap_sid1_cont = api->resolve_rva(0x118CD57u);
        dt_cap_sid2_oob = api->resolve_rva(0xB5A0D6u);
        dt_cap_sid2_not_host = api->resolve_rva(0xB5A0DFu);
        dt_cap_sid2_cont = api->resolve_rva(0xB5A1E1u);

        static constexpr uint8_t kExpSid1BanUi27700264[21] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x77u, 0x0Fu,
            0x49u, 0x83u, 0xBCu, 0xC7u, 0x10u, 0x1Eu, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x85u, 0x89u, 0x08u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0x118C4B9u, kExpSid1BanUi27700264, sizeof(kExpSid1BanUi27700264),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27700264_asm), nullptr), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27700264[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x02u, 0x01u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xB5A0CCu, kExpSid2BanBackend27700264, sizeof(kExpSid2BanBackend27700264),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27700264_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27700264[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xAFu, 0x0Du, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xB51038u, kExpSid3PeerStatus27700264, sizeof(kExpSid3PeerStatus27700264),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27700264_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27634278) {
        dt_cap_sid1_skip = api->resolve_rva(0x126364Fu);
        dt_cap_sid2_oob = api->resolve_rva(0xBC3736u);
        dt_cap_sid2_not_host = api->resolve_rva(0xBC373Fu);
        dt_cap_sid2_cont = api->resolve_rva(0xBC3829u);

        static constexpr uint8_t kExpSid1BanUi27634278[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x38u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0x30u, 0x1Eu, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x29u, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0x126380Du, kExpSid1BanUi27634278, sizeof(kExpSid1BanUi27634278),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27634278_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27634278[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xEAu, 0x00u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xBC372Cu, kExpSid2BanBackend27634278, sizeof(kExpSid2BanBackend27634278),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27634278_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27634278[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x15u, 0x15u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xBD8DC2u, kExpSid3PeerStatus27634278, sizeof(kExpSid3PeerStatus27634278),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27634278_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27535554) {
        dt_cap_sid1_skip = api->resolve_rva(0x12B87DDu);
        dt_cap_sid2_oob = api->resolve_rva(0xC15D36u);
        dt_cap_sid2_not_host = api->resolve_rva(0xC15D3Fu);
        dt_cap_sid2_cont = api->resolve_rva(0xC15E51u);

        static constexpr uint8_t kExpSid1BanUi27535554[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x38u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0x10u, 0x5Fu, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x29u, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0x12B899Bu, kExpSid1BanUi27535554, sizeof(kExpSid1BanUi27535554),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27535554_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27535554[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x0Au, 0x01u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xC15D2Cu, kExpSid2BanBackend27535554, sizeof(kExpSid2BanBackend27535554),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27535554_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27535554[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xA6u, 0x16u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xC2B1B9u, kExpSid3PeerStatus27535554, sizeof(kExpSid3PeerStatus27535554),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27535554_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27601761) {
        dt_cap_sid1_skip = api->resolve_rva(0x12411A8u);
        dt_cap_sid2_oob = api->resolve_rva(0xBBD0F6u);
        dt_cap_sid2_not_host = api->resolve_rva(0xBBD0FFu);
        dt_cap_sid2_cont = api->resolve_rva(0xBBD1F1u);

        static constexpr uint8_t kExpSid1BanUi27601761[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x38u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0x70u, 0x3Du, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x29u, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0x1241366u, kExpSid1BanUi27601761, sizeof(kExpSid1BanUi27601761),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27601761_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27601761[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xEAu, 0x00u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xBBD0ECu, kExpSid2BanBackend27601761, sizeof(kExpSid2BanBackend27601761),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27601761_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27601761[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x25u, 0x15u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(api->hook_jump(
            0xBD2672u, kExpSid3PeerStatus27601761, sizeof(kExpSid3PeerStatus27601761),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27601761_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27489676) {
        // The expanded slots use the same host-ban and peer-status checks as stock slots.
        dt_cap_sid1_skip = api->resolve_rva(0x1320F76u);
        dt_cap_sid2_oob = api->resolve_rva(0xC3C746u);
        dt_cap_sid2_not_host = api->resolve_rva(0xC3C74Fu);
        dt_cap_sid2_cont = api->resolve_rva(0xC3C849u);

        static constexpr uint8_t kExpSid1BanUi27489676[25] = {0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu, 0x48u, 0x83u,
            0xBCu, 0xC3u, 0x50u, 0x5Cu, 0x01u, 0x00u, 0x00u, 0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu,
            0xFFu};
        DT_CAP_CHECK_OK(install_jump_27489676(
            api, 0x1321138u, kExpSid1BanUi27489676, sizeof(kExpSid1BanUi27489676),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27489676_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27489676[10] = {0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xF2u, 0x00u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27489676(
            api, 0xC3C73Cu, kExpSid2BanBackend27489676, sizeof(kExpSid2BanBackend27489676),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27489676_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27489676[9] = {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27489676(
            api, 0xC17E99u, kExpSid3PeerStatus27489676, sizeof(kExpSid3PeerStatus27489676),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27489676_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27427751) {
        // The expanded slots use the same host-ban and peer-status checks as stock slots.
        dt_cap_sid1_skip = api->resolve_rva(0x130B376u);
        dt_cap_sid2_oob = api->resolve_rva(0xC32086u);
        dt_cap_sid2_not_host = api->resolve_rva(0xC3208Fu);
        dt_cap_sid2_cont = api->resolve_rva(0xC32189u);

        static constexpr uint8_t kExpSid1BanUi27427751[25] = {0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu, 0x48u, 0x83u,
            0xBCu, 0xC3u, 0xB0u, 0x5Bu, 0x01u, 0x00u, 0x00u, 0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu,
            0xFFu};
        DT_CAP_CHECK_OK(install_jump_27427751(
            api, 0x130B538u, kExpSid1BanUi27427751, sizeof(kExpSid1BanUi27427751),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27427751_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27427751[10] = {0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xF2u, 0x00u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27427751(
            api, 0xC3207Cu, kExpSid2BanBackend27427751, sizeof(kExpSid2BanBackend27427751),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27427751_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27427751[9] = {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27427751(
            api, 0xC0D7D9u, kExpSid3PeerStatus27427751, sizeof(kExpSid3PeerStatus27427751),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27427751_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27397682) {
        // The expanded slots use the same host-ban and peer-status checks as stock slots.
        dt_cap_sid1_skip = api->resolve_rva(0x12F1AB6u);
        dt_cap_sid2_oob = api->resolve_rva(0xC228C6u);
        dt_cap_sid2_not_host = api->resolve_rva(0xC228CFu);
        dt_cap_sid2_cont = api->resolve_rva(0xC229C9u);

        static constexpr uint8_t kExpSid1BanUi27397682[25] = {0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu, 0x48u, 0x83u,
            0xBCu, 0xC3u, 0xF0u, 0x59u, 0x01u, 0x00u, 0x00u, 0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu,
            0xFFu};
        DT_CAP_CHECK_OK(install_jump_27397682(
            api, 0x12F1C78u, kExpSid1BanUi27397682, sizeof(kExpSid1BanUi27397682),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27397682_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27397682[10] = {0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0xF2u, 0x00u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27397682(
            api, 0xC228BCu, kExpSid2BanBackend27397682, sizeof(kExpSid2BanBackend27397682),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27397682_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27397682[9] = {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u};
        DT_CAP_CHECK_OK(install_jump_27397682(
            api, 0xBFE019u, kExpSid3PeerStatus27397682, sizeof(kExpSid3PeerStatus27397682),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27397682_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27314317) {
        // The expanded slots use the same host-ban and peer-status checks as stock slots.
        dt_cap_sid1_skip = api->resolve_rva(0x120A90Eu);
        dt_cap_sid2_oob = api->resolve_rva(0xB602F6u);
        dt_cap_sid2_not_host = api->resolve_rva(0xB602FFu);
        dt_cap_sid2_cont = api->resolve_rva(0xB60421u);

        static constexpr uint8_t kExpSid1BanUi27314317[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0x30u, 0x5Fu, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(install_jump_27314317(
            api, 0x120AAD0u, kExpSid1BanUi27314317, sizeof(kExpSid1BanUi27314317),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27314317_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27314317[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Au, 0x01u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27314317(
            api, 0xB602ECu, kExpSid2BanBackend27314317, sizeof(kExpSid2BanBackend27314317),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27314317_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27314317[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27314317(
            api, 0xB3C4D9u, kExpSid3PeerStatus27314317, sizeof(kExpSid3PeerStatus27314317),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27314317_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (is_27290801) {
        // The expanded slots use the same host-ban and peer-status checks as stock slots.
        dt_cap_sid1_skip = api->resolve_rva(0x11FC14Eu);
        dt_cap_sid2_oob = api->resolve_rva(0xB484B6u);
        dt_cap_sid2_not_host = api->resolve_rva(0xB484BFu);
        dt_cap_sid2_cont = api->resolve_rva(0xB485E1u);

        static constexpr uint8_t kExpSid1BanUi27290801[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0x10u, 0x5Fu, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(install_jump_27290801(
            api, 0x11FC310u, kExpSid1BanUi27290801, sizeof(kExpSid1BanUi27290801),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27290801_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27290801[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Au, 0x01u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27290801(
            api, 0xB484ACu, kExpSid2BanBackend27290801, sizeof(kExpSid2BanBackend27290801),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27290801_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27290801[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27290801(
            api, 0xB24699u, kExpSid3PeerStatus27290801, sizeof(kExpSid3PeerStatus27290801),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27290801_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    } else if (uses_expanded_slots) {
        // Build 27267753 SteamID sites: ESC Ban UI, Host Ban backend, net peer status
        // (world reload steam_id snapshot/restore path was removed in staging build 27267753).
        dt_cap_sid1_skip = api->resolve_rva(0x11BFF8Eu);
        dt_cap_sid2_oob = api->resolve_rva(0xB0E4F6u);
        dt_cap_sid2_not_host = api->resolve_rva(0xB0E4FFu);
        dt_cap_sid2_cont = api->resolve_rva(0xB0E621u);

        static constexpr uint8_t kExpSid1BanUi27267753[25] = {
            0x48u, 0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0x34u, 0xFEu, 0xFFu, 0xFFu,
            0x48u, 0x83u, 0xBCu, 0xC3u, 0xF0u, 0x5Eu, 0x01u, 0x00u, 0x00u,
            0x0Fu, 0x84u, 0x25u, 0xFEu, 0xFFu, 0xFFu,
        };
        DT_CAP_CHECK_OK(install_jump_27267753(
            api, 0x11C0150u, kExpSid1BanUi27267753, sizeof(kExpSid1BanUi27267753),
            reinterpret_cast<void*>(&dt_cap_sid1_ban_ui_27267753_asm), &dt_cap_sid1_cont), "steamid_ban_ui");

        static constexpr uint8_t kExpSid2BanBackend27267753[10] = {
            0x41u, 0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Au, 0x01u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27267753(
            api, 0xB0E4ECu, kExpSid2BanBackend27267753, sizeof(kExpSid2BanBackend27267753),
            reinterpret_cast<void*>(&dt_cap_sid2_ban_backend_27267753_asm), nullptr), "steamid_ban_backend");

        static constexpr uint8_t kExpSid3PeerStatus27267753[9] = {
            0x83u, 0xFAu, 0x07u, 0x0Fu, 0x86u, 0x1Eu, 0x10u, 0x00u, 0x00u,
        };
        DT_CAP_CHECK_OK(install_jump_27267753(
            api, 0xAEA6D9u, kExpSid3PeerStatus27267753, sizeof(kExpSid3PeerStatus27267753),
            reinterpret_cast<void*>(&dt_cap_sid3_peer_status_27267753_asm), &dt_cap_sid3_cont), "steamid_peer_status");
    }

    // 4. Owned-machine roster RB-trees.
    DT_CAP_CHECK_OK(api->hook_call(
        p.call_rebuild_roster_a, p.rebuild_roster_trees,
        reinterpret_cast<void*>(&hook_rebuild_roster_trees<0>),
        reinterpret_cast<void**>(&g_stock_rebuild_roster[0])), "rebuild_roster_a");
    DT_CAP_CHECK_OK(api->hook_call(
        p.call_rebuild_roster_b, p.rebuild_roster_trees,
        reinterpret_cast<void*>(&hook_rebuild_roster_trees<1>),
        reinterpret_cast<void**>(&g_stock_rebuild_roster[1])), "rebuild_roster_b");

    if (is_27700264) {
        static constexpr uint8_t kExpRosterCmp27700264[4] = {0x41u, 0x83u, 0xFCu, 0x07u};
        static constexpr uint8_t kNewRosterCmp27700264[4] = {0x41u, 0x83u, 0xFCu, 0x0Fu};
        DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_cmp, kExpRosterCmp27700264, kNewRosterCmp27700264, sizeof(kExpRosterCmp27700264)), "roster_slot_cmp");
    } else if (is_27634278) {
        static constexpr uint8_t kExpRosterCmp27634278[4] = {0x41u, 0x83u, 0xFEu, 0x07u};
        static constexpr uint8_t kNewRosterCmp27634278[4] = {0x41u, 0x83u, 0xFEu, 0x0Fu};
        DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_cmp, kExpRosterCmp27634278, kNewRosterCmp27634278, sizeof(kExpRosterCmp27634278)), "roster_slot_cmp");
    } else {
        DT_CAP_CHECK_OK(api->patch_bytes(p.roster_slot_cmp, p.exp_roster_cmp, p.new_roster_cmp, sizeof(p.exp_roster_cmp)), "roster_slot_cmp");
    }

    DT_CAP_CHECK_OK(api->hook_jump(
        p.roster_select_tree, p.exp_roster_select, (is_27700264 || is_27634278) ? 8u : sizeof(p.exp_roster_select),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_roster_get_27700264_asm
                              : is_27634278 ? &dt_cap_roster_get_27634278_asm
                              : is_27535554 ? &dt_cap_roster_get_27535554_asm
                              : is_27601761 ? &dt_cap_roster_get_27601761_asm
                              : is_27489676 ? &dt_cap_roster_get_27397682_asm<0x15C90u>
                              : is_27427751 ? &dt_cap_roster_get_27397682_asm<0x15BF0u>
                              : is_27397682 ? &dt_cap_roster_get_27397682_asm<0x15A30u>
                              : is_27366926 ? &dt_cap_roster_get_staging_asm<0x158F0u>
                              : is_27314317 ? &dt_cap_roster_get_staging_asm<0x15F70u>
                              : is_27290801 ? &dt_cap_roster_get_staging_asm<0x15F50u>
                              : uses_expanded_slots ? &dt_cap_roster_get_staging_asm<0x15F30u>
                              : is_27184849 ? &dt_cap_roster_get_27184849_asm
                                            : &dt_cap_roster_get_27140130_asm),
        &dt_cap_roster_get_cont), "roster_select");

    // 5. Hold pairs + unified leave/reset cleanup.
    static constexpr uint8_t kExpHoldGuard[3] = {0x83u, 0xF8u, 0x07u};
    static constexpr uint8_t kNewHoldGuard[3] = {0x83u, 0xF8u, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.hold_write_guard, kExpHoldGuard, kNewHoldGuard, sizeof(kExpHoldGuard)), "hold_guard");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.hold_write_store, p.exp_hold_store, p.exp_hold_store_len,
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_hold_write_27700264_asm
                              : is_27634278 ? &dt_cap_hold_write_27634278_asm
                              : is_27535554 ? &dt_cap_hold_write_27601761_asm<0x110D0u>
                              : is_27601761 ? &dt_cap_hold_write_27601761_asm<0xF810u>
                              : is_27489676 ? &dt_cap_hold_write_staging_asm<0x10E10u>
                              : is_27427751 ? &dt_cap_hold_write_staging_asm<0x10DD0u>
                              : is_27397682 ? &dt_cap_hold_write_staging_asm<0x10CB0u>
                              : is_27366926 ? &dt_cap_hold_write_staging_asm<0x10BF0u>
                              : is_27314317 ? &dt_cap_hold_write_staging_asm<0x11270u>
                              : is_27290801 ? &dt_cap_hold_write_staging_asm<0x11250u>
                              : uses_expanded_slots ? &dt_cap_hold_write_staging_asm<0x11230u>
                              : is_27184849 ? &dt_cap_hold_write_27184849_asm
                                            : &dt_cap_hold_write_27140130_asm),
        &dt_cap_hold_write_cont), "hold_store");

    DT_CAP_CHECK_OK(api->hook_call(
        p.call_clear_hold[0], p.clear_player_hold_pairs,
        reinterpret_cast<void*>(&hook_clear_player_hold_pairs<0>),
        reinterpret_cast<void**>(&g_stock_clear_hold[0])), "clear_hold_a");
    DT_CAP_CHECK_OK(api->hook_call(
        p.call_clear_hold[1], p.clear_player_hold_pairs,
        reinterpret_cast<void*>(&hook_clear_player_hold_pairs<1>),
        reinterpret_cast<void**>(&g_stock_clear_hold[1])), "clear_hold_b");
    DT_CAP_CHECK_OK(api->hook_call(
        p.call_clear_hold[2], p.clear_player_hold_pairs,
        reinterpret_cast<void*>(&hook_clear_player_hold_pairs<2>),
        reinterpret_cast<void**>(&g_stock_clear_hold[2])), "clear_hold_c");
    DT_CAP_CHECK_OK(api->hook_call(
        p.call_clear_hold[3], p.clear_player_hold_pairs,
        reinterpret_cast<void*>(&hook_clear_player_hold_pairs<3>),
        reinterpret_cast<void**>(&g_stock_clear_hold[3])), "clear_hold_d");

    // 5b. All 6 hold_pairs[8..15] readers (FNV-1a state hash, remote-hold match, indexed scan,
    // two pointer-walk loops, and debug dump fprintf) on all builds.
    DT_CAP_CHECK_OK(api->hook_call(
        p.hold_hash_call_site, p.hold_hash_target,
        reinterpret_cast<void*>(&hook_hold_pairs_hash_record),
        reinterpret_cast<void**>(&g_stock_hash_record)), "hold_hp1_hash");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.hold_hp2_site, p.exp_hp2, sizeof(p.exp_hp2),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_hp2_27700264_asm
                              : is_27634278 ? &dt_cap_hp2_27634278_asm
                              : is_27535554 ? &dt_cap_hp2_27535554_asm
                              : is_27601761 ? &dt_cap_hp2_27601761_asm
                              : is_27489676 ? &dt_cap_hp2_27489676_asm
                              : is_27427751 ? &dt_cap_hp2_27427751_asm
                              : is_27397682 ? &dt_cap_hp2_27397682_asm
                              : is_27366926 ? &dt_cap_hp2_27366926_asm
                              : is_27314317 ? &dt_cap_hp2_27314317_asm
                              : is_27290801 ? &dt_cap_hp2_27290801_asm
                              : uses_expanded_slots ? &dt_cap_hp2_27267753_asm
                              : is_27184849 ? &dt_cap_hp2_27184849_asm
                                            : &dt_cap_hp2_27140130_asm),
        &dt_cap_hp2_cont), "hold_hp2_match");

    static constexpr uint8_t kExpHp3Cmp[4] = {0x48u, 0x83u, 0xFEu, 0x08u};
    static constexpr uint8_t kNewHp3Cmp[4] = {0x48u, 0x83u, 0xFEu, 0x10u};
    static constexpr uint8_t kExpHp3Cmp27634278[4] = {0x48u, 0x83u, 0xFBu, 0x08u};
    static constexpr uint8_t kNewHp3Cmp27634278[4] = {0x48u, 0x83u, 0xFBu, 0x10u};
    DT_CAP_CHECK_OK(api->patch_bytes(
        p.hold_hp3_cmp,
        is_27634278 ? kExpHp3Cmp27634278 : kExpHp3Cmp,
        is_27634278 ? kNewHp3Cmp27634278 : kNewHp3Cmp,
        sizeof(kExpHp3Cmp)), "hold_hp3_cmp");

    static constexpr uint8_t kExpHp3Load27700264[5] = {
        0x49u, 0x8Bu, 0x7Cu, 0xF7u, 0x58u,
    };
    static constexpr uint8_t kExpHp3Load27634278[10] = {
        0x48u, 0x8Bu, 0x44u, 0x24u, 0x78u,
        0x48u, 0x8Bu, 0x74u, 0xD8u, 0x58u,
    };
    DT_CAP_CHECK_OK(api->hook_jump(
        p.hold_hp3_load,
        is_27700264 ? kExpHp3Load27700264 : (is_27634278 ? kExpHp3Load27634278 : p.exp_hp3_load),
        is_27700264 ? sizeof(kExpHp3Load27700264) : (is_27634278 ? sizeof(kExpHp3Load27634278) : sizeof(p.exp_hp3_load)),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_hp3_27700264_asm
                              : is_27634278 ? &dt_cap_hp3_27634278_asm
                              : is_27535554 ? &dt_cap_hp3_27535554_asm
                              : is_27601761 ? &dt_cap_hp3_27601761_asm
                              : is_27489676 ? &dt_cap_hp3_27489676_asm
                              : is_27427751 ? &dt_cap_hp3_27427751_asm
                              : is_27397682 ? &dt_cap_hp3_27397682_asm
                              : is_27366926 ? &dt_cap_hp3_27366926_asm
                              : is_27314317 ? &dt_cap_hp3_27314317_asm
                              : is_27290801 ? &dt_cap_hp3_27290801_asm
                              : uses_expanded_slots ? &dt_cap_hp3_27267753_asm
                              : is_27184849 ? &dt_cap_hp3_27184849_asm
                                            : &dt_cap_hp3_27140130_asm),
        &dt_cap_hp3_cont), "hold_hp3_load");

    static constexpr uint8_t kExpHp4Step[13] = {
        0x49u, 0x83u, 0xC1u, 0x08u, 0x4Du, 0x39u, 0xCCu,
        0x0Fu, 0x84u, 0xB7u, 0x00u, 0x00u, 0x00u,
    };
    static constexpr uint8_t kExpHp4Step27700264[13] = {
        0x48u, 0x83u, 0xC3u, 0x08u, 0x48u, 0x39u, 0xDFu,
        0x0Fu, 0x84u, 0xA5u, 0x00u, 0x00u, 0x00u,
    };
    static constexpr uint8_t kExpHp4Step27634278[13] = {
        0x49u, 0x83u, 0xC1u, 0x08u, 0x4Du, 0x39u, 0xCCu,
        0x0Fu, 0x84u, 0xFFu, 0x00u, 0x00u, 0x00u,
    };
    static constexpr uint8_t kExpHp4Step27601761[15] = {
        0x49u, 0x83u, 0xC1u, 0x08u, 0x4Cu, 0x39u, 0x4Cu, 0x24u, 0x30u,
        0x0Fu, 0x84u, 0xE8u, 0x00u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->hook_jump(
        p.hold_hp4_step,
        is_27700264 ? kExpHp4Step27700264 : (is_27634278 ? kExpHp4Step27634278 : (is_27535554 || is_27601761 ? kExpHp4Step27601761 : kExpHp4Step)),
        is_27700264 ? sizeof(kExpHp4Step27700264) : (is_27634278 ? sizeof(kExpHp4Step27634278) : (is_27535554 || is_27601761 ? sizeof(kExpHp4Step27601761) : sizeof(kExpHp4Step))),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_hp4_27700264_asm
                              : is_27634278 ? &dt_cap_hp4_27634278_asm
                              : (is_27535554 || is_27601761) ? &dt_cap_hp4_27601761_asm : &dt_cap_hp4_asm),
        &dt_cap_hp4_cont), "hold_hp4_step");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.hold_hp5_step, p.exp_hp5_step, sizeof(p.exp_hp5_step),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_hp5_27700264_asm
                              : is_27634278 ? &dt_cap_hp5_27634278_asm
                              : is_27535554 ? &dt_cap_hp5_27535554_asm
                              : is_27601761 ? &dt_cap_hp5_27601761_asm
                              : is_staging3 ? &dt_cap_hp5_27397682_asm
                              : (uses_expanded_slots || is_27184849) ? &dt_cap_hp5_27184849_asm : &dt_cap_hp5_27140130_asm),
        &dt_cap_hp5_exit), "hold_hp5_step");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.hold_hp6_dump, p.exp_hp6_dump, sizeof(p.exp_hp6_dump),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_hp6_27700264_asm
                              : is_27634278 ? &dt_cap_hp6_27634278_asm
                              : is_27535554 ? &dt_cap_hp6_27535554_asm
                              : is_27601761 ? &dt_cap_hp6_27601761_asm
                              : is_27489676 ? &dt_cap_hp6_27489676_asm
                              : is_staging3 ? &dt_cap_hp6_27397682_asm
                              : is_27366926 ? &dt_cap_hp6_27366926_asm
                              : uses_expanded_slots ? &dt_cap_hp6_27267753_asm : &dt_cap_hp6_asm),
        &dt_cap_hp6_cont), "hold_hp6_dump");

    // 6. Replay windows (4 channels + channel-2 slot guard).
    static constexpr uint8_t kExpCh2Guard[3] = {0x83u, 0xFAu, 0x07u};
    static constexpr uint8_t kNewCh2Guard[3] = {0x83u, 0xFAu, 0x0Fu};
    DT_CAP_CHECK_OK(api->patch_bytes(p.check_replay_ch2_guard, kExpCh2Guard, kNewCh2Guard, sizeof(kExpCh2Guard)), "replay_ch2_fn_guard");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.replay_ch0_check, p.exp_rep0, sizeof(p.exp_rep0),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_replay_ch0_27700264_asm
                              : is_27634278 ? &dt_cap_replay_ch0_27634278_asm
                              : (is_27535554 || is_27601761) ? &dt_cap_replay_ch0_27601761_asm
                              : is_staging3 ? &dt_cap_replay_ch0_27397682_asm
                              : uses_expanded_slots ? &dt_cap_replay_ch0_27267753_asm : &dt_cap_replay_ch0_asm),
        &dt_cap_replay_ch0_stock), "replay_ch0");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.replay_ch1_check, p.exp_rep1, sizeof(p.exp_rep1),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_replay_ch1_27700264_asm
                              : is_27634278 ? &dt_cap_replay_ch1_27634278_asm
                              : (is_27535554 || is_27601761) ? &dt_cap_replay_ch1_27601761_asm
                              : is_staging3 ? &dt_cap_replay_ch1_27397682_asm
                              : uses_expanded_slots ? &dt_cap_replay_ch1_27267753_asm : &dt_cap_replay_ch1_asm),
        &dt_cap_replay_ch1_stock), "replay_ch1");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.replay_ch2_check, p.exp_rep2, sizeof(p.exp_rep2),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_replay_ch2_27700264_asm
                              : is_27634278 ? &dt_cap_replay_ch2_27634278_asm
                              : (is_27535554 || is_27601761) ? &dt_cap_replay_ch2_27601761_asm
                              : is_staging3 ? &dt_cap_replay_ch2_27397682_asm
                              : uses_expanded_slots ? &dt_cap_replay_ch2_27267753_asm : &dt_cap_replay_ch2_asm),
        &dt_cap_replay_ch2_stock), "replay_ch2");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.replay_ch3_check, p.exp_rep3, sizeof(p.exp_rep3),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_replay_ch3_27700264_asm
                              : is_27634278 ? &dt_cap_replay_ch3_27634278_asm
                              : is_27535554 ? &dt_cap_replay_ch3_27535554_asm
                              : is_27601761 ? &dt_cap_replay_ch3_27601761_asm
                              : is_staging3 ? &dt_cap_replay_ch3_27397682_asm
                              : uses_expanded_slots ? &dt_cap_replay_ch3_27267753_asm
                              : is_27184849 ? &dt_cap_replay_ch3_27184849_asm
                                            : &dt_cap_replay_ch3_27140130_asm),
        &dt_cap_replay_ch3_stock), "replay_ch3");

    // 7. Remote bed grain mass (receive and all stock summation call sites).
    DT_CAP_CHECK_OK(api->patch_bytes(
        p.remote_grain_guard, p.exp_grain_guard, p.new_grain_guard, sizeof(p.exp_grain_guard)), "grain_guard");

    static constexpr uint8_t kExpGrainStore27700264[25] = {
        0x48u, 0x69u, 0xC0u, 0x40u, 0x03u, 0x00u, 0x00u,
        0x49u, 0x03u, 0x84u, 0x24u, 0x90u, 0x23u, 0x01u, 0x00u,
        0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x80u, 0x18u, 0x03u, 0x00u, 0x00u,
    };
    DT_CAP_CHECK_OK(api->hook_jump(
        p.remote_grain_store,
        is_27700264 ? kExpGrainStore27700264 : p.exp_grain_store,
        is_27700264 ? sizeof(kExpGrainStore27700264) : sizeof(p.exp_grain_store),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_grain_store_27700264_asm
                              : is_27634278 ? &dt_cap_grain_store_27634278_asm
                              : is_27535554 ? &dt_cap_grain_store_27601761_asm<0x16710u>
                              : is_27601761 ? &dt_cap_grain_store_27601761_asm<0x144C8u>
                              : is_27489676 ? &dt_cap_grain_store_staging_asm<0x16450u>
                              : is_27427751 ? &dt_cap_grain_store_staging_asm<0x163B0u>
                              : is_27397682 ? &dt_cap_grain_store_staging_asm<0x161F0u>
                              : is_27366926 ? &dt_cap_grain_store_staging_asm<0x16000u>
                              : is_27314317 ? &dt_cap_grain_store_staging_asm<0x16680u>
                              : is_27290801 ? &dt_cap_grain_store_staging_asm<0x16660u>
                              : uses_expanded_slots ? &dt_cap_grain_store_staging_asm<0x16640u>
                              : is_27184849 ? &dt_cap_grain_store_27184849_asm
                                            : &dt_cap_grain_store_27140130_asm),
        &dt_cap_grain_store_cont), "grain_store");

    for (size_t i = 0; i < 9u && p.call_sum_bed_grain[i] != 0u; ++i) {
        DT_CAP_CHECK_OK(api->hook_call(
            p.call_sum_bed_grain[i], p.sum_bed_grain_mass,
            reinterpret_cast<void*>(&hook_sum_bed_grain_mass),
            i == 0u ? reinterpret_cast<void**>(&g_stock_sum_bed_grain) : nullptr), "sum_bed_grain");
    }

    // 8. 16-bit direct-P2P mask (ComputeP2PMask + ShouldAcceptP2P + SendStatusPkt6 + NetRecvDispatch).
    for (size_t i = 0; i < 4u; ++i) {
        DT_CAP_CHECK_OK(api->hook_call(
            p.call_compute_p2p[i], p.compute_p2p_mask,
            reinterpret_cast<void*>(&hook_compute_p2p_mask), nullptr), "compute_p2p_mask");
    }

    DT_CAP_CHECK_OK(api->hook_jump(
        p.should_accept_p2p, p.exp_accept_p2p, sizeof(p.exp_accept_p2p),
        reinterpret_cast<void*>(&hook_should_accept_p2p), nullptr), "should_accept_p2p");

    static constexpr uint8_t kExpSendStatusPkt6[19] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0xB8u, 0x00u, 0x00u, 0x00u
    };
    static constexpr uint8_t kExpSendStatusPkt6_27700264[19] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x81u, 0xECu, 0xA8u, 0x00u, 0x00u, 0x00u
    };
    static constexpr uint8_t kExpNetRecvDispatch27700264[25] = {
        0x41u, 0x57u, 0xB8u, 0x98u, 0x13u, 0x00u, 0x00u,
        0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u,
        0xE8u, 0xBAu, 0xD3u, 0xD2u, 0x00u, 0x48u, 0x29u, 0xC4u,
    };
    DT_CAP_CHECK_OK(api->hook_jump(
        p.send_status_pkt6,
        is_27700264 ? kExpSendStatusPkt6_27700264 : kExpSendStatusPkt6,
        sizeof(kExpSendStatusPkt6),
        reinterpret_cast<void*>(&hook_send_status_pkt6), &dt_cap_send_status_pkt6_cont), "send_status_pkt6");

    DT_CAP_CHECK_OK(api->hook_jump(
        p.net_recv_dispatch,
        is_27700264 ? kExpNetRecvDispatch27700264 : p.exp_net_recv_dispatch,
        is_27700264 ? sizeof(kExpNetRecvDispatch27700264) : sizeof(p.exp_net_recv_dispatch),
        reinterpret_cast<void*>(&hook_net_recv_dispatch), &dt_cap_net_recv_dispatch_cont), "net_recv_dispatch");

    // 9. 16-slot bed deposit_seq (BedDepositApply + BedReconcile).
    DT_CAP_CHECK_OK(api->hook_jump(
        p.bed_deposit_apply_guard, p.exp_bed_deposit_guard, sizeof(p.exp_bed_deposit_guard),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_bed_deposit_apply_27700264_asm
                              : is_27634278 ? &dt_cap_bed_deposit_apply_27634278_asm
                              : is_27535554 ? &dt_cap_bed_deposit_apply_27535554_asm
                              : is_27601761 ? &dt_cap_bed_deposit_apply_27601761_asm
                              : is_27489676 ? &dt_cap_bed_deposit_apply_27489676_asm
                              : is_27427751 ? &dt_cap_bed_deposit_apply_27427751_asm
                              : is_27397682 ? &dt_cap_bed_deposit_apply_27397682_asm
                              : is_27366926 ? &dt_cap_bed_deposit_apply_27366926_asm
                              : is_27314317 ? &dt_cap_bed_deposit_apply_27314317_asm
                              : is_27290801 ? &dt_cap_bed_deposit_apply_27290801_asm
                              : uses_expanded_slots ? &dt_cap_bed_deposit_apply_27267753_asm
                              : is_27184849 ? &dt_cap_bed_deposit_apply_27184849_asm
                                            : &dt_cap_bed_deposit_apply_27140130_asm),
        &dt_cap_bed_deposit_stock), "bed_deposit_apply");

    static constexpr uint8_t kExpBedReconcileGuard[5] = {
        0x83u, 0xF8u, 0x07u, 0x76u, 0x1Eu
    };
    DT_CAP_CHECK_OK(api->hook_jump(
        p.bed_reconcile_guard, kExpBedReconcileGuard, sizeof(kExpBedReconcileGuard),
        reinterpret_cast<void*>(is_27700264 ? &dt_cap_bed_reconcile_27700264_asm
                              : is_27634278 ? &dt_cap_bed_reconcile_27634278_asm
                              : is_27535554 ? &dt_cap_bed_reconcile_27601761_asm<0x174BCu>
                              : is_27601761 ? &dt_cap_bed_reconcile_27601761_asm<0x14E44u>
                              : is_27489676 ? &dt_cap_bed_reconcile_staging_asm<0x171E4u>
                              : is_27427751 ? &dt_cap_bed_reconcile_staging_asm<0x17144u>
                              : is_27397682 ? &dt_cap_bed_reconcile_staging_asm<0x16F84u>
                              : is_27366926 ? &dt_cap_bed_reconcile_staging_asm<0x16D44u>
                              : is_27314317 ? &dt_cap_bed_reconcile_staging_asm<0x173C4u>
                              : is_27290801 ? &dt_cap_bed_reconcile_staging_asm<0x173A4u>
                              : uses_expanded_slots ? &dt_cap_bed_reconcile_staging_asm<0x17384u>
                              : is_27184849 ? &dt_cap_bed_reconcile_27184849_asm
                                            : &dt_cap_bed_reconcile_27140130_asm),
        &dt_cap_bed_reconcile_ret), "bed_reconcile");

    mp_log("mp_cap_16p initialized (16-player tables, 0xF1 P2P mask sync, 0xF2 bed deposit_seq[8..15])");
    return DT_MOD_OK;
}

#undef DT_CAP_CHECK_OK

} // namespace dt_mp_opt
