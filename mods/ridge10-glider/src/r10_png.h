#pragma once
// Freestanding RFC-1950/1951 PNG -> RGBA8 decoder for embedded RIDGE 10 PBR textures.
// Pure C++20, zero CRT/STL, bounded stack usage (< 512 B per frame), 9-bit Huffman fast table.

#include <stddef.h>
#include <stdint.h>

namespace r10_png {

struct PngImageInfo {
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint8_t bit_depth = 0u;
    uint8_t color_type = 0u;
    uint8_t bpp = 0u;
};

static constexpr uint32_t kFastHuffBits = 9u;
static constexpr uint32_t kFastHuffSize = 1u << kFastHuffBits;
static constexpr uint32_t kFastHuffMask = kFastHuffSize - 1u;

struct PngDecoderScratch {
    uint16_t lit_cnt[16];
    uint16_t lit_sym[288];
    uint16_t lit_fast[kFastHuffSize];
    uint16_t dist_cnt[16];
    uint16_t dist_sym[32];
    uint16_t dist_fast[kFastHuffSize];
    uint16_t cl_cnt[16];
    uint16_t cl_sym[19];
    uint8_t lengths[288 + 32];
};

namespace detail {

inline uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24u)
         | (static_cast<uint32_t>(p[1]) << 16u)
         | (static_cast<uint32_t>(p[2]) << 8u)
         |  static_cast<uint32_t>(p[3]);
}

inline bool tag_eq(const uint8_t* p, const char t[4]) {
    return p[0] == static_cast<uint8_t>(t[0]) && p[1] == static_cast<uint8_t>(t[1])
        && p[2] == static_cast<uint8_t>(t[2]) && p[3] == static_cast<uint8_t>(t[3]);
}

inline uint32_t bitrev_n(uint32_t code, uint32_t len) {
    uint32_t rev = 0u;
    for (uint32_t i = 0u; i < len; ++i) {
        rev = (rev << 1u) | (code & 1u);
        code >>= 1u;
    }
    return rev;
}

struct IdatBitStream {
    const uint8_t* file = nullptr;
    size_t file_len = 0u;
    size_t chunk_pos = 0u;
    size_t data_pos = 0u;
    size_t data_end = 0u;
    uint64_t bitbuf = 0ull;
    int32_t bitcnt = 0;
    bool eof = false;

    bool advance_idat() {
        while (chunk_pos + 12u <= file_len) {
            const uint32_t clen = read_be32(file + chunk_pos);
            const uint8_t* ctype = file + chunk_pos + 4u;
            const size_t payload = chunk_pos + 8u;
            if (payload + clen + 4u > file_len) { eof = true; return false; }
            chunk_pos = payload + clen + 4u;
            if (tag_eq(ctype, "IDAT")) {
                if (clen == 0u) continue;
                data_pos = payload;
                data_end = payload + clen;
                return true;
            }
            if (tag_eq(ctype, "IEND")) {
                eof = true;
                return false;
            }
        }
        eof = true;
        return false;
    }

    int32_t next_byte() {
        if (data_pos >= data_end) {
            if (!advance_idat()) return -1;
        }
        return static_cast<int32_t>(file[data_pos++]);
    }

    inline void refill_fast() {
        // Refill bit buffer opportunistically up to >= 32 bits (never fails on EOF).
        while (bitcnt <= 32) {
            if (data_pos + 4u <= data_end) {
                uint32_t word = 0u;
                __builtin_memcpy_inline(&word, file + data_pos, sizeof(word));
                bitbuf |= static_cast<uint64_t>(word) << static_cast<uint32_t>(bitcnt);
                bitcnt += 32;
                data_pos += 4u;
                return;
            }
            const int32_t b = next_byte();
            if (b < 0) return;
            bitbuf |= static_cast<uint64_t>(static_cast<uint32_t>(b)) << static_cast<uint32_t>(bitcnt);
            bitcnt += 8;
        }
    }

    inline int32_t bits(int32_t need) {
        if (bitcnt < need) {
            refill_fast();
            while (bitcnt < need) {
                const int32_t b = next_byte();
                if (b < 0) return -1;
                bitbuf |= static_cast<uint64_t>(static_cast<uint32_t>(b)) << static_cast<uint32_t>(bitcnt);
                bitcnt += 8;
            }
        }
        const int32_t val = static_cast<int32_t>(bitbuf & ((1ull << static_cast<uint32_t>(need)) - 1ull));
        bitbuf >>= static_cast<uint32_t>(need);
        bitcnt -= need;
        return val;
    }

    void align_byte() {
        const int32_t drop = bitcnt & 7;
        bitbuf >>= static_cast<uint32_t>(drop);
        bitcnt -= drop;
    }

    int32_t aligned_byte() {
        if (bitcnt >= 8) {
            const int32_t v = static_cast<int32_t>(bitbuf & 0xFFull);
            bitbuf >>= 8u;
            bitcnt -= 8;
            return v;
        }
        bitbuf = 0ull;
        bitcnt = 0;
        return next_byte();
    }
};

inline bool build_huff(const uint8_t* lens, uint32_t n, uint16_t* cnt, uint16_t* sym, uint16_t* fast_lut) {
    for (uint32_t i = 0u; i < 16u; ++i) cnt[i] = 0u;
    for (uint32_t i = 0u; i < n; ++i) {
        if (lens[i] > 15u) return false;
        cnt[lens[i]]++;
    }
    cnt[0] = 0u;
    uint16_t offs[16]{};
    uint32_t sum = 0u;
    for (uint32_t l = 1u; l < 16u; ++l) {
        offs[l] = static_cast<uint16_t>(sum);
        sum += cnt[l];
    }
    for (uint32_t i = 0u; i < n; ++i) {
        const uint8_t l = lens[i];
        if (l != 0u) sym[offs[l]++] = static_cast<uint16_t>(i);
    }

    if (fast_lut) {
        for (uint32_t i = 0u; i < kFastHuffSize; ++i) fast_lut[i] = 0u;
        uint32_t code = 0u;
        uint32_t idx = 0u;
        for (uint32_t l = 1u; l <= kFastHuffBits; ++l) {
            const uint32_t c = cnt[l];
            const uint32_t step = 1u << l;
            for (uint32_t k = 0u; k < c; ++k) {
                const uint32_t s = sym[idx++];
                const uint16_t entry = static_cast<uint16_t>((s << 4u) | l);
                const uint32_t rev = bitrev_n(code, l);
                for (uint32_t pos = rev; pos < kFastHuffSize; pos += step) {
                    fast_lut[pos] = entry;
                }
                ++code;
            }
            code <<= 1u;
        }
    }
    return true;
}

inline int32_t decode_huff_slow(IdatBitStream& bs, const uint16_t* cnt, const uint16_t* sym) {
    int32_t code = 0;
    int32_t first = 0;
    int32_t idx = 0;
    for (int32_t len = 1; len <= 15; ++len) {
        const int32_t b = bs.bits(1);
        if (b < 0) return -1;
        code |= b;
        const int32_t c = static_cast<int32_t>(cnt[len]);
        if (code - c < first) return static_cast<int32_t>(sym[idx + (code - first)]);
        idx += c;
        first = (first + c) << 1;
        code <<= 1;
    }
    return -1;
}

inline int32_t decode_huff_fast(IdatBitStream& bs, const uint16_t* cnt, const uint16_t* sym, const uint16_t* fast_lut) {
    if (bs.bitcnt < static_cast<int32_t>(kFastHuffBits)) {
        bs.refill_fast();
    }
    const uint16_t entry = fast_lut[bs.bitbuf & kFastHuffMask];
    if (entry != 0u) {
        const int32_t len = static_cast<int32_t>(entry & 0xFu);
        if (bs.bitcnt < len) return -1;
        bs.bitbuf >>= static_cast<uint32_t>(len);
        bs.bitcnt -= len;
        return static_cast<int32_t>(entry >> 4u);
    }
    return decode_huff_slow(bs, cnt, sym);
}

inline bool inflate_zlib(IdatBitStream& bs, uint8_t* out, size_t out_cap, size_t& out_written, PngDecoderScratch& sc) {
    const int32_t cmf = bs.next_byte();
    const int32_t flg = bs.next_byte();
    if (cmf < 0 || flg < 0) return false;
    if ((cmf & 0x0F) != 8) return false;
    if ((((cmf << 8) + flg) % 31) != 0) return false;
    if ((flg & 0x20) != 0) return false;

    static constexpr uint16_t kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr uint16_t kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static constexpr uint8_t kClOrder[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    out_written = 0u;
    int32_t bfinal = 0;
    do {
        bfinal = bs.bits(1);
        const int32_t btype = bs.bits(2);
        if (bfinal < 0 || btype < 0 || btype == 3) return false;

        if (btype == 0) {
            bs.align_byte();
            const int32_t l0 = bs.aligned_byte(), l1 = bs.aligned_byte();
            const int32_t n0 = bs.aligned_byte(), n1 = bs.aligned_byte();
            if (l0 < 0 || l1 < 0 || n0 < 0 || n1 < 0) return false;
            const uint16_t len = static_cast<uint16_t>(l0 | (l1 << 8));
            const uint16_t nlen = static_cast<uint16_t>(n0 | (n1 << 8));
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) return false;
            if (out_written + len > out_cap) return false;
            for (uint16_t i = 0u; i < len; ++i) {
                const int32_t b = bs.aligned_byte();
                if (b < 0) return false;
                out[out_written++] = static_cast<uint8_t>(b);
            }
            continue;
        }

        if (btype == 1) {
            for (uint32_t i = 0u; i < 144u; ++i) sc.lengths[i] = 8u;
            for (uint32_t i = 144u; i < 256u; ++i) sc.lengths[i] = 9u;
            for (uint32_t i = 256u; i < 280u; ++i) sc.lengths[i] = 7u;
            for (uint32_t i = 280u; i < 288u; ++i) sc.lengths[i] = 8u;
            for (uint32_t i = 0u; i < 32u; ++i) sc.lengths[288u + i] = 5u;
            if (!build_huff(sc.lengths, 288u, sc.lit_cnt, sc.lit_sym, sc.lit_fast)) return false;
            if (!build_huff(sc.lengths + 288u, 32u, sc.dist_cnt, sc.dist_sym, sc.dist_fast)) return false;
        } else {
            const int32_t hlit = bs.bits(5);
            const int32_t hdist = bs.bits(5);
            const int32_t hclen = bs.bits(4);
            if (hlit < 0 || hdist < 0 || hclen < 0) return false;
            const uint32_t nlit = static_cast<uint32_t>(hlit + 257);
            const uint32_t ndist = static_cast<uint32_t>(hdist + 1);
            const uint32_t ncl = static_cast<uint32_t>(hclen + 4);
            if (nlit > 286u || ndist > 30u || ncl > 19u) return false;

            uint8_t cl_lens[19]{};
            for (uint32_t i = 0u; i < ncl; ++i) {
                const int32_t v = bs.bits(3);
                if (v < 0) return false;
                cl_lens[kClOrder[i]] = static_cast<uint8_t>(v);
            }
            if (!build_huff(cl_lens, 19u, sc.cl_cnt, sc.cl_sym, nullptr)) return false;

            const uint32_t total = nlit + ndist;
            uint32_t idx = 0u;
            while (idx < total) {
                const int32_t s = decode_huff_slow(bs, sc.cl_cnt, sc.cl_sym);
                if (s < 0) return false;
                if (s < 16) {
                    sc.lengths[idx++] = static_cast<uint8_t>(s);
                } else {
                    uint8_t rep_val = 0u;
                    uint32_t rep_cnt = 0u;
                    if (s == 16) {
                        if (idx == 0u) return false;
                        const int32_t ex = bs.bits(2);
                        if (ex < 0) return false;
                        rep_val = sc.lengths[idx - 1u];
                        rep_cnt = static_cast<uint32_t>(3 + ex);
                    } else if (s == 17) {
                        const int32_t ex = bs.bits(3);
                        if (ex < 0) return false;
                        rep_cnt = static_cast<uint32_t>(3 + ex);
                    } else if (s == 18) {
                        const int32_t ex = bs.bits(7);
                        if (ex < 0) return false;
                        rep_cnt = static_cast<uint32_t>(11 + ex);
                    } else {
                        return false;
                    }
                    if (idx + rep_cnt > total) return false;
                    for (uint32_t r = 0u; r < rep_cnt; ++r) sc.lengths[idx++] = rep_val;
                }
            }
            if (!build_huff(sc.lengths, nlit, sc.lit_cnt, sc.lit_sym, sc.lit_fast)) return false;
            if (!build_huff(sc.lengths + nlit, ndist, sc.dist_cnt, sc.dist_sym, sc.dist_fast)) return false;
        }

        for (;;) {
            const int32_t sym = decode_huff_fast(bs, sc.lit_cnt, sc.lit_sym, sc.lit_fast);
            if (sym < 0) return false;
            if (sym < 256) {
                if (out_written >= out_cap) return false;
                out[out_written++] = static_cast<uint8_t>(sym);
            } else if (sym == 256) {
                break;
            } else {
                const uint32_t li = static_cast<uint32_t>(sym - 257);
                if (li >= 29u) return false;
                int32_t extra = 0;
                if (kLenExtra[li] != 0u) {
                    extra = bs.bits(kLenExtra[li]);
                    if (extra < 0) return false;
                }
                const uint32_t mlen = static_cast<uint32_t>(kLenBase[li]) + static_cast<uint32_t>(extra);

                const int32_t ds = decode_huff_fast(bs, sc.dist_cnt, sc.dist_sym, sc.dist_fast);
                if (ds < 0 || ds >= 30) return false;
                int32_t dex = 0;
                if (kDistExtra[ds] != 0u) {
                    dex = bs.bits(kDistExtra[ds]);
                    if (dex < 0) return false;
                }
                const size_t dist = static_cast<size_t>(kDistBase[ds]) + static_cast<size_t>(dex);
                if (dist == 0u || dist > out_written || out_written + mlen > out_cap) return false;
                uint8_t* dst = out + out_written;
                const uint8_t* src = dst - dist;
                if (dist == 1u) {
                    const uint8_t v = src[0];
                    for (uint32_t k = 0u; k < mlen; ++k) dst[k] = v;
                } else if (dist >= 8u) {
                    uint32_t k = 0u;
                    for (; k + 8u <= mlen; k += 8u) {
                        uint64_t w = 0ull;
                        __builtin_memcpy_inline(&w, src + k, sizeof(w));
                        __builtin_memcpy_inline(dst + k, &w, sizeof(w));
                    }
                    for (; k < mlen; ++k) dst[k] = src[k];
                } else {
                    for (uint32_t k = 0u; k < mlen; ++k) dst[k] = src[k];
                }
                out_written += mlen;
            }
        }
    } while (bfinal == 0);
    return true;
}

inline uint8_t paeth_predictor(uint8_t a, uint8_t b, uint8_t c) {
    const int32_t p = static_cast<int32_t>(a) + static_cast<int32_t>(b) - static_cast<int32_t>(c);
    int32_t pa = p - static_cast<int32_t>(a); if (pa < 0) pa = -pa;
    int32_t pb = p - static_cast<int32_t>(b); if (pb < 0) pb = -pb;
    int32_t pc = p - static_cast<int32_t>(c); if (pc < 0) pc = -pc;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

} // namespace detail

inline bool parse_header(const uint8_t* data, size_t len, PngImageInfo& out) {
    static constexpr uint8_t kSig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    if (!data || len < 33u) return false;
    for (int i = 0; i < 8; ++i) {
        if (data[i] != kSig[i]) return false;
    }
    const uint32_t ihdr_len = detail::read_be32(data + 8u);
    if (ihdr_len != 13u || !detail::tag_eq(data + 12u, "IHDR")) return false;
    const uint32_t w = detail::read_be32(data + 16u);
    const uint32_t h = detail::read_be32(data + 20u);
    const uint8_t bd = data[24u];
    const uint8_t ct = data[25u];
    const uint8_t comp = data[26u];
    const uint8_t filt = data[27u];
    const uint8_t interlace = data[28u];
    if (w == 0u || h == 0u || w > 2048u || h > 2048u) return false;
    if (bd != 8u || comp != 0u || filt != 0u || interlace != 0u) return false;
    uint8_t bpp = 0u;
    if (ct == 0u) bpp = 1u;
    else if (ct == 2u) bpp = 3u;
    else if (ct == 4u) bpp = 2u;
    else if (ct == 6u) bpp = 4u;
    else return false;
    out = {w, h, bd, ct, bpp};
    return true;
}

inline size_t raw_scanlines_bytes(const PngImageInfo& info) {
    return static_cast<size_t>(info.height) * (1u + static_cast<size_t>(info.width) * info.bpp);
}

inline bool decode_to_rgba8(
    const uint8_t* png_data, size_t png_len,
    const PngImageInfo& info,
    uint8_t* raw_scratch, size_t raw_scratch_cap,
    uint8_t* out_rgba, size_t out_rgba_cap,
    PngDecoderScratch& huff_scratch) {
    const size_t need_raw = raw_scanlines_bytes(info);
    const size_t need_rgba = static_cast<size_t>(info.width) * static_cast<size_t>(info.height) * 4u;
    if (!png_data || !raw_scratch || !out_rgba || raw_scratch_cap < need_raw || out_rgba_cap < need_rgba) {
        return false;
    }

    detail::IdatBitStream bs{};
    bs.file = png_data;
    bs.file_len = png_len;
    bs.chunk_pos = 8u;
    size_t inflated = 0u;
    if (!detail::inflate_zlib(bs, raw_scratch, need_raw, inflated, huff_scratch) || inflated != need_raw) {
        return false;
    }

    const size_t stride = static_cast<size_t>(info.width) * info.bpp;
    const uint8_t bpp = info.bpp;
    for (uint32_t y = 0u; y < info.height; ++y) {
        uint8_t* row = raw_scratch + static_cast<size_t>(y) * (stride + 1u);
        const uint8_t ftype = row[0];
        uint8_t* cur = row + 1u;
        const uint8_t* prev = (y > 0u) ? (raw_scratch + static_cast<size_t>(y - 1u) * (stride + 1u) + 1u) : nullptr;
        if (ftype == 1u) {
            for (size_t i = bpp; i < stride; ++i) cur[i] = static_cast<uint8_t>(cur[i] + cur[i - bpp]);
        } else if (ftype == 2u) {
            if (prev) {
                for (size_t i = 0u; i < stride; ++i) cur[i] = static_cast<uint8_t>(cur[i] + prev[i]);
            }
        } else if (ftype == 3u) {
            if (prev) {
                for (size_t i = 0u; i < bpp; ++i) cur[i] = static_cast<uint8_t>(cur[i] + (prev[i] >> 1u));
                for (size_t i = bpp; i < stride; ++i) {
                    cur[i] = static_cast<uint8_t>(cur[i] + ((static_cast<uint32_t>(cur[i - bpp]) + prev[i]) >> 1u));
                }
            } else {
                for (size_t i = bpp; i < stride; ++i) cur[i] = static_cast<uint8_t>(cur[i] + (cur[i - bpp] >> 1u));
            }
        } else if (ftype == 4u) {
            if (prev) {
                for (size_t i = 0u; i < bpp; ++i) cur[i] = static_cast<uint8_t>(cur[i] + prev[i]);
                for (size_t i = bpp; i < stride; ++i) {
                    cur[i] = static_cast<uint8_t>(cur[i] + detail::paeth_predictor(cur[i - bpp], prev[i], prev[i - bpp]));
                }
            } else {
                for (size_t i = bpp; i < stride; ++i) cur[i] = static_cast<uint8_t>(cur[i] + cur[i - bpp]);
            }
        } else if (ftype != 0u) {
            return false;
        }

        uint8_t* dst = out_rgba + static_cast<size_t>(y) * static_cast<size_t>(info.width) * 4u;
        if (info.color_type == 6u) {
            size_t i = 0u;
            for (; i + 8u <= stride; i += 8u) {
                uint64_t w = 0ull;
                __builtin_memcpy_inline(&w, cur + i, sizeof(w));
                __builtin_memcpy_inline(dst + i, &w, sizeof(w));
            }
            for (; i < stride; ++i) dst[i] = cur[i];
        } else if (info.color_type == 2u) {
            const uint8_t* s = cur;
            uint8_t* d = dst;
            for (uint32_t x = 0u; x < info.width; ++x) {
                const uint32_t px = static_cast<uint32_t>(s[0])
                                  | (static_cast<uint32_t>(s[1]) << 8u)
                                  | (static_cast<uint32_t>(s[2]) << 16u)
                                  | 0xFF000000u;
                __builtin_memcpy_inline(d, &px, sizeof(px));
                s += 3u;
                d += 4u;
            }
        } else if (info.color_type == 0u) {
            uint8_t* d = dst;
            for (uint32_t x = 0u; x < info.width; ++x) {
                const uint32_t g = cur[x];
                const uint32_t px = g | (g << 8u) | (g << 16u) | 0xFF000000u;
                __builtin_memcpy_inline(d, &px, sizeof(px));
                d += 4u;
            }
        } else {
            uint8_t* d = dst;
            for (uint32_t x = 0u; x < info.width; ++x) {
                const uint32_t g = cur[x * 2u + 0u];
                const uint32_t a = cur[x * 2u + 1u];
                const uint32_t px = g | (g << 8u) | (g << 16u) | (a << 24u);
                __builtin_memcpy_inline(d, &px, sizeof(px));
                d += 4u;
            }
        }
    }
    return true;
}

} // namespace r10_png
