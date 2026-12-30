/* Core GPU & Grain Pipeline Optimizations — Runtime Hooks
 *
 * Implements dt_core_opt::init_grain_gpu_opt() for supported Steam builds:
 *   1. Per-command-buffer GPU timestamp scope coalescing (grain & ground).
 *   2. Exact grain high-water tail-shrink + descending free-stack maintenance.
 *   3. Scratch-pooled grain hull-plane deduplication with pre-reserved table.
 *   4. Branchless AVX2 (with scalar fallback) 9,860-block ground flag packing.
 */

#include "core_opt_common.h"
#include "grain_gpu_opt.h"

namespace dt_core_opt {

namespace {

// Per-build GPU hooks, timestamp globals and expected instructions.
struct GrainGpuProfile {
    uint32_t call_grain_tick;
    uint32_t grain_tick;
    uint32_t call_ground_dispatch;
    uint32_t ground_dispatch;
    uint32_t gpu_ts_begin;
    uint32_t gpu_ts_end;
    uint32_t get_d3d12_cmd_list;
    uint32_t call_submit_grain;
    uint32_t call_submit_ground;
    uint32_t submit_with_fence;
    uint32_t ts_enabled_ptr;
    uint32_t ts_in_scope;
    uint32_t ts_disabled;
    uint32_t ts_overflow;
    uint32_t ts_cur_slot;
    uint32_t ts_read_idx;
    uint32_t ts_write_idx;
    uint32_t ts_bucket_table;
    uint32_t ts_queue_head;
    uint32_t ts_queue_tail;
    uint32_t ts_query_heap;
    uint32_t call_wait_readback_a;
    uint32_t call_wait_readback_b;
    uint32_t wait_readback;
    uint32_t call_grain_hull_dedup;
    uint32_t grain_hull_dedup;
    uint32_t operator_new;
    uint32_t operator_delete_sized;
    uint32_t ground_flag_pack_site;
    uint32_t ground_flag_pack_continue;
    uint8_t exp_gpu_ts_begin[12];
    uint8_t exp_ground_flag_pack[32];
};

constexpr GrainGpuProfile kGrainGpu27267753 = {
    0x10C3B5Fu, 0x12A9630u, 0x10C3174u, 0xBD8FB0u,
    0x129A4E0u, 0x129A5F0u, 0x14614B0u,
    0x12AD1C4u, 0xBDB2AFu, 0x12956B0u,
    0x20D33C0u, 0x20D1320u, 0x20D1321u, 0x20D1322u, 0x20D1324u,
    0x20D1338u, 0x20D1340u, 0x20D1360u, 0x20D3370u, 0x20D3390u, 0x20D33D8u,
    0xE22AA6u, 0xB4F3D2u, 0x12A8620u,
    0x12AA24Fu, 0x12A5CB0u, 0x1B55180u, 0x1B55120u,
    0xBDA5C1u, 0xBDA678u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xD4u, 0x8Eu, 0xE3u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0x90u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0x90u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0xC0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0xF0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27700264 = {
    0x10A49ECu, 0x12B07B0u, 0x10A48CBu, 0xC18610u,
    0x12A31A0u, 0x12A32B0u, 0x14642F0u,
    0x12B40BBu, 0xC147F6u, 0x129EE70u,
    0x2056880u, 0x20547E0u, 0x20547E1u, 0x20547E2u, 0x20547E4u,
    0x20547F8u, 0x2054800u, 0x2054820u, 0x2056830u, 0x2056850u, 0x2056898u,
    0xE0F4CDu, 0xB9E648u, 0x12AFC20u,
    0x12B13BBu, 0x12ADEC0u, 0x1B24CE0u, 0x1B24C80u,
    0xC13FDCu, 0xC14040u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xD4u, 0x36u, 0xDBu, 0x00u, 0x00u},
    {
        0x48u, 0x8Bu, 0xB3u, 0xC0u, 0x07u, 0x00u, 0x00u,
        0x4Cu, 0x8Bu, 0x9Bu, 0xC0u, 0x04u, 0x00u, 0x00u,
        0x4Cu, 0x8Bu, 0x93u, 0xF0u, 0x04u, 0x00u, 0x00u,
        0x4Cu, 0x8Bu, 0xABu, 0x20u, 0x05u, 0x00u, 0x00u,
        0x4Cu, 0x8Du, 0x44u, 0x15u,
    },
};

constexpr GrainGpuProfile kGrainGpu27634278 = {
    0x11682E5u, 0x1388920u, 0x11681BEu, 0xC7B0C0u,
    0x137B320u, 0x137B430u, 0x153EAB0u,
    0x138C1CBu, 0xC7D614u, 0x1376250u,
    0x21F55E0u, 0x21F3540u, 0x21F3541u, 0x21F3542u, 0x21F3544u,
    0x21F3558u, 0x21F3560u, 0x21F3580u, 0x21F5590u, 0x21F55B0u, 0x21F55F8u,
    0xE93486u, 0xC03A8Eu, 0x1387D60u,
    0x13894FBu, 0x1385610u, 0x1C974D0u, 0x1C97470u,
    0xC7C7B7u, 0xC7C878u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xB4u, 0xA2u, 0xE7u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xAFu, 0xD8u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xD8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0x08u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x38u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27601761 = {
    0x114496Du, 0x13668E0u, 0x1144853u, 0xC79880u,
    0x13592E0u, 0x13593F0u, 0x151CA70u,
    0x136A18Bu, 0xC7BDD4u, 0x1354210u,
    0x21CD060u, 0x21CAFC0u, 0x21CAFC1u, 0x21CAFC2u, 0x21CAFC4u,
    0x21CAFD8u, 0x21CAFE0u, 0x21CB000u, 0x21CD010u, 0x21CD030u, 0x21CD078u,
    0xEAD876u, 0xBFCD1Eu, 0x1365D20u,
    0x13674BBu, 0x13635D0u, 0x1C73E10u, 0x1C73DB0u,
    0xC7AF77u, 0xC7B038u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0x74u, 0x3Du, 0xE7u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xAFu, 0xD8u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xD8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0x08u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x38u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27535554 = {
    0x11B98A4u, 0x13D9820u, 0x11B9793u, 0xCDF100u,
    0x13CC220u, 0x13CC330u, 0x158F6F0u,
    0x13DD0CBu, 0xCE1654u, 0x13C73D0u,
    0x22AB2E0u, 0x22A9240u, 0x22A9241u, 0x22A9242u, 0x22A9244u,
    0x22A9258u, 0x22A9260u, 0x22A9280u, 0x22AB290u, 0x22AB2B0u, 0x22AB2F8u,
    0xF22356u, 0xC5B20Eu, 0x13D8C60u,
    0x13DA3FBu, 0x13D6510u, 0x1CFA9F0u, 0x1CFA990u,
    0xCE07F7u, 0xCE08B8u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xB4u, 0xF0u, 0xEDu, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xAFu, 0xD8u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xD8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0x08u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x38u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27489676 = {
    0x1223BAEu, 0x1436570u, 0x12231CDu, 0xD0A230u,
    0x1427420u, 0x1427530u, 0x15EF570u,
    0x143A104u, 0xD0C5AFu, 0x14225F0u,
    0x22A72E0u, 0x22A5240u, 0x22A5241u, 0x22A5242u, 0x22A5244u,
    0x22A5258u, 0x22A5260u, 0x22A5280u, 0x22A7290u, 0x22A72B0u, 0x22A72F8u,
    0xF607E6u, 0xC7EF92u, 0x1435560u,
    0x143718Fu, 0x1432BF0u, 0x1CFCE40u, 0x1CFCDE0u,
    0xD0B8C1u, 0xD0B978u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xB4u, 0xFEu, 0xE7u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0xD0u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xD0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0x00u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x30u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27427751 = {
    0x120E2EEu, 0x1420930u, 0x120D92Du, 0xCFE730u,
    0x14117E0u, 0x14118F0u, 0x15D91B0u,
    0x14244C4u, 0xD00AAFu, 0x140C9B0u,
    0x228F2E0u, 0x228D240u, 0x228D241u, 0x228D242u, 0x228D244u,
    0x228D258u, 0x228D260u, 0x228D280u, 0x228F290u, 0x228F2B0u, 0x228F2F8u,
    0xF508A6u, 0xC748D2u, 0x141F920u,
    0x142154Fu, 0x141CFB0u, 0x1CE5A00u, 0x1CE59A0u,
    0xCFFDC1u, 0xCFFE78u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xF4u, 0xDAu, 0xE7u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0xD0u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xD0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0x00u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x30u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27397682 = {
    0x11F4009u, 0x13FF030u, 0x11F360Du, 0xCEEDF0u,
    0x13EFEE0u, 0x13EFFF0u, 0x15B78B0u,
    0x1402BC4u, 0xCF116Fu, 0x13EB0B0u,
    0x22682A0u, 0x2266200u, 0x2266201u, 0x2266202u, 0x2266204u,
    0x2266218u, 0x2266220u, 0x2266240u, 0x2268250u, 0x2268270u, 0x22682B8u,
    0xF3FD66u, 0xC64F92u, 0x13FE020u,
    0x13FFC4Fu, 0x13FB6B0u, 0x1CC2B00u, 0x1CC2AA0u,
    0xCF0481u, 0xCF0538u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xB4u, 0x83u, 0xE7u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0xD0u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xD0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0x00u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x30u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27366926 = {
    0x1169F1Cu, 0x135E6F0u, 0x1169585u, 0xC86AF0u,
    0x134F5A0u, 0x134F6B0u, 0x1516570u,
    0x1362284u, 0xC88E2Fu, 0x134A770u,
    0x21A24E0u, 0x21A0440u, 0x21A0441u, 0x21A0442u, 0x21A0444u,
    0x21A0458u, 0x21A0460u, 0x21A0480u, 0x21A2490u, 0x21A24B0u, 0x21A24F8u,
    0xEC69D6u, 0xBFCD02u, 0x135D6E0u,
    0x135F30Fu, 0x135AD70u, 0x1C0E800u, 0x1C0E7A0u,
    0xC88141u, 0xC881F8u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0x34u, 0x2Fu, 0xE5u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0xA8u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xA8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0xD8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x08u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27314317 = {
    0x110DF37u, 0x12F74B0u, 0x110D569u, 0xC2AFB0u,
    0x12E8360u, 0x12E8470u, 0x14AF330u,
    0x12FB044u, 0xC2D2EFu, 0x12E3530u,
    0x212B3A0u, 0x2129300u, 0x2129301u, 0x2129302u, 0x2129304u,
    0x2129318u, 0x2129320u, 0x2129340u, 0x212B350u, 0x212B370u, 0x212B3B8u,
    0xE6A496u, 0xBA1192u, 0x12F64A0u,
    0x12F80CFu, 0x12F3B30u, 0x1BA5B40u, 0x1BA5AE0u,
    0xC2C601u, 0xC2C6B8u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0x34u, 0x30u, 0xE4u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0xA8u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0xA8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0xD8u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0x08u, 0x05u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27290801 = {
    0x10FF2B8u, 0x12E8BB0u, 0x10FE909u, 0xC13070u,
    0x12D9A60u, 0x12D9B70u, 0x14A0A30u,
    0x12EC744u, 0xC1536Fu, 0x12D4C30u,
    0x211A3A0u, 0x2118300u, 0x2118301u, 0x2118302u, 0x2118304u,
    0x2118318u, 0x2118320u, 0x2118340u, 0x211A350u, 0x211A370u, 0x211A3B8u,
    0xE5D526u, 0xB89352u, 0x12E7BA0u,
    0x12E97CFu, 0x12E5230u, 0x1B95D40u, 0x1B95CE0u,
    0xC14681u, 0xC14738u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0x34u, 0x09u, 0xE4u, 0x00u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0x90u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0x90u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0xC0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0xF0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27184849 = {
    0x1152FB8u, 0x1367CF0u, 0x11525EDu, 0xC55EB0u,
    0x13586E0u, 0x13587F0u, 0x1528130u,
    0x136B884u, 0xC581AFu, 0x1356270u,
    0x27A0100u, 0x279E060u, 0x279E061u, 0x279E062u, 0x279E064u,
    0x279E078u, 0x279E080u, 0x279E0A0u, 0x27A00B0u, 0x27A00D0u, 0x27A0118u,
    0xE948E6u, 0xBC8742u, 0x1366CE0u,
    0x136890Fu, 0x1364370u, 0x1B43C40u, 0x1B43BE0u,
    0xC574C1u, 0xC57578u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0x14u, 0x7Au, 0x44u, 0x01u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0x90u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0x90u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0xC0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0xF0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

constexpr GrainGpuProfile kGrainGpu27140130 = {
    0x10F4BEBu, 0x12F4CB0u, 0x10F420Au, 0xC0EF30u,
    0x12E56E0u, 0x12E57F0u, 0x14B4DC0u,
    0x12F879Au, 0xC1122Fu, 0x12E2FA0u,
    0x27148E0u, 0x2712840u, 0x2712841u, 0x2712842u, 0x2712844u,
    0x2712858u, 0x2712860u, 0x2712880u, 0x2714890u, 0x27148B0u, 0x27148F8u,
    0xE3EB26u, 0xB82B8Au, 0x12F3CA0u,
    0x12F58FAu, 0x12F1330u, 0x1ACC5C0u, 0x1ACC560u,
    0xC10541u, 0xC105F8u,
    {0x48u, 0x83u, 0xECu, 0x38u, 0x48u, 0x83u, 0x3Du, 0xF4u, 0xF1u, 0x42u, 0x01u, 0x00u},
    {
        0x49u, 0x8Bu, 0xBFu, 0x90u, 0x07u, 0x00u, 0x00u,
        0x49u, 0x8Bu, 0xB7u, 0x90u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0x9Fu, 0xC0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Bu, 0xAFu, 0xF0u, 0x04u, 0x00u, 0x00u,
        0x4Du, 0x8Du, 0x04u, 0x16u,
    },
};

const GrainGpuProfile* g_gpu_prof = &kGrainGpu27184849;

constexpr size_t kD3D12EndQueryVtblIndex = 0x1A8u / sizeof(void*);
constexpr uint32_t kD3D12QueryTypeTimestamp = 2u;
constexpr uint64_t kTsRingCapacity = 0x4000ull;
constexpr uint32_t kTsSlotMask = 0x3FFFu;

// GrainSystem struct offsets (verified identical on builds 27184849 & 27140130).
constexpr size_t kGsInFlightFence = 0x228u;
constexpr size_t kGsBytesDl = 0x238u;
constexpr size_t kGsFreeStackBegin = 0x2F8u;
constexpr size_t kGsFreeStackEnd = 0x300u;
constexpr size_t kGsPendingBondedBegin = 0x328u;
constexpr size_t kGsPendingBondedEnd = 0x330u;
constexpr size_t kGsMemberMapBegin = 0x388u;
constexpr size_t kGsMemberMapEnd = 0x390u;
constexpr size_t kGsBondMapBegin = 0x448u;
constexpr size_t kGsBondMapEnd = 0x450u;
constexpr size_t kGsPendingRemBegin = 0x498u;
constexpr size_t kGsPendingRemEnd = 0x4A0u;
constexpr size_t kGsCpuGrainsBegin = 0x4C8u;
constexpr size_t kGsCpuGrainsEnd = 0x4D0u;
constexpr size_t kGsHighWaterMark = 0xC60u;
constexpr size_t kGsMirrorEnabled = 0xC65u;
constexpr size_t kGsHighWaterMark27700264 = 0xCA8u;
constexpr size_t kGsMirrorEnabled27700264 = 0xCADu;

constexpr size_t kGsHullsBegin = 0x4F8u;
constexpr size_t kGsHullsEnd = 0x500u;
constexpr size_t kGsHullMeshesBegin = 0x578u;
constexpr size_t kGsHullMeshesEnd = 0x580u;
constexpr size_t kGsHullPlanesVec = 0x590u;
constexpr size_t kGsHullRefsVec = 0x5A8u;
constexpr size_t kGsHullFullLogged = 0x5C0u;

constexpr size_t kHullPlanesPreReserveBytes = kMaxHullPlanes * kHullPlaneBytes;
constexpr size_t kHullRefsMinReserveCount = 256u;

// Ground flag-pack pointer offsets are stored per build in GroundLayout
// (flag_base/flag_b/flag_c/flag_d) because 27601761 shifted them +0x08 relative to blocks.

struct StdVecRaw {
    uint8_t* begin;
    uint8_t* end;
    uint8_t* cap;
};

using GrainTickFn = void (DT_WIN_ABI*)(void* gs, float dt);
using GroundDispatchFn = void (DT_WIN_ABI*)(void* ground, uint32_t step_soil);
using SubmitWithFenceFn = void* (DT_WIN_ABI*)(void* gpu_ctx, void* cmd);
using GpuTsEndFn = void (DT_WIN_ABI*)(void* cmd);
using GetD3D12CmdListFn = void* (DT_WIN_ABI*)(void* cmd);
using D3D12EndQueryFn = void (DT_WIN_ABI*)(void* cmd_list, void* heap, uint32_t query_type, uint32_t slot);
using GrainWaitReadbackFn = void (DT_WIN_ABI*)(void* gs);
using GrainHullDedupFn = void (DT_WIN_ABI*)(void* gs, int32_t base_plane_offset);
using GameNewFn = void* (DT_WIN_ABI*)(size_t bytes);
using GameDeleteSizedFn = void (DT_WIN_ABI*)(void* ptr, size_t bytes);

GrainTickFn g_orig_grain_tick = nullptr;
GroundDispatchFn g_orig_ground_dispatch = nullptr;
SubmitWithFenceFn g_orig_submit_grain = nullptr;
SubmitWithFenceFn g_orig_submit_ground = nullptr;
GpuTsEndFn g_stock_gpu_ts_end = nullptr;
GetD3D12CmdListFn g_get_d3d12_cmd_list = nullptr;

GrainWaitReadbackFn g_orig_wait_readback_a = nullptr;
GrainWaitReadbackFn g_orig_wait_readback_b = nullptr;

GrainHullDedupFn g_orig_grain_hull_dedup = nullptr;
GameNewFn g_game_new = nullptr;
GameDeleteSizedFn g_game_delete_sized = nullptr;

TsCoalesceState g_ts_state{};
HullPlaneSpan g_hull_seen_scratch[kMaxHullPlanes]{};
bool g_ground_pack_use_avx2 = false;

// ============================================================================
// 1. GPU Timestamp Scope Coalescing Hooks
// ============================================================================

void call_stock_gpu_ts_end(void* cmd) {
    if (g_stock_gpu_ts_end)
        g_stock_gpu_ts_end(cmd);
}

// Clean reimplementation of stock gpu_ts_begin so hook_jump at gpu_ts_begin
// never relocates the RIP-relative prologue instruction.
uint32_t call_stock_gpu_ts_begin(void* cmd, uint8_t bucket) {
    const GrainGpuProfile& p = *g_gpu_prof;
    if (*reinterpret_cast<const uint64_t*>(game_va(p.ts_enabled_ptr)) == 0ull)
        return 0u;

    auto* const in_scope = reinterpret_cast<uint8_t*>(game_va(p.ts_in_scope));
    if (*in_scope != 0u)
        return 0u;

    auto* const overflow = reinterpret_cast<uint8_t*>(game_va(p.ts_overflow));
    if (*overflow != 0u)
        return 0u;

    if (*reinterpret_cast<const uint8_t*>(game_va(p.ts_disabled)) != 0u)
        return 0u;

    const uintptr_t head = *reinterpret_cast<const uintptr_t*>(game_va(p.ts_queue_head));
    const uintptr_t tail = *reinterpret_cast<const uintptr_t*>(game_va(p.ts_queue_tail));
    const uint64_t base_idx =
        (head != tail) ? *reinterpret_cast<const uint64_t*>(head + 8u)
                       : *reinterpret_cast<const uint64_t*>(game_va(p.ts_read_idx));

    auto* const write_idx_ptr = reinterpret_cast<uint64_t*>(game_va(p.ts_write_idx));
    const uint64_t write_idx = *write_idx_ptr;
    if ((write_idx + 2ull) - base_idx > kTsRingCapacity) {
        *overflow = 1u;
        return 0u;
    }

    void* const cmd_list = g_get_d3d12_cmd_list(cmd);
    if (!cmd_list)
        return 0u;

    const uint32_t slot = static_cast<uint32_t>(write_idx) & kTsSlotMask;
    *reinterpret_cast<uint32_t*>(game_va(p.ts_cur_slot)) = slot;
    reinterpret_cast<uint8_t*>(game_va(p.ts_bucket_table))[slot >> 1u] = bucket;

    void* const query_heap = *reinterpret_cast<void* const*>(game_va(p.ts_query_heap));
    auto* const vtbl = *reinterpret_cast<void* const* const*>(cmd_list);
    const auto end_query = reinterpret_cast<D3D12EndQueryFn>(vtbl[kD3D12EndQueryVtblIndex]);
    end_query(cmd_list, query_heap, kD3D12QueryTypeTimestamp, slot);

    *write_idx_ptr = write_idx + 2ull;
    *in_scope = 1u;
    return 1u;
}

uint32_t DT_WIN_ABI hook_gpu_ts_begin(void* cmd, uint8_t bucket) {
    return ts_coalesce_begin(
        g_ts_state,
        cmd,
        bucket,
        call_stock_gpu_ts_begin,
        call_stock_gpu_ts_end
    );
}

void DT_WIN_ABI hook_grain_tick(void* gs, float dt) {
    const TsScopeToken tok = ts_coalesce_enter(g_ts_state, kTsBucketGrain, call_stock_gpu_ts_end);
    g_orig_grain_tick(gs, dt);
    ts_coalesce_leave(g_ts_state, tok, call_stock_gpu_ts_end);
}

void DT_WIN_ABI hook_ground_dispatch(void* ground, uint32_t step_soil) {
    const TsScopeToken tok = ts_coalesce_enter(g_ts_state, kTsBucketGround, call_stock_gpu_ts_end);
    g_orig_ground_dispatch(ground, step_soil);
    ts_coalesce_leave(g_ts_state, tok, call_stock_gpu_ts_end);
}

void* DT_WIN_ABI hook_submit_grain(void* gpu_ctx, void* cmd) {
    ts_coalesce_on_submit(g_ts_state, cmd, call_stock_gpu_ts_end);
    return g_orig_submit_grain(gpu_ctx, cmd);
}

void* DT_WIN_ABI hook_submit_ground(void* gpu_ctx, void* cmd) {
    ts_coalesce_on_submit(g_ts_state, cmd, call_stock_gpu_ts_end);
    return g_orig_submit_ground(gpu_ctx, cmd);
}

// ============================================================================
// 2. Grain High-Water Tail-Shrink + Descending Free-Stack Hooks
// ============================================================================

void run_grain_wait_readback_with_shrink(void* gs, GrainWaitReadbackFn orig) {
    auto* const base = static_cast<uint8_t*>(gs);
    const bool had_in_flight =
        (base != nullptr) && (*reinterpret_cast<const uint64_t*>(base + kGsInFlightFence) != 0ull);
    orig(gs);
    if (!had_in_flight)
        return;
    if (*reinterpret_cast<const uint64_t*>(base + kGsInFlightFence) != 0ull)
        return;

    auto* const free_begin = *reinterpret_cast<uint32_t**>(base + kGsFreeStackBegin);
    auto* const free_end = *reinterpret_cast<uint32_t**>(base + kGsFreeStackEnd);
    auto* const cpu_begin = *reinterpret_cast<uint8_t**>(base + kGsCpuGrainsBegin);
    auto* const cpu_end = *reinterpret_cast<uint8_t**>(base + kGsCpuGrainsEnd);
    const auto* const rem_begin = *reinterpret_cast<const GrainPendingRemoval* const*>(base + kGsPendingRemBegin);
    const auto* const rem_end = *reinterpret_cast<const GrainPendingRemoval* const*>(base + kGsPendingRemEnd);
    const uintptr_t bonded_begin = *reinterpret_cast<const uintptr_t*>(base + kGsPendingBondedBegin);
    const uintptr_t bonded_end = *reinterpret_cast<const uintptr_t*>(base + kGsPendingBondedEnd);
    const auto* const bond_begin = *reinterpret_cast<const uint32_t* const*>(base + kGsBondMapBegin);
    const auto* const bond_end = *reinterpret_cast<const uint32_t* const*>(base + kGsBondMapEnd);
    const auto* const member_begin = *reinterpret_cast<const uint32_t* const*>(base + kGsMemberMapBegin);
    const auto* const member_end = *reinterpret_cast<const uint32_t* const*>(base + kGsMemberMapEnd);

    GrainTailShrinkView view{};
    view.free_stack = free_begin;
    view.free_len = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(free_end))
        : ((free_begin && free_end >= free_begin) ? static_cast<size_t>(free_end - free_begin) : 0u);
    const size_t hwm_off = (g_core_ctx.build == GameBuild::Build27700264)
        ? kGsHighWaterMark27700264 : kGsHighWaterMark;
    const size_t mirror_off = (g_core_ctx.build == GameBuild::Build27700264)
        ? kGsMirrorEnabled27700264 : kGsMirrorEnabled;
    view.hwm = *reinterpret_cast<const uint32_t*>(base + hwm_off);
    view.mirror_enabled = (*reinterpret_cast<const uint8_t*>(base + mirror_off) != 0u);
    view.bytes_dl = *reinterpret_cast<const uint32_t*>(base + kGsBytesDl);
    view.cpu_grains = cpu_begin;
    view.cpu_grains_count = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(cpu_end))
        : ((cpu_begin && cpu_end >= cpu_begin) ? static_cast<size_t>(cpu_end - cpu_begin) / kGrainRecordStride : 0u);
    view.pending_removals = rem_begin;
    view.pending_removal_count = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(rem_end))
        : ((rem_begin && rem_end >= rem_begin) ? static_cast<size_t>(rem_end - rem_begin) : 0u);
    view.pending_bonded_empty = g_core_ctx.vec_size_abi ? (bonded_end == 0u) : (bonded_begin == bonded_end);
    view.bond_map = bond_begin;
    view.bond_map_len = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(bond_end))
        : ((bond_begin && bond_end >= bond_begin) ? static_cast<size_t>(bond_end - bond_begin) : 0u);
    view.member_map = member_begin;
    view.member_map_len = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(member_end))
        : ((member_begin && member_end >= member_begin) ? static_cast<size_t>(member_end - member_begin) : 0u);

    const GrainTailShrinkResult res = grain_maintain_and_tail_shrink(view);
    if (res.new_hwm < res.old_hwm) {
        *reinterpret_cast<uint32_t*>(base + hwm_off) = res.new_hwm;
        if (cpu_begin && view.cpu_grains_count > res.new_hwm) {
            if (g_core_ctx.vec_size_abi) {
                *reinterpret_cast<size_t*>(base + kGsCpuGrainsEnd) = static_cast<size_t>(res.new_hwm);
            } else {
                *reinterpret_cast<uint8_t**>(base + kGsCpuGrainsEnd) =
                    cpu_begin + static_cast<size_t>(res.new_hwm) * kGrainRecordStride;
            }
        }
    }
}

void DT_WIN_ABI hook_grain_wait_readback_a(void* gs) {
    run_grain_wait_readback_with_shrink(gs, g_orig_wait_readback_a);
}

void DT_WIN_ABI hook_grain_wait_readback_b(void* gs) {
    run_grain_wait_readback_with_shrink(gs, g_orig_wait_readback_b);
}

// ============================================================================
// 3. Scratch-Pooled Grain Hull-Plane Deduplication Hook
// ============================================================================

bool reserve_vector_discard(StdVecRaw& vec, size_t min_bytes, size_t elem_size) {
    if (g_core_ctx.vec_size_abi) {
        const size_t min_elems = (min_bytes + elem_size - 1u) / elem_size;
        const size_t cur_cap_elems = static_cast<size_t>(reinterpret_cast<uintptr_t>(vec.cap));
        if (cur_cap_elems >= min_elems) {
            vec.end = nullptr;
            return true;
        }
        const size_t alloc_bytes = min_elems * elem_size;
        auto* const fresh = static_cast<uint8_t*>(g_game_new(alloc_bytes));
        if (!fresh)
            return false;
        uint8_t* const old_begin = vec.begin;
        vec.begin = fresh;
        vec.end = nullptr;
        vec.cap = reinterpret_cast<uint8_t*>(min_elems);
        if (old_begin)
            g_game_delete_sized(old_begin, cur_cap_elems * elem_size);
        return true;
    }
    const size_t cur_cap = (vec.begin && vec.cap >= vec.begin)
        ? static_cast<size_t>(vec.cap - vec.begin)
        : 0u;
    if (cur_cap >= min_bytes) {
        vec.end = vec.begin;
        return true;
    }
    auto* const fresh = static_cast<uint8_t*>(g_game_new(min_bytes));
    if (!fresh)
        return false;
    uint8_t* const old_begin = vec.begin;
    vec.begin = fresh;
    vec.end = fresh;
    vec.cap = fresh + min_bytes;
    if (old_begin)
        g_game_delete_sized(old_begin, cur_cap);
    return true;
}

void DT_WIN_ABI hook_grain_hull_dedup(void* gs, int32_t base_plane_offset) {
    auto* const base = static_cast<uint8_t*>(gs);
    auto& planes_vec = *reinterpret_cast<StdVecRaw*>(base + kGsHullPlanesVec);
    auto& refs_vec = *reinterpret_cast<StdVecRaw*>(base + kGsHullRefsVec);

    const auto* const hulls_begin = *reinterpret_cast<const uint8_t* const*>(base + kGsHullsBegin);
    const auto* const hulls_end = *reinterpret_cast<const uint8_t* const*>(base + kGsHullsEnd);
    const size_t hull_count = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(hulls_end))
        : ((hulls_begin && hulls_end >= hulls_begin)
            ? static_cast<size_t>(hulls_end - hulls_begin) / kGrainHullStride
            : 0u);

    const auto* const meshes_begin = *reinterpret_cast<const uint8_t* const*>(base + kGsHullMeshesBegin);
    const auto* const meshes_end = *reinterpret_cast<const uint8_t* const*>(base + kGsHullMeshesEnd);
    const size_t mesh_count = g_core_ctx.vec_size_abi
        ? static_cast<size_t>(reinterpret_cast<uintptr_t>(meshes_end))
        : ((meshes_begin && meshes_end >= meshes_begin)
            ? (static_cast<size_t>(meshes_end - meshes_begin) >> 4u)
            : 0u);

    // Pre-reserve plane table to its 4096-plane ceiling once so neither path ever
    // performs intermediate growth reallocations.
    if (!reserve_vector_discard(planes_vec, kHullPlanesPreReserveBytes, kHullPlaneBytes)) {
        g_orig_grain_hull_dedup(gs, base_plane_offset);
        return;
    }

    if (mesh_count > kMaxHullPlanes) {
        g_orig_grain_hull_dedup(gs, base_plane_offset);
        return;
    }

    const size_t ref_bytes = hull_count * sizeof(HullPlaneSpan);
    if (hull_count > 0u) {
        const size_t reserve_count =
            (hull_count > kHullRefsMinReserveCount) ? hull_count : kHullRefsMinReserveCount;
        if (!reserve_vector_discard(refs_vec, reserve_count * sizeof(HullPlaneSpan), sizeof(HullPlaneSpan))) {
            g_orig_grain_hull_dedup(gs, base_plane_offset);
            return;
        }
        refs_vec.end = g_core_ctx.vec_size_abi
            ? reinterpret_cast<uint8_t*>(hull_count)
            : (refs_vec.begin + ref_bytes);
    } else {
        refs_vec.end = g_core_ctx.vec_size_abi ? nullptr : refs_vec.begin;
        return;
    }

    auto* const refs_ptr = reinterpret_cast<HullPlaneSpan*>(refs_vec.begin);
    const HullDedupResult res = grain_dedup_hull_planes_into(
        hulls_begin,
        hull_count,
        mesh_count,
        base_plane_offset,
        g_hull_seen_scratch,
        planes_vec.begin,
        refs_ptr,
        [meshes_begin](size_t mesh_idx) -> HullMeshPlaneView {
            const auto* const pv =
                *reinterpret_cast<const StdVecRaw* const*>(meshes_begin + mesh_idx * 16u);
            if (!pv)
                return {nullptr, nullptr};
            if (g_core_ctx.vec_size_abi) {
                const size_t count = static_cast<size_t>(reinterpret_cast<uintptr_t>(pv->end));
                return {pv->begin, pv->begin + count * kHullPlaneBytes};
            }
            return {pv->begin, pv->end};
        }
    );

    if (res.overflowed && *reinterpret_cast<const uint8_t*>(base + kGsHullFullLogged) == 0u) {
        // Delegate on first-ever table overflow so stock emits its one-time diagnostic.
        g_orig_grain_hull_dedup(gs, base_plane_offset);
        return;
    }

    planes_vec.end = g_core_ctx.vec_size_abi
        ? reinterpret_cast<uint8_t*>(res.plane_count)
        : (planes_vec.begin + res.plane_count * kHullPlaneBytes);
}

} // namespace

// ============================================================================
// 4. Branchless AVX2 / Scalar Ground Flag Packing Trampoline
// ============================================================================

extern "C" __attribute__((used)) void* dt_ground_flag_pack_continue = nullptr;

extern "C" __attribute__((used)) void DT_WIN_ABI dt_ground_flag_pack_dispatch(
    const void* ground,
    uint8_t* dst,
    uint32_t count
) {
    if (!ground || !dst || count == 0u)
        return;
    const auto* const g = static_cast<const uint8_t*>(ground);
    const auto& gl = g_core_ctx.ground;
    const auto* const src_base = *reinterpret_cast<const uint8_t* const*>(g + gl.flag_base);
    const auto* const flag_b = *reinterpret_cast<const uint8_t* const*>(g + gl.flag_b);
    const auto* const flag_c = *reinterpret_cast<const uint8_t* const*>(g + gl.flag_c);
    const auto* const flag_d = *reinterpret_cast<const uint8_t* const*>(g + gl.flag_d);
    if (g_ground_pack_use_avx2) {
        pack_ground_flags_avx2(dst, src_base, flag_b, flag_c, flag_d, static_cast<size_t>(count));
    } else {
        pack_ground_flags_scalar(dst, src_base, flag_b, flag_c, flag_d, static_cast<size_t>(count));
    }
}

// Entered via hook_jump at kRvaGroundFlagPackSite (0xC10541):
//   rsp is 16-byte aligned (matching adjacent Win64 call sites in caller).
//   Live inputs: r15 = ground*, r14 = staging_base, rdx = zero-extended dst_offset, r9d = count.
//   Win64 callee preserves rbx/rbp/rdi/rsi/r12-r15 and xmm6-xmm15; 0xC105F8 immediately calls memcpy.
extern "C" void dt_ground_flag_pack_trampoline();
__asm__(
    ".text\n"
    ".globl dt_ground_flag_pack_trampoline\n"
    ".def dt_ground_flag_pack_trampoline; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_ground_flag_pack_trampoline\n"
    "dt_ground_flag_pack_trampoline:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movq %r15, %rcx\n"
    "  leaq (%r14, %rdx, 1), %rdx\n"
    "  movl %r9d, %r8d\n"
    "  call dt_ground_flag_pack_dispatch\n"
    "  addq $0x20, %rsp\n"
    "  jmpq *dt_ground_flag_pack_continue(%rip)\n"
    ".seh_endproc\n"
);

extern "C" void dt_ground_flag_pack_trampoline_27700264();
__asm__(
    ".text\n"
    ".globl dt_ground_flag_pack_trampoline_27700264\n"
    ".def dt_ground_flag_pack_trampoline_27700264; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_ground_flag_pack_trampoline_27700264\n"
    "dt_ground_flag_pack_trampoline_27700264:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movq %rbx, %rcx\n"
    "  leaq (%rbp, %rdx, 1), %rdx\n"
    "  movl %r9d, %r8d\n"
    "  call dt_ground_flag_pack_dispatch\n"
    "  addq $0x20, %rsp\n"
    "  jmpq *dt_ground_flag_pack_continue(%rip)\n"
    ".seh_endproc\n"
);

// ============================================================================
// Module Initialization Entry Point
// ============================================================================

uint32_t init_grain_gpu_opt(const DtHostApi* api, const CpuFeatures& cpu) {
    if (!api || !api->hook_call || !api->hook_jump)
        return DT_MOD_ERR_INVALID_ARG;

    switch (g_core_ctx.build) {
        case GameBuild::Build27700264: g_gpu_prof = &kGrainGpu27700264; break;
        case GameBuild::Build27634278: g_gpu_prof = &kGrainGpu27634278; break;
        case GameBuild::Build27601761: g_gpu_prof = &kGrainGpu27601761; break;
        case GameBuild::Build27535554: g_gpu_prof = &kGrainGpu27535554; break;
        case GameBuild::Build27489676: g_gpu_prof = &kGrainGpu27489676; break;
        case GameBuild::Build27427751: g_gpu_prof = &kGrainGpu27427751; break;
        case GameBuild::Build27397682: g_gpu_prof = &kGrainGpu27397682; break;
        case GameBuild::Build27366926: g_gpu_prof = &kGrainGpu27366926; break;
        case GameBuild::Build27314317: g_gpu_prof = &kGrainGpu27314317; break;
        case GameBuild::Build27290801: g_gpu_prof = &kGrainGpu27290801; break;
        case GameBuild::Build27267753: g_gpu_prof = &kGrainGpu27267753; break;
        case GameBuild::Build27184849: g_gpu_prof = &kGrainGpu27184849; break;
        case GameBuild::Build27140130: g_gpu_prof = &kGrainGpu27140130; break;
    }
    const GrainGpuProfile& p = *g_gpu_prof;

    g_stock_gpu_ts_end = reinterpret_cast<GpuTsEndFn>(game_va(p.gpu_ts_end));
    g_get_d3d12_cmd_list = reinterpret_cast<GetD3D12CmdListFn>(game_va(p.get_d3d12_cmd_list));
    g_game_new = reinterpret_cast<GameNewFn>(game_va(p.operator_new));
    g_game_delete_sized = reinterpret_cast<GameDeleteSizedFn>(game_va(p.operator_delete_sized));
    g_ground_pack_use_avx2 = cpu.has_avx2;
    dt_ground_flag_pack_continue = reinterpret_cast<void*>(game_va(p.ground_flag_pack_continue));

    uint32_t rc = DT_MOD_OK;

    // 1. Per-command-buffer GPU timestamp scope coalescing.
    rc = api->hook_call(
        p.call_submit_grain,
        p.submit_with_fence,
        reinterpret_cast<void*>(&hook_submit_grain),
        reinterpret_cast<void**>(&g_orig_submit_grain)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook grain submit_with_fence.");
        return rc;
    }

    rc = api->hook_call(
        p.call_submit_ground,
        p.submit_with_fence,
        reinterpret_cast<void*>(&hook_submit_ground),
        reinterpret_cast<void**>(&g_orig_submit_ground)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook ground submit_with_fence.");
        return rc;
    }

    rc = api->hook_call(
        p.call_grain_tick,
        p.grain_tick,
        reinterpret_cast<void*>(&hook_grain_tick),
        reinterpret_cast<void**>(&g_orig_grain_tick)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook grain_tick.");
        return rc;
    }

    rc = api->hook_call(
        p.call_ground_dispatch,
        p.ground_dispatch,
        reinterpret_cast<void*>(&hook_ground_dispatch),
        reinterpret_cast<void**>(&g_orig_ground_dispatch)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook ground_dispatch.");
        return rc;
    }

    rc = api->hook_jump(
        p.gpu_ts_begin,
        p.exp_gpu_ts_begin,
        sizeof(p.exp_gpu_ts_begin),
        reinterpret_cast<void*>(&hook_gpu_ts_begin),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook gpu_ts_begin.");
        return rc;
    }

    // 2. Grain high-water tail-shrink + descending free-stack maintenance.
    rc = api->hook_call(
        p.call_wait_readback_a,
        p.wait_readback,
        reinterpret_cast<void*>(&hook_grain_wait_readback_a),
        reinterpret_cast<void**>(&g_orig_wait_readback_a)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook grain_wait_readback site A.");
        return rc;
    }

    rc = api->hook_call(
        p.call_wait_readback_b,
        p.wait_readback,
        reinterpret_cast<void*>(&hook_grain_wait_readback_b),
        reinterpret_cast<void**>(&g_orig_wait_readback_b)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook grain_wait_readback site B.");
        return rc;
    }

    // 3. Scratch-pooled grain hull-plane deduplication.
    rc = api->hook_call(
        p.call_grain_hull_dedup,
        p.grain_hull_dedup,
        reinterpret_cast<void*>(&hook_grain_hull_dedup),
        reinterpret_cast<void**>(&g_orig_grain_hull_dedup)
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook grain hull-plane dedup.");
        return rc;
    }

    // 4. Branchless AVX2 / scalar ground flag packing.
    const bool ground_pack_rbx_rbp = (g_core_ctx.build == GameBuild::Build27700264);
    rc = api->hook_jump(
        p.ground_flag_pack_site,
        p.exp_ground_flag_pack, sizeof(p.exp_ground_flag_pack),
        reinterpret_cast<void*>(ground_pack_rbx_rbp
            ? &dt_ground_flag_pack_trampoline_27700264
            : &dt_ground_flag_pack_trampoline),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("grain_gpu_opt: failed to hook ground flag pack loop.");
        return rc;
    }

    if (g_core_ctx.verbose) {
        core_log(
            g_ground_pack_use_avx2
                ? "grain_gpu_opt: installed 9 hooks (ts coalesce, grain tail-shrink, hull scratch dedup, AVX2 ground flag pack)."
                : "grain_gpu_opt: installed 9 hooks (ts coalesce, grain tail-shrink, hull scratch dedup, scalar ground flag pack)."
        );
    }
    return DT_MOD_OK;
}

} // namespace dt_core_opt
