#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace plynth {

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
                process(block_.data());
                used_ = 0;
            }
        }
        while (size - at >= kBlock) {
            process(bytes + at);
            at += kBlock;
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

    // Turns a number's bits left.
    static std::uint32_t rotl(std::uint32_t value, int bits) { return (value << bits) | (value >> (32 - bits)); }

    // Mixes one block of 64 bytes into the state.
    void process(const unsigned char* block)
    {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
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
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
    }

    std::array<std::uint32_t, 5> state_{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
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
