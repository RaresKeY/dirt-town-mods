#pragma once
/* Dirt Town Vehicle Framework — Freestanding RFC-1950/1951 PNG Decoder (vf_png.h)
 *
 * Pure freestanding C++20 8-bit PNG -> RGBA8 decoder (zero CRT/STL, zero stack frames > 512 B):
 *   - Supports non-interlaced 8-bit Grayscale (0), RGB (2), Gray+Alpha (4), and RGBA (6)
 *   - Supports full zlib/DEFLATE: stored (0), fixed Huffman (1), and dynamic Huffman (2)
 *   - Supports all 5 PNG scanline filters (None, Sub, Up, Average, Paeth)
 *   - Used to load vanilla-matched custom vehicle preview cards (media/card.png) directly
 *     into SDL3 GPU textures for the Forward Station VEHICLES grid.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

struct PngImageInfo {
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint8_t bit_depth = 0u;
    uint8_t color_type = 0u;
    uint8_t bpp = 0u;
};

struct PngDecoderScratch {
    uint16_t lit_cnt[16];
    uint16_t lit_sym[288];
    uint16_t dist_cnt[16];
    uint16_t dist_sym[32];
    uint16_t cl_cnt[16];
    uint16_t cl_sym[19];
    uint8_t lengths[288 + 32];
};

namespace png_detail {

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

/* Streaming bit reader across concatenated PNG IDAT chunks (zero extra copy buffer). */
struct IdatBitStream {
    const uint8_t* file = nullptr;
    size_t file_len = 0u;
    size_t chunk_pos = 0u;   // Byte offset of next PNG chunk header
    size_t data_pos = 0u;    // Current byte offset inside active IDAT chunk
    size_t data_end = 0u;    // End offset of active IDAT chunk payload
    uint32_t bitbuf = 0u;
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

    int32_t bits(int32_t need) {
        while (bitcnt < need) {
            const int32_t b = next_byte();
            if (b < 0) return -1;
            bitbuf |= (static_cast<uint32_t>(b) << static_cast<uint32_t>(bitcnt));
            bitcnt += 8;
        }
        const int32_t out = static_cast<int32_t>(bitbuf & ((1u << static_cast<uint32_t>(need)) - 1u));
        bitbuf >>= static_cast<uint32_t>(need);
        bitcnt -= need;
        return out;
    }

    void align_byte() {
        bitbuf = 0u;
        bitcnt = 0;
    }
};

inline bool huff_build(const uint8_t* lengths, uint32_t n, uint16_t cnt[16], uint16_t* sym) {
    uint16_t offs[16]{};
    for (uint32_t i = 0u; i < 16u; ++i) cnt[i] = 0u;
    for (uint32_t i = 0u; i < n; ++i) {
        if (lengths[i] >= 16u) return false;
        ++cnt[lengths[i]];
    }
    if (cnt[0] == n) return true; // All-zero table (allowed for unused distance alphabet)

    int32_t left = 1;
    for (uint32_t len = 1u; len <= 15u; ++len) {
        left <<= 1;
        left -= static_cast<int32_t>(cnt[len]);
        if (left < 0) return false; // Over-subscribed Huffman code
    }
    offs[1] = 0u;
    for (uint32_t len = 1u; len < 15u; ++len) {
        offs[len + 1u] = static_cast<uint16_t>(offs[len] + cnt[len]);
    }
    for (uint32_t i = 0u; i < n; ++i) {
        const uint8_t l = lengths[i];
        if (l != 0u) sym[offs[l]++] = static_cast<uint16_t>(i);
    }
    return true;
}

inline int32_t huff_decode(IdatBitStream& bs, const uint16_t cnt[16], const uint16_t* sym) {
    int32_t code = 0;
    int32_t first = 0;
    int32_t index = 0;
    for (uint32_t len = 1u; len <= 15u; ++len) {
        const int32_t b = bs.bits(1);
        if (b < 0) return -1;
        code |= b;
        const int32_t count = static_cast<int32_t>(cnt[len]);
        if (code - count < first) {
            return static_cast<int32_t>(sym[index + (code - first)]);
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

inline uint8_t paeth_predictor(int32_t a, int32_t b, int32_t c) {
    const int32_t p = a + b - c;
    int32_t pa = p - a; if (pa < 0) pa = -pa;
    int32_t pb = p - b; if (pb < 0) pb = -pb;
    int32_t pc = p - c; if (pc < 0) pc = -pc;
    if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
    if (pb <= pc) return static_cast<uint8_t>(b);
    return static_cast<uint8_t>(c);
}

inline bool inflate_codes(
    IdatBitStream& bs,
    const uint16_t lit_cnt[16], const uint16_t* lit_sym,
    const uint16_t dist_cnt[16], const uint16_t* dist_sym,
    uint8_t* out, size_t out_cap, size_t& out_pos) {
    static constexpr uint16_t kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr uint16_t kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };

    for (;;) {
        const int32_t sym = huff_decode(bs, lit_cnt, lit_sym);
        if (sym < 0) return false;
        if (sym < 256) {
            if (out_pos >= out_cap) return false;
            out[out_pos++] = static_cast<uint8_t>(sym);
        } else if (sym == 256) {
            return true;
        } else {
            const int32_t lidx = sym - 257;
            if (lidx < 0 || lidx >= 29) return false;
            const int32_t lextra = kLenExtra[lidx] ? bs.bits(kLenExtra[lidx]) : 0;
            if (lextra < 0) return false;
            const size_t length = static_cast<size_t>(kLenBase[lidx] + lextra);

            const int32_t dsym = huff_decode(bs, dist_cnt, dist_sym);
            if (dsym < 0 || dsym >= 30) return false;
            const int32_t dextra = kDistExtra[dsym] ? bs.bits(kDistExtra[dsym]) : 0;
            if (dextra < 0) return false;
            const size_t dist = static_cast<size_t>(kDistBase[dsym] + dextra);
            if (dist == 0u || dist > out_pos || out_pos + length > out_cap) return false;

            for (size_t i = 0u; i < length; ++i) {
                out[out_pos] = out[out_pos - dist];
                ++out_pos;
            }
        }
    }
}

} // namespace png_detail

/* Inspect PNG header (IHDR) without decompressing. Validates bounds <= 1024x1024 and 8-bit non-interlaced. */
inline bool parse_png_header(const uint8_t* data, size_t size, PngImageInfo& out_info) {
    out_info = PngImageInfo{};
    if (!data || size < 33u) return false;
    static constexpr uint8_t kSig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    for (int i = 0; i < 8; ++i) {
        if (data[i] != kSig[i]) return false;
    }
    const uint32_t ihdr_len = png_detail::read_be32(data + 8u);
    if (ihdr_len != 13u || !png_detail::tag_eq(data + 12u, "IHDR")) return false;
    const uint32_t w = png_detail::read_be32(data + 16u);
    const uint32_t h = png_detail::read_be32(data + 20u);
    const uint8_t bit_depth = data[24u];
    const uint8_t color_type = data[25u];
    const uint8_t comp = data[26u];
    const uint8_t filt = data[27u];
    const uint8_t interlace = data[28u];
    if (w == 0u || h == 0u || w > 1024u || h > 1024u) return false;
    if (bit_depth != 8u || comp != 0u || filt != 0u || interlace != 0u) return false;
    uint8_t bpp = 0u;
    if (color_type == 0u) bpp = 1u;
    else if (color_type == 2u) bpp = 3u;
    else if (color_type == 4u) bpp = 2u;
    else if (color_type == 6u) bpp = 4u;
    else return false;

    out_info.width = w;
    out_info.height = h;
    out_info.bit_depth = bit_depth;
    out_info.color_type = color_type;
    out_info.bpp = bpp;
    return true;
}

/* Minimum byte capacity required in out_rgba_buf for single-buffer in-place decode_png_rgba8(). */
inline size_t png_decode_required_bytes(const PngImageInfo& info) {
    return static_cast<size_t>(info.height) * (static_cast<size_t>(info.width) * 4u + 1u);
}

/* Decode 8-bit non-interlaced PNG into tightly packed RGBA8 at out_rgba_buf[0 .. w*h*4).
 * out_rgba_cap MUST be >= png_decode_required_bytes(info). Uses caller's scratch (~1.1 KB, zero large stack). */
inline bool decode_png_rgba8(
    const uint8_t* data, size_t size,
    uint8_t* out_rgba_buf, size_t out_rgba_cap,
    PngDecoderScratch& scratch,
    PngImageInfo& out_info) {
    if (!parse_png_header(data, size, out_info)) return false;
    const size_t req_bytes = png_decode_required_bytes(out_info);
    if (!out_rgba_buf || out_rgba_cap < req_bytes) return false;

    const size_t w = out_info.width;
    const size_t h = out_info.height;
    const size_t bpp = out_info.bpp;
    const size_t raw_row = w * bpp + 1u;
    const size_t raw_total = h * raw_row;

    png_detail::IdatBitStream bs{};
    bs.file = data;
    bs.file_len = size;
    bs.chunk_pos = 8u;

    // RFC-1950 zlib header (2 bytes)
    const int32_t cmf = bs.next_byte();
    const int32_t flg = bs.next_byte();
    if (cmf < 0 || flg < 0) return false;
    if ((cmf & 0x0F) != 8 || (((cmf << 8) | flg) % 31) != 0 || (flg & 0x20) != 0) return false;

    // RFC-1951 DEFLATE blocks -> inflate straight into out_rgba_buf[0 .. raw_total)
    size_t out_pos = 0u;
    int32_t bfinal = 0;
    do {
        bfinal = bs.bits(1);
        const int32_t btype = bs.bits(2);
        if (bfinal < 0 || btype < 0) return false;

        if (btype == 0) {
            bs.align_byte();
            const int32_t l0 = bs.next_byte(), l1 = bs.next_byte();
            const int32_t n0 = bs.next_byte(), n1 = bs.next_byte();
            if (l0 < 0 || l1 < 0 || n0 < 0 || n1 < 0) return false;
            const uint16_t len = static_cast<uint16_t>(l0 | (l1 << 8));
            const uint16_t nlen = static_cast<uint16_t>(n0 | (n1 << 8));
            if (static_cast<uint16_t>(len ^ nlen) != 0xFFFFu) return false;
            if (out_pos + len > raw_total) return false;
            for (uint32_t i = 0u; i < len; ++i) {
                const int32_t b = bs.next_byte();
                if (b < 0) return false;
                out_rgba_buf[out_pos++] = static_cast<uint8_t>(b);
            }
        } else if (btype == 1) {
            for (uint32_t i = 0u; i <= 143u; ++i) scratch.lengths[i] = 8u;
            for (uint32_t i = 144u; i <= 255u; ++i) scratch.lengths[i] = 9u;
            for (uint32_t i = 256u; i <= 279u; ++i) scratch.lengths[i] = 7u;
            for (uint32_t i = 280u; i <= 287u; ++i) scratch.lengths[i] = 8u;
            if (!png_detail::huff_build(scratch.lengths, 288u, scratch.lit_cnt, scratch.lit_sym)) return false;
            for (uint32_t i = 0u; i < 30u; ++i) scratch.lengths[i] = 5u;
            if (!png_detail::huff_build(scratch.lengths, 30u, scratch.dist_cnt, scratch.dist_sym)) return false;
            if (!png_detail::inflate_codes(bs, scratch.lit_cnt, scratch.lit_sym,
                                           scratch.dist_cnt, scratch.dist_sym,
                                           out_rgba_buf, raw_total, out_pos)) {
                return false;
            }
        } else if (btype == 2) {
            static constexpr uint8_t kClOrder[19] = {
                16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
            };
            const int32_t hlit_r = bs.bits(5);
            const int32_t hdist_r = bs.bits(5);
            const int32_t hclen_r = bs.bits(4);
            if (hlit_r < 0 || hdist_r < 0 || hclen_r < 0) return false;
            const uint32_t hlit = static_cast<uint32_t>(hlit_r) + 257u;
            const uint32_t hdist = static_cast<uint32_t>(hdist_r) + 1u;
            const uint32_t hclen = static_cast<uint32_t>(hclen_r) + 4u;
            if (hlit > 286u || hdist > 30u) return false;

            for (uint32_t i = 0u; i < 19u; ++i) scratch.lengths[i] = 0u;
            for (uint32_t i = 0u; i < hclen; ++i) {
                const int32_t v = bs.bits(3);
                if (v < 0) return false;
                scratch.lengths[kClOrder[i]] = static_cast<uint8_t>(v);
            }
            if (!png_detail::huff_build(scratch.lengths, 19u, scratch.cl_cnt, scratch.cl_sym)) return false;

            const uint32_t total_lens = hlit + hdist;
            uint32_t idx = 0u;
            while (idx < total_lens) {
                const int32_t sym = png_detail::huff_decode(bs, scratch.cl_cnt, scratch.cl_sym);
                if (sym < 0) return false;
                if (sym < 16) {
                    scratch.lengths[idx++] = static_cast<uint8_t>(sym);
                } else {
                    uint8_t rep_val = 0u;
                    int32_t rep_cnt = 0;
                    if (sym == 16) {
                        if (idx == 0u) return false;
                        rep_val = scratch.lengths[idx - 1u];
                        const int32_t ex = bs.bits(2);
                        if (ex < 0) return false;
                        rep_cnt = 3 + ex;
                    } else if (sym == 17) {
                        const int32_t ex = bs.bits(3);
                        if (ex < 0) return false;
                        rep_cnt = 3 + ex;
                    } else if (sym == 18) {
                        const int32_t ex = bs.bits(7);
                        if (ex < 0) return false;
                        rep_cnt = 11 + ex;
                    } else {
                        return false;
                    }
                    if (idx + static_cast<uint32_t>(rep_cnt) > total_lens) return false;
                    for (int32_t k = 0; k < rep_cnt; ++k) scratch.lengths[idx++] = rep_val;
                }
            }
            if (!png_detail::huff_build(scratch.lengths, hlit, scratch.lit_cnt, scratch.lit_sym)) return false;
            if (!png_detail::huff_build(scratch.lengths + hlit, hdist, scratch.dist_cnt, scratch.dist_sym)) return false;
            if (!png_detail::inflate_codes(bs, scratch.lit_cnt, scratch.lit_sym,
                                           scratch.dist_cnt, scratch.dist_sym,
                                           out_rgba_buf, raw_total, out_pos)) {
                return false;
            }
        } else {
            return false;
        }
    } while (bfinal == 0);

    if (out_pos != raw_total) return false;

    // Unfilter all PNG scanlines in-place
    const size_t stride = w * bpp;
    for (size_t y = 0u; y < h; ++y) {
        uint8_t* row = out_rgba_buf + y * raw_row;
        const uint8_t ftype = row[0];
        uint8_t* cur = row + 1u;
        const uint8_t* prev = (y > 0u) ? (out_rgba_buf + (y - 1u) * raw_row + 1u) : nullptr;
        if (ftype == 0u) {
            continue;
        } else if (ftype == 1u) {
            for (size_t i = bpp; i < stride; ++i) {
                cur[i] = static_cast<uint8_t>(cur[i] + cur[i - bpp]);
            }
        } else if (ftype == 2u) {
            if (prev) {
                for (size_t i = 0u; i < stride; ++i) {
                    cur[i] = static_cast<uint8_t>(cur[i] + prev[i]);
                }
            }
        } else if (ftype == 3u) {
            for (size_t i = 0u; i < stride; ++i) {
                const int32_t a = (i >= bpp) ? cur[i - bpp] : 0;
                const int32_t b = prev ? prev[i] : 0;
                cur[i] = static_cast<uint8_t>(cur[i] + ((a + b) >> 1));
            }
        } else if (ftype == 4u) {
            for (size_t i = 0u; i < stride; ++i) {
                const int32_t a = (i >= bpp) ? cur[i - bpp] : 0;
                const int32_t b = prev ? prev[i] : 0;
                const int32_t c = (prev && i >= bpp) ? prev[i - bpp] : 0;
                cur[i] = static_cast<uint8_t>(cur[i] + png_detail::paeth_predictor(a, b, c));
            }
        } else {
            return false;
        }
    }

    // Expand in-place into packed RGBA8 [0 .. w*h*4)
    if (out_info.color_type == 6u) {
        // bpp == 4: src offset (4w+1)*y + 1 > dst offset 4w*y -> forward copy is overlap-free
        for (size_t y = 0u; y < h; ++y) {
            const uint8_t* src = out_rgba_buf + y * raw_row + 1u;
            uint8_t* dst = out_rgba_buf + y * w * 4u;
            for (size_t i = 0u; i < w * 4u; ++i) dst[i] = src[i];
        }
    } else {
        // bpp < 4: for w >= 2, dst >= src everywhere except x=0 of y=0 (read before write!)
        // Handle degenerate w == 1 safely via tiny local path when needed, or general backward loop:
        if (w == 1u) {
            // For w==1 and bpp<=3, src(y)=y*(bpp+1)+1, dst(y)=4y -> dst(y)>=src(y) for y>=1!
            for (size_t y = h; y > 0u; --y) {
                const size_t r = y - 1u;
                const uint8_t* s = out_rgba_buf + r * raw_row + 1u;
                uint8_t R = s[0], G = s[0], B = s[0], A = 255u;
                if (out_info.color_type == 2u) { G = s[1]; B = s[2]; }
                else if (out_info.color_type == 4u) { A = s[1]; }
                uint8_t* d = out_rgba_buf + r * 4u;
                d[0] = R; d[1] = G; d[2] = B; d[3] = A;
            }
        } else {
            for (size_t y = h; y > 0u; --y) {
                const size_t r = y - 1u;
                const uint8_t* srow = out_rgba_buf + r * raw_row + 1u;
                uint8_t* drow = out_rgba_buf + r * w * 4u;
                for (size_t x = w; x > 0u; --x) {
                    const size_t c = x - 1u;
                    const uint8_t* s = srow + c * bpp;
                    uint8_t R = s[0], G = s[0], B = s[0], A = 255u;
                    if (out_info.color_type == 2u) { G = s[1]; B = s[2]; }
                    else if (out_info.color_type == 4u) { A = s[1]; }
                    uint8_t* d = drow + c * 4u;
                    d[0] = R; d[1] = G; d[2] = B; d[3] = A;
                }
            }
        }
    }
    return true;
}

} // namespace dt_vf
