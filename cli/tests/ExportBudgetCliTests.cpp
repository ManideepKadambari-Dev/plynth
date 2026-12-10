#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::Outcome;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Clears the settings file when a test starts and when it ends.
struct BudgetSettingsReset {
    BudgetSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~BudgetSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

// The project's budget as saved in project.json.
nlohmann::json savedBudget(const Sample& sample) {
    const nlohmann::json project = nlohmann::json::parse(readFile(sample.folder / "project.json"));
    return project.at("budget");
}

// The names of the warning codes of an answer.
std::vector<std::string> warningCodes(const Outcome& outcome) {
    std::vector<std::string> codes;
    if (outcome.answer.contains("warnings")) {
        for (const auto& warning : outcome.answer.at("warnings")) {
            codes.push_back(warning.at("code"));
        }
    }
    return codes;
}

// True when the answer has a warning with this code.
bool hasWarning(const Outcome& outcome, const std::string& code) {
    for (const std::string& found : warningCodes(outcome)) {
        if (found == code) {
            return true;
        }
    }
    return false;
}

// A built square room with a fake Blender, exported once.
struct ExportedSample {
    explicit ExportedSample(const std::string& name) : sample(name) {
        sample.drawRoomSquare();
        fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
        REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
        REQUIRE(sample.run({"export", "--blender", utf8(fake)}).exitCode == kExitOk);
    }

    // Writes a known budget measure and a budget check into the saved report, as an export would.
    void writeMeasure(const nlohmann::json& limits, bool overBudget) const {
        const fs::path file = sample.folder / "export" / "export_report.json";
        nlohmann::json report = nlohmann::json::parse(readFile(file));
        report["budget"] = {{"limits", limits},
                            {"materials", 12},
                            {"furniture_materials", 9},
                            {"slots", 240},
                            {"max_mesh_slots", 61},
                            {"max_slots_mesh", "SM_Flat_f1"},
                            {"textures", nlohmann::json::array()},
                            {"texture_bytes", 0},
                            {"drawn_triangles", 1200000},
                            {"unique_triangles", 400000},
                            {"items", nlohmann::json::array()},
                            {"instance_meshes", 14},
                            {"placements", 96},
                            {"hidden_faces_removed", 1340}};
        auto& checks = report.at("quality").at("checks");
        for (auto it = checks.begin(); it != checks.end();) {
            it = it->at("id") == "budget" ? checks.erase(it) : it + 1;
        }
        if (overBudget) {
            checks.push_back({{"id", "budget"},
                              {"name", "Game budget"},
                              {"phase", "scene"},
                              {"status", "warning"},
                              {"message", "Over the game budget."},
                              {"findings", nlohmann::json::array({{{"object", "chair_oak"},
                                                                   {"plan_id", nullptr},
                                                                   {"message", "chair_oak has 160000 triangles."}}})}});
        }
        std::ofstream(file, std::ios::binary) << report.dump(2);
    }

    BudgetSettingsReset reset;
    Sample sample;
    fs::path fake;
};

}

TEST_CASE("export budget shows the defaults of a new project and no export yet", "[cli][export][budget]") {
    BudgetSettingsReset reset;
    Sample sample("budget-show");
    sample.drawRoomSquare();
    const auto shown = sample.run({"export", "budget"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "export budget");
    const auto& result = shown.answer.at("result");
    CHECK(result.at("budget") == nlohmann::json{{"materials", 16},
                                                {"texture_size", nullptr},
                                                {"small_item_texture_size", nullptr},
                                                {"building_triangles", 3000000},
                                                {"item_triangles", 150000}});
    CHECK(result.at("defaults") == result.at("budget"));
    CHECK(result.at("is_default") == true);
    CHECK(result.at("last_export").is_null());
    CHECK(result.at("line").is_null());
    CHECK(shown.answer.contains("warnings") == false);

    const auto json = sample.run({"export", "budget", "--json"});
    CHECK(json.exitCode == kExitOk);
    CHECK(json.answer.at("result") == result);
}

TEST_CASE("export budget set changes what is given, saves it and leaves the rest", "[cli][export][budget]") {
    BudgetSettingsReset reset;
    Sample sample("budget-set");
    sample.drawRoomSquare();
    const std::string plan = readFile(sample.folder / "plan.json");

    const auto first = sample.run({"export", "budget", "set", "--materials", "12", "--texture-size", "4096"});
    REQUIRE(first.exitCode == kExitOk);
    CHECK(first.answer.at("command") == "export budget set");
    const auto& result = first.answer.at("result");
    CHECK(result.at("budget").at("materials") == 12);
    CHECK(result.at("budget").at("texture_size") == 4096);
    CHECK(result.at("budget").at("small_item_texture_size").is_null());
    CHECK(result.at("previous").at("materials") == 16);
    CHECK(result.at("is_default") == false);
    CHECK(savedBudget(sample).at("materials") == 12);
    CHECK(savedBudget(sample).at("texture_size") == 4096);
    CHECK(readFile(sample.folder / "plan.json") == plan);

    const auto second = sample.run({"export", "budget", "set", "--small-texture-size", "512", "--triangles", "2500000",
                                    "--item-triangles", "90000"});
    REQUIRE(second.exitCode == kExitOk);
    const auto shown = sample.run({"export", "budget"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("budget") == nlohmann::json{{"materials", 12},
                                                                   {"texture_size", 4096},
                                                                   {"small_item_texture_size", 512},
                                                                   {"building_triangles", 2500000},
                                                                   {"item_triangles", 90000}});
    CHECK(shown.answer.at("result").at("is_default") == false);

    const auto alias = sample.run({"export", "budget", "set", "--building-triangles", "2000000"});
    REQUIRE(alias.exitCode == kExitOk);
    CHECK(alias.answer.at("result").at("budget").at("building_triangles") == 2000000);
}

TEST_CASE("export budget set --reset puts the defaults back, then applies what is given", "[cli][export][budget]") {
    BudgetSettingsReset reset;
    Sample sample("budget-reset");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"export", "budget", "set", "--materials", "30", "--texture-size", "512",
                        "--small-texture-size", "256"}).exitCode == kExitOk);

    const auto reset1 = sample.run({"export", "budget", "set", "--reset"});
    REQUIRE(reset1.exitCode == kExitOk);
    CHECK(reset1.answer.at("result").at("is_default") == true);
    CHECK(reset1.answer.at("result").at("previous").at("materials") == 30);
    CHECK(savedBudget(sample).at("materials") == 16);
    CHECK(savedBudget(sample).at("texture_size").is_null());

    const auto mixed = sample.run({"export", "budget", "set", "--reset", "--materials", "20"});
    REQUIRE(mixed.exitCode == kExitOk);
    CHECK(mixed.answer.at("result").at("budget").at("materials") == 20);
    CHECK(mixed.answer.at("result").at("budget").at("texture_size").is_null());
}

TEST_CASE("export budget set takes none for full size textures", "[cli][export][budget]") {
    BudgetSettingsReset reset;
    Sample sample("budget-none");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"export", "budget", "set", "--texture-size", "1024", "--small-texture-size", "512"}).exitCode ==
            kExitOk);
    CHECK(savedBudget(sample).at("texture_size") == 1024);

    const auto small = sample.run({"export", "budget", "set", "--texture-size", "none"});
    REQUIRE(small.exitCode == kExitOk);
    CHECK(small.answer.at("result").at("budget").at("texture_size").is_null());
    CHECK(small.answer.at("result").at("budget").at("small_item_texture_size") == 512);
    CHECK(savedBudget(sample).at("texture_size").is_null());
    CHECK(savedBudget(sample).at("small_item_texture_size") == 512);

    const auto full = sample.run({"export", "budget", "set", "--small-texture-size", "none"});
    REQUIRE(full.exitCode == kExitOk);
    CHECK(full.answer.at("result").at("is_default") == true);

    const auto bad = sample.run({"export", "budget", "set", "--texture-size", "full"});
    CHECK(bad.exitCode == kExitFailed);
    CHECK(errorCode(bad) == "invalid_value");
}

TEST_CASE("export budget set refuses a bad value and changes nothing", "[cli][export][budget]") {
    BudgetSettingsReset reset;
    Sample sample("budget-refuse");
    sample.drawRoomSquare();
    const std::string project = readFile(sample.folder / "project.json");

    const std::vector<std::vector<std::string>> bad = {
        {"--materials", "0"},
        {"--materials", "1001"},
        {"--materials", "-3"},
        {"--materials", "many"},
        {"--materials", "12.5"},
        {"--materials", "99999999999"},
        {"--texture-size", "1000"},
        {"--texture-size", "64"},
        {"--texture-size", "16384"},
        {"--small-texture-size", "4096", "--texture-size", "2048"},
        {"--triangles", "999"},
        {"--triangles", "1000000001"},
        {"--item-triangles", "50"},
        {"--item-triangles", "4000000"},
        {"--item-triangles", "2000000", "--triangles", "1000000"},
    };
    for (const auto& options : bad) {
        std::vector<std::string> args = {"export", "budget", "set"};
        args.insert(args.end(), options.begin(), options.end());
        const auto refused = sample.run(args);
        INFO(options[0] << " " << options[1]);
        CHECK(refused.exitCode == kExitFailed);
        CHECK(errorCode(refused) == "invalid_value");
        CHECK(readFile(sample.folder / "project.json") == project);
    }

    const auto none = sample.run({"export", "budget", "set"});
    CHECK(none.exitCode == kExitBadArguments);
    CHECK(errorCode(none) == "bad_arguments");

    const auto withCheck = sample.run({"export", "budget", "set", "--materials", "9", "--check"});
    CHECK(withCheck.exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "project.json") == project);

    const auto strayWord = sample.run({"export", "budget", "reset"});
    CHECK(strayWord.exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "project.json") == project);
}

TEST_CASE("the budget options belong to export budget set and nothing else", "[cli][export][budget]") {
    BudgetSettingsReset reset;
    Sample sample("budget-stray");
    sample.drawRoomSquare();
    const std::string project = readFile(sample.folder / "project.json");

    for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{
             {"export", "--materials", "9"}, {"export", "report", "--texture-size", "512"},
             {"export", "slots", "--reset"}, {"export", "budget", "--materials", "9"},
             {"export", "groups", "--triangles", "5000"}}) {
        const auto refused = sample.run(args);
        INFO(args.back());
        CHECK(refused.exitCode == kExitBadArguments);
        CHECK(errorCode(refused) == "bad_arguments");
    }
    CHECK(readFile(sample.folder / "project.json") == project);
}

TEST_CASE("export, export report and export budget give the budget line and its warnings", "[cli][export][budget]") {
    ExportedSample flat("budget-line");

    const auto exported = flat.sample.run({"export", "--blender", utf8(flat.fake)});
    REQUIRE(exported.exitCode == kExitOk);
    CHECK(exported.answer.at("result").contains("budget_line"));

    const auto limits = nlohmann::json{{"materials", 16},
                                       {"texture_size", nullptr},
                                       {"small_item_texture_size", nullptr},
                                       {"building_triangles", 3000000},
                                       {"item_triangles", 150000}};
    flat.writeMeasure(limits, false);
    const std::string line = "12 of 16 materials, 240 slots, 1.2 of 3 million triangles, 14 instanced meshes";

    const auto report = flat.sample.run({"export", "report"});
    REQUIRE(report.exitCode == kExitOk);
    CHECK(report.answer.at("result").at("budget_line") == line);
    CHECK_FALSE(hasWarning(report, "over_budget"));

    const auto shown = flat.sample.run({"export", "budget"});
    REQUIRE(shown.exitCode == kExitOk);
    const auto& result = shown.answer.at("result");
    CHECK(result.at("line") == line);
    CHECK(result.at("last_export").at("within_budget") == true);
    CHECK(result.at("last_export").at("same_limits") == true);
    CHECK(result.at("last_export").at("measure").at("slots") == 240);
    CHECK(result.at("last_export").at("measure").at("limits") == limits);
    CHECK_FALSE(hasWarning(shown, "budget_changed"));

    flat.writeMeasure(limits, true);
    const auto over = flat.sample.run({"export", "budget"});
    REQUIRE(over.exitCode == kExitOk);
    CHECK(over.answer.at("result").at("last_export").at("within_budget") == false);
    REQUIRE(hasWarning(over, "over_budget"));
    bool named = false;
    for (const auto& warning : over.answer.at("warnings")) {
        named = named || warning.at("message") == "chair_oak has 160000 triangles.";
    }
    CHECK(named);
    const auto overReport = flat.sample.run({"export", "report"});
    CHECK(hasWarning(overReport, "over_budget"));

    REQUIRE(flat.sample.run({"export", "budget", "set", "--materials", "20"}).exitCode == kExitOk);
    const auto changed = flat.sample.run({"export", "budget"});
    CHECK(changed.answer.at("result").at("last_export").at("same_limits") == false);
    CHECK(changed.answer.at("result").at("line") == line);
    CHECK(hasWarning(changed, "budget_changed"));
}

TEST_CASE("the budget line reads one slot and one instanced mesh in the singular", "[cli][export][budget]") {
    ExportedSample flat("budget-singular");
    const auto limits = nlohmann::json{{"materials", 16},
                                       {"texture_size", 2048},
                                       {"small_item_texture_size", 1024},
                                       {"building_triangles", 2500000},
                                       {"item_triangles", 150000}};
    flat.writeMeasure(limits, false);
    const fs::path file = flat.sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    report["budget"]["slots"] = 1;
    report["budget"]["instance_meshes"] = 1;
    report["budget"]["drawn_triangles"] = 40000;
    std::ofstream(file, std::ios::binary) << report.dump(2);
    const auto shown = flat.sample.run({"export", "budget"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("line") == "12 of 16 materials, 1 slot, 0.04 of 2.5 million triangles, 1 instanced mesh");

    report["budget"]["instance_meshes"] = 0;
    std::ofstream(file, std::ios::binary) << report.dump(2);
    const auto plain = flat.sample.run({"export", "budget"});
    CHECK(plain.answer.at("result").at("line") == "12 of 16 materials, 1 slot, 0.04 of 2.5 million triangles");
}

TEST_CASE("export budget works on an export report from before the budget", "[cli][export][budget]") {
    ExportedSample flat("budget-old");
    const fs::path file = flat.sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    report.erase("budget");
    std::ofstream(file, std::ios::binary) << report.dump(2);

    const auto shown = flat.sample.run({"export", "budget"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("last_export").is_null());
    CHECK(shown.answer.at("result").at("line").is_null());
    const auto old = flat.sample.run({"export", "report"});
    REQUIRE(old.exitCode == kExitOk);
    CHECK(old.answer.at("result").at("budget_line").is_null());
}

TEST_CASE("help lists export budget", "[cli][export][budget]") {
    const auto help = plynth::cli::testing::runChecked({"help"});
    REQUIRE(help.exitCode == kExitOk);
    CHECK(help.text.find("export budget set") != std::string::npos);
    CHECK(help.text.find("--item-triangles") != std::string::npos);
}

TEST_CASE("export budget set takes the performance limits and none clears them", "[cli][export][budget][performance]") {
    BudgetSettingsReset reset;
    Sample sample("budget-performance");
    sample.drawRoomSquare();

    const auto set = sample.run({"export", "budget", "set", "--draw-calls", "500", "--texture-memory-mb", "256",
                                 "--lights", "8", "--shadow-lights", "4"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& limits = set.answer.at("result").at("budget");
    CHECK(limits.at("draw_calls") == 500);
    CHECK(limits.at("texture_memory_bytes") == 268435456);
    CHECK(limits.at("lights") == 8);
    CHECK(limits.at("shadow_lights") == 4);
    CHECK(savedBudget(sample).at("draw_calls") == 500);
    CHECK(savedBudget(sample).at("texture_memory_bytes") == 268435456);
    CHECK(set.answer.at("result").at("is_default") == false);

    const auto cleared = sample.run({"export", "budget", "set", "--draw-calls", "none", "--shadow-lights", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK_FALSE(savedBudget(sample).contains("draw_calls"));
    CHECK_FALSE(savedBudget(sample).contains("shadow_lights"));
    CHECK(savedBudget(sample).at("lights") == 8);

    const auto refused = sample.run({"export", "budget", "set", "--shadow-lights", "9"});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "invalid_value");
    CHECK(savedBudget(sample).at("lights") == 8);
    CHECK_FALSE(savedBudget(sample).contains("shadow_lights"));

    const auto text = sample.run({"export", "budget", "set", "--lights", "many"});
    CHECK(text.exitCode == kExitFailed);

    const auto back = sample.run({"export", "budget", "set", "--reset"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("is_default") == true);
    CHECK_FALSE(savedBudget(sample).contains("lights"));
}

TEST_CASE("export performance shows the building and each floor against the limits", "[cli][export][performance]") {
    ExportedSample flat("budget-performance-show");
    REQUIRE(flat.sample.run({"export", "budget", "set", "--draw-calls", "10", "--lights", "1"}).exitCode == kExitOk);

    const fs::path file = flat.sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    const auto counts = [](int meshes, int triangles, int drawCalls, int lights) {
        return nlohmann::json{{"meshes", meshes},   {"triangles", triangles}, {"draw_calls", drawCalls},
                              {"textures", 2},      {"texture_memory", 5592405}, {"lights", lights},
                              {"shadow_lights", lights}};
    };
    report["budget"] = {{"limits", {{"materials", 16}, {"texture_size", nullptr}, {"small_item_texture_size", nullptr},
                                    {"building_triangles", 3000000}, {"item_triangles", 150000}}},
                        {"materials", 1}, {"furniture_materials", 0}, {"slots", 12}, {"max_mesh_slots", 6},
                        {"max_slots_mesh", "SM_Flat_f1"}, {"textures", nlohmann::json::array()}, {"texture_bytes", 0},
                        {"drawn_triangles", 300}, {"unique_triangles", 300}, {"items", nlohmann::json::array()},
                        {"instance_meshes", 0}, {"placements", 0}, {"hidden_faces_removed", 0},
                        {"performance",
                         {{"building", counts(3, 300, 12, 2)},
                          {"floors", nlohmann::json::array({{{"id", "f1"}, {"name", "Ground"}, {"counts", counts(2, 200, 7, 1)}},
                                                            {{"id", "f2"}, {"name", "Upper"}, {"counts", counts(1, 100, 5, 1)}}})}}}};
    report["budget"]["performance"]["building"]["library_placements"] = 1;
    report["budget"]["performance"]["building"]["memory_partial"] = true;
    report["budget"]["performance"]["kit"] = counts(1, 10, 2, 0);
    std::ofstream(file, std::ios::binary) << report.dump(2);

    const auto shown = flat.sample.run({"export", "performance"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "export performance");
    CHECK(shown.answer.at("result").at("building").at("library_placements") == 1);
    CHECK(shown.answer.at("result").at("building").at("memory_partial") == true);
    CHECK(shown.answer.at("result").at("kit").at("triangles") == 10);
    const auto& result = shown.answer.at("result");
    CHECK(result.at("building").at("draw_calls") == 12);
    REQUIRE(result.at("floors").size() == 2);
    CHECK(result.at("floors").at(0).at("id") == "f1");
    CHECK(result.at("floors").at(1).at("counts").at("triangles") == 100);
    CHECK(result.at("limits").at("draw_calls") == 10);
    REQUIRE(result.at("over").size() == 2);
    CHECK(result.at("over").at(0).at("limit") == "draw_calls");
    CHECK(result.at("over").at(1).at("limit") == "lights");
    CHECK(result.at("line").get<std::string>().find("12 draw calls") != std::string::npos);
    CHECK(hasWarning(shown, "over_budget"));

    const auto again = flat.sample.run({"export", "report"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("budget").at("performance").at("building").at("meshes") == 3);

    const auto bad = flat.sample.run({"export", "performance", "--lights", "3"});
    CHECK(bad.exitCode == kExitBadArguments);
}

TEST_CASE("export performance after an export gives zero counts and refuses an old report", "[cli][export][performance]") {
    ExportedSample flat("budget-performance-old");
    const auto shown = flat.sample.run({"export", "performance"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("building").at("lights") == 0);

    const fs::path file = flat.sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    report.at("budget").erase("performance");
    std::ofstream(file, std::ios::binary) << report.dump(2);
    const auto old = flat.sample.run({"export", "performance"});
    CHECK(old.exitCode == kExitFailed);
    CHECK(errorCode(old) == "not_found");
}
