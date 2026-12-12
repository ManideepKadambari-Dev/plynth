#include "TestSupport.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using plynth::cli::kExitOk;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

TEST_CASE("two commands editing the same project at once lose no edit", "[cli][concurrent]") {
    TempFolder temp("concurrent");
    const auto folder = temp.path() / "flat";
    REQUIRE(runChecked({"project", "new", "--image", PLYNTH_SAMPLE_PLAN, "--project", utf8(folder)}).exitCode == kExitOk);
    const auto before = runChecked({"project", "info", "--project", utf8(folder)});
    const std::size_t pointsBefore = before.answer.at("result").at("plan").at("floors").at(0).at("points").get<std::size_t>();

    constexpr int kPerThread = 8;
    std::atomic<int> failed{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 2; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < kPerThread; ++i) {
                const std::vector<std::string> args{"point", "add", "--x", std::to_string(1.0 + t * 20.0),
                                                    "--y", std::to_string(1.0 + i * 3.0), "--project", utf8(folder)};
                std::ostringstream out;
                const int code = plynth::cli::run(args, out, temp.path());
                if (code != kExitOk) ++failed;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    CHECK(failed == 0);

    const auto after = runChecked({"project", "info", "--project", utf8(folder)});
    CHECK(after.answer.at("result").at("plan").at("floors").at(0).at("points").get<std::size_t>() == pointsBefore + 2 * kPerThread);
    CHECK_FALSE(std::filesystem::exists(folder / ".plynth-write.lock"));
}
