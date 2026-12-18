#include <plynth/core/BlenderJob.h>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace plynth;

// Imports that run at once each get a work folder of their own, so none can write into another's files.
TEST_CASE("job ids made by many threads at once never repeat", "[core][library][parallel]") {
    constexpr int kThreads = 8;
    constexpr int kEach = 500;
    std::vector<std::set<std::string>> made(kThreads);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < kEach; ++i) made[static_cast<std::size_t>(t)].insert(newJobId("_material"));
        });
    }
    for (std::thread& t : threads) t.join();
    std::set<std::string> all;
    for (const auto& set : made) all.insert(set.begin(), set.end());
    CHECK(all.size() == static_cast<std::size_t>(kThreads * kEach));
}
