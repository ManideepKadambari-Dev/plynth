#include "../../core/src/Sha1.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include <string>

using namespace plynth;

TEST_CASE("SHA-1 gives the known digests", "[core][sha1]")
{
    CHECK(sha1Hex("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1Hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1Hex("The quick brown fox jumps over the lazy dog") == "2fd4e1c67a2d28fced849ee1bb76e7391b93eb12");
    CHECK(sha1Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
}

TEST_CASE("SHA-1 does not depend on how the bytes are split", "[core][sha1]")
{
    const std::string text(1000, 'a');
    Sha1 whole;
    whole.add(text);
    Sha1 pieces;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t take = std::min<std::size_t>(37, text.size() - at);
        pieces.add(text.data() + at, take);
        at += take;
    }
    const std::string a = whole.finish();
    CHECK(a == pieces.finish());
    CHECK(a == sha1Hex(text));
    CHECK(a.size() == 40);

    Sha1 million;
    const std::string chunk(1000, 'a');
    for (int i = 0; i < 1000; ++i) million.add(chunk);
    CHECK(million.finish() == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}
