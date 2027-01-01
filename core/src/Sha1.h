#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The processor's own SHA-1 instructions, where the compiler offers them without a switch of its own.
#if defined(_MSC_VER) && defined(_M_X64) && !defined(__clang__)
#define PLYNTH_SHA1_FAST 1
#include <intrin.h>
#include <immintrin.h>
#endif

namespace plynth {

namespace sha1detail {

using Words = std::array<std::uint32_t, 5>;

// Turns a number's bits left.
inline std::uint32_t rotl(std::uint32_t value, int bits) { return (value << bits) | (value >> (32 - bits)); }

// Mixes blocks of 64 bytes into the state with plain code that runs on every processor.
inline void mixPlain(Words& state, const unsigned char* block, std::size_t blocks)
{
    for (; blocks > 0; --blocks, block += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5a827999;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ed9eba1;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8f1bbcdc;
            } else {
                f = b ^ c ^ d;
                k = 0xca62c1d6;
            }
            const std::uint32_t next = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = next;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
    }
}

#ifdef PLYNTH_SHA1_FAST

// Whether this processor has the SHA instructions and the older ones the fast code uses beside them.
inline bool hasFast()
{
    static const bool has = [] {
        int regs[4] = {};
        __cpuid(regs, 0);
        if (regs[0] < 7) return false;
        __cpuid(regs, 1);
        const bool shuffles = (regs[2] & (1 << 9)) != 0 && (regs[2] & (1 << 19)) != 0;
        __cpuidex(regs, 7, 0);
        return shuffles && (regs[1] & (1 << 29)) != 0;
    }();
    return has;
}

// Runs the 20 rounds of one part, four at a time.
template <int Part>
inline void rounds(const __m128i* w, __m128i& abcd, __m128i& before)
{
    for (int i = Part * 5; i < Part * 5 + 5; ++i) {
        const __m128i e = i == 0 ? _mm_add_epi32(before, w[0]) : _mm_sha1nexte_epu32(before, w[i]);
        before = abcd;
        abcd = _mm_sha1rnds4_epu32(abcd, e, Part);
    }
}

// The same as mixPlain with the processor's SHA instructions. Only for a processor hasFast is true on.
inline void mixFast(Words& state, const unsigned char* block, std::size_t blocks)
{
    const __m128i bigEndian = _mm_set_epi64x(0x0001020304050607LL, 0x08090a0b0c0d0e0fLL);
    __m128i abcd = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(state.data())), 0x1b);
    __m128i e = _mm_set_epi32(static_cast<int>(state[4]), 0, 0, 0);
    for (; blocks > 0; --blocks, block += 64) {
        __m128i w[20];
        for (int i = 0; i < 4; ++i) {
            w[i] = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(block + i * 16)), bigEndian);
        }
        for (int i = 4; i < 20; ++i) {
            w[i] = _mm_sha1msg2_epu32(_mm_xor_si128(_mm_sha1msg1_epu32(w[i - 4], w[i - 3]), w[i - 2]), w[i - 1]);
        }
        const __m128i abcdStart = abcd;
        const __m128i eStart = e;
        __m128i before = e;
        rounds<0>(w, abcd, before);
        rounds<1>(w, abcd, before);
        rounds<2>(w, abcd, before);
        rounds<3>(w, abcd, before);
        e = _mm_sha1nexte_epu32(before, eStart);
        abcd = _mm_add_epi32(abcd, abcdStart);
    }
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state.data()), _mm_shuffle_epi32(abcd, 0x1b));
    state[4] = static_cast<std::uint32_t>(_mm_extract_epi32(e, 3));
}

#endif

// Mixes blocks into the state the fastest way this processor has. Every way gives the same digest.
inline void mix(Words& state, const unsigned char* block, std::size_t blocks)
{
#ifdef PLYNTH_SHA1_FAST
    if (hasFast()) {
        mixFast(state, block, blocks);
        return;
    }
#endif
    mixPlain(state, block, blocks);
}

}

// SHA-1 of bytes, kept here so every part of core that needs a content fingerprint of 40 hex digits (the export
// assembly's mesh, material and texture hashes) makes the same one the Blender worker makes with hashlib.sha1.
// Not for anything that must resist an attacker; it only tells whether content changed.
class Sha1 {
public:
    // Adds bytes.
    void add(const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        total_ += size;
        std::size_t at = 0;
        if (used_ > 0) {
            while (at < size && used_ < kBlock) block_[used_++] = bytes[at++];
            if (used_ == kBlock) {
                sha1detail::mix(state_, block_.data(), 1);
                used_ = 0;
            }
        }
        if (const std::size_t blocks = (size - at) / kBlock; blocks > 0) {
            sha1detail::mix(state_, bytes + at, blocks);
            at += blocks * kBlock;
        }
        while (at < size) block_[used_++] = bytes[at++];
    }

    // Adds text.
    void add(std::string_view text) { add(text.data(), text.size()); }

    // The 40 lower case hex digits of everything added. Call once.
    std::string finish()
    {
        const std::uint64_t bits = total_ * 8;
        const unsigned char one = 0x80;
        add(&one, 1);
        const unsigned char zero = 0;
        while (used_ != kBlock - 8) add(&zero, 1);
        unsigned char length[8];
        for (int i = 0; i < 8; ++i) length[i] = static_cast<unsigned char>((bits >> (56 - 8 * i)) & 0xff);
        add(length, 8);
        static constexpr char digits[] = "0123456789abcdef";
        std::string out;
        out.reserve(40);
        for (const std::uint32_t word : state_) {
            for (int shift = 28; shift >= 0; shift -= 4) out.push_back(digits[(word >> shift) & 0xf]);
        }
        return out;
    }

private:
    static constexpr std::size_t kBlock = 64;

    sha1detail::Words state_{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    std::array<unsigned char, kBlock> block_{};
    std::size_t used_ = 0;
    std::uint64_t total_ = 0;
};

// The SHA-1 of a text as 40 lower case hex digits.
inline std::string sha1Hex(std::string_view text)
{
    Sha1 hash;
    hash.add(text);
    return hash.finish();
}

}
