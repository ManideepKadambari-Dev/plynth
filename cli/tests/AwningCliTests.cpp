#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// Runs awning add on the north wall w1 of the sample room, on its outer face, with extra options.
plynth::cli::testing::Outcome addAwning(const Sample& sample, const std::vector<std::string>& extra = {}) {
    std::vector<std::string> args = {"awning", "add", "--wall", "w1", "--side", "left"};
    args.insert(args.end(), extra.begin(), extra.end());
    return sample.run(args);
}

}

TEST_CASE("awning add makes an awning with the defaults and saves it", "[cli][awning]") {
    Sample sample("awning-add");
    sample.drawRoomSquare();
    const auto added = addAwning(sample);
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "awning add");
    const auto& awning = added.answer.at("result");
    CHECK(awning.at("id") == "aw1");
    CHECK(awning.at("floor") == "f1");
    CHECK(awning.at("wall") == "w1");
    CHECK(awning.at("side") == "left");
    CHECK(awning.at("start").is_null());
    CHECK(awning.at("end").is_null());
    CHECK_THAT(awning.at("height").get<double>(), WithinAbs(2.4, 1e-9));
    CHECK_THAT(awning.at("projection").get<double>(), WithinAbs(1.2, 1e-9));
    CHECK_THAT(awning.at("pitch").get<double>(), WithinAbs(20.0, 1e-9));
    CHECK_THAT(awning.at("valance").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK(awning.at("style") == "sloped");
    CHECK(awning.at("material").is_null());
    CHECK(awning.at("problems").empty());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("awnings");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("wall") == "w1");
    CHECK(saved.at(0).at("style") == "sloped");
}

TEST_CASE("awning add takes a range, size and style", "[cli][awning]") {
    Sample sample("awning-add-options");
    sample.drawRoomSquare();
    const auto added = addAwning(sample, {"--start", "1", "--end", "3", "--height", "2.8", "--projection", "1.6", "--pitch", "30",
                                          "--valance", "0.3", "--style", "dome"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& awning = added.answer.at("result");
    CHECK_THAT(awning.at("start").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK_THAT(awning.at("end").get<double>(), WithinAbs(3.0, 1e-9));
    CHECK_THAT(awning.at("height").get<double>(), WithinAbs(2.8, 1e-9));
    CHECK_THAT(awning.at("projection").get<double>(), WithinAbs(1.6, 1e-9));
    CHECK(awning.at("style") == "dome");
}

TEST_CASE("awning add refuses a missing or unknown wall, style and bad values", "[cli][awning]") {
    Sample sample("awning-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"awning", "add"}).exitCode == kExitBadArguments);
    const auto unknown = sample.run({"awning", "add", "--wall", "w99"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
    CHECK(errorCode(addAwning(sample, {"--projection", "9"})) == "invalid_value");
    CHECK(errorCode(addAwning(sample, {"--pitch", "90"})) == "invalid_value");
    CHECK(errorCode(addAwning(sample, {"--style", "spinning"})) == "invalid_value");
    CHECK(errorCode(addAwning(sample, {"--start", "3", "--end", "2"})) == "invalid_value");
    CHECK(sample.run({"awning", "add", "--wall", "w1", "--side", "up"}).exitCode == kExitBadArguments);
    const auto listed = sample.run({"awning", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("awnings").empty());
}

TEST_CASE("awning set changes some values and keeps the rest", "[cli][awning]") {
    Sample sample("awning-set");
    sample.drawRoomSquare();
    REQUIRE(addAwning(sample, {"--start", "1", "--end", "3"}).exitCode == kExitOk);
    const auto set = sample.run({"awning", "set", "aw1", "--projection", "2", "--style", "box"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& awning = set.answer.at("result");
    CHECK_THAT(awning.at("projection").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK(awning.at("style") == "box");
    CHECK_THAT(awning.at("start").get<double>(), WithinAbs(1.0, 1e-9));

    const auto whole = sample.run({"awning", "set", "aw1", "--full-length"});
    REQUIRE(whole.exitCode == kExitOk);
    CHECK(whole.answer.at("result").at("start").is_null());
    CHECK(whole.answer.at("result").at("end").is_null());

    CHECK(sample.run({"awning", "set", "aw1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"awning", "set", "aw9", "--pitch", "10"})) == "not_found");
    CHECK(errorCode(sample.run({"awning", "set", "aw1", "--wall", "w99"})) == "not_found");
    CHECK(errorCode(sample.run({"awning", "set", "aw1", "--valance", "9"})) == "invalid_value");
}

TEST_CASE("awning list shows the problems, styles lists the registry and remove takes an awning away", "[cli][awning]") {
    Sample sample("awning-list-remove");
    sample.drawRoomSquare();
    REQUIRE(addAwning(sample).exitCode == kExitOk);
    REQUIRE(addAwning(sample, {"--start", "3", "--end", "9"}).exitCode == kExitOk);
    const auto listed = sample.run({"awning", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& awnings = listed.answer.at("result").at("awnings");
    REQUIRE(awnings.size() == 2);
    CHECK(awnings.at(0).at("problems").empty());
    REQUIRE(awnings.at(1).at("problems").size() == 1);
    CHECK(awnings.at(1).at("problems").at(0).at("code") == "awning_outside_wall");

    CHECK(sample.run({"awning", "list", "--floor", "f9"}).exitCode == kExitFailed);
    CHECK(sample.run({"awning", "list", "--floor", "f1"}).answer.at("result").at("awnings").size() == 2);

    const auto styles = sample.run({"awning", "styles"});
    REQUIRE(styles.exitCode == kExitOk);
    std::vector<std::string> ids;
    for (const auto& style : styles.answer.at("result").at("styles")) ids.push_back(style.at("id").get<std::string>());
    for (const char* id : {"box", "dome", "sloped"}) CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());

    const auto removed = sample.run({"awning", "remove", "aw1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "aw1");
    CHECK(errorCode(sample.run({"awning", "remove", "aw1"})) == "not_found");
    CHECK(sample.run({"awning", "list"}).answer.at("result").at("awnings").size() == 1);
}

TEST_CASE("opening set --fill takes the large door and shop front fills", "[cli][fill]") {
    Sample sample("awning-fills");
    sample.drawRoomSquare();
    const auto fills = sample.run({"opening", "fills"});
    REQUIRE(fills.exitCode == kExitOk);
    CHECK(fills.answer.dump().find("shop_front") != std::string::npos);
    CHECK(fills.answer.dump().find("roller_shutter") != std::string::npos);
}
