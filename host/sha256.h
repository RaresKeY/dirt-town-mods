#pragma once
/* Minimal freestanding SHA-256 (FIPS 180-4) for verifying dirttown.exe without CRT or crypto DLLs. */

#include <stddef.h>
#include <stdint.h>

namespace dt_sha256 {

struct State {
    uint32_t h[8];
    uint64_t total_bits;
    uint8_t buf[64];
    size_t buf_len;
};

inline uint32_t rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

inline void compress(State& st, const uint8_t block[64]) {
    static constexpr uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24)
             | (static_cast<uint32_t>(block[i * 4 + 1]) << 16)
             | (static_cast<uint32_t>(block[i * 4 + 2]) << 8)
             | (static_cast<uint32_t>(block[i * 4 + 3]));
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = st.h[0], b = st.h[1], c = st.h[2], d = st.h[3];
    uint32_t e = st.h[4], f = st.h[5], g = st.h[6], h = st.h[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t temp1 = h + S1 + ch + k[i] + w[i];
        const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    st.h[0] += a; st.h[1] += b; st.h[2] += c; st.h[3] += d;
    st.h[4] += e; st.h[5] += f; st.h[6] += g; st.h[7] += h;
}

inline void init(State& st) {
    st.h[0] = 0x6a09e667u; st.h[1] = 0xbb67ae85u; st.h[2] = 0x3c6ef372u; st.h[3] = 0xa54ff53au;
    st.h[4] = 0x510e527fu; st.h[5] = 0x9b05688cu; st.h[6] = 0x1f83d9abu; st.h[7] = 0x5be0cd19u;
    st.total_bits = 0;
    st.buf_len = 0;
}

inline void update(State& st, const uint8_t* data, size_t len) {
    st.total_bits += static_cast<uint64_t>(len) * 8u;
    size_t off = 0;
    if (st.buf_len > 0) {
        while (off < len && st.buf_len < 64)
            st.buf[st.buf_len++] = data[off++];
        if (st.buf_len == 64) {
            compress(st, st.buf);
            st.buf_len = 0;
        }
    }
    while (off + 64 <= len) {
        compress(st, data + off);
        off += 64;
    }
    while (off < len)
        st.buf[st.buf_len++] = data[off++];
}

inline void final_bytes(State& st, uint8_t out[32]) {
    st.buf[st.buf_len++] = 0x80u;
    if (st.buf_len > 56) {
        while (st.buf_len < 64)
            st.buf[st.buf_len++] = 0;
        compress(st, st.buf);
        st.buf_len = 0;
    }
    while (st.buf_len < 56)
        st.buf[st.buf_len++] = 0;
    for (int i = 7; i >= 0; --i)
        st.buf[st.buf_len++] = static_cast<uint8_t>((st.total_bits >> (i * 8)) & 0xffu);
    compress(st, st.buf);
    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = static_cast<uint8_t>((st.h[i] >> 24) & 0xffu);
        out[i * 4 + 1] = static_cast<uint8_t>((st.h[i] >> 16) & 0xffu);
        out[i * 4 + 2] = static_cast<uint8_t>((st.h[i] >> 8) & 0xffu);
        out[i * 4 + 3] = static_cast<uint8_t>(st.h[i] & 0xffu);
    }
}

inline void digest_to_hex(const uint8_t digest[32], char out[65]) {
    static constexpr char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        out[i * 2 + 0] = hex[(digest[i] >> 4) & 0xfu];
        out[i * 2 + 1] = hex[digest[i] & 0xfu];
    }
    out[64] = '\0';
}

inline void final_hex(State& st, char out[65]) {
    uint8_t digest[32];
    final_bytes(st, digest);
    digest_to_hex(digest, out);
}

inline void hash_bytes(const uint8_t* data, size_t len, uint8_t out[32]) {
    State st;
    init(st);
    if (data && len > 0)
        update(st, data, len);
    final_bytes(st, out);
}

} // namespace dt_sha256
