#include "BuildFixtures.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Build.h>
#include <plynth/core/BuildPartial.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A job as the prints read it: two floors, some settings and one library material.
Json sampleJob()
{
    Json job = Json::object();
    Json params = Json::object();
    params["settings"] = Json{{"bevel_width", 0.01}, {"bevel_segments", 2}, {"fill_openings", true}};
    params["slots"] = Json::array({Json{{"name", "Wall_Inside"}, {"material", nullptr}}});
    params["materials"] = Json::array();
    params["assets"] = Json::array();
    params["generators"] = Json::array();
    params["plan"] = Json{{"floors", 2}};
    Json f1 = Json{{"id", "f1"}, {"elevation", 0.0}, {"wall_solids", Json::array({1})}, {"openings", Json::array()}, {"items", Json::array()}};
    Json f2 = Json{{"id", "f2"}, {"elevation", 3.0}, {"wall_solids", Json::array({2})}, {"openings", Json::array()}, {"items", Json::array()}};
    Json f3 = Json{{"id", "f3"}, {"elevation", 6.0}, {"wall_solids", Json::array({3})}, {"openings", Json::array()}, {"items", Json::array()}};
    params["floors"] = Json::array({f1, f2, f3});
    job["params"] = std::move(params);
    return job;
}

BuildPrints printsOf(const Json& job, const std::string& id = "build-1")
{
    BuildPrints prints = buildPrintsOf(job, "5.2.0");
    prints.jobId = id;
    return prints;
}

}

TEST_CASE("the prints change only for the floor that changed", "[core][build][partial]") {
    const Json job = sampleJob();
    const BuildPrints before = printsOf(job);
    REQUIRE(before.floors.size() == 3);
    REQUIRE(before.shared.size() == 16);
    REQUIRE(before == printsOf(sampleJob()));

    Json changed = job;
    changed["params"]["floors"][1]["wall_solids"][0] = 9;
    const BuildPrints after = printsOf(changed);
    REQUIRE(after.shared == before.shared);
    REQUIRE(after.floors[0] == before.floors[0]);
    REQUIRE(after.floors[1] != before.floors[1]);
    REQUIRE(after.floors[2] == before.floors[2]);
}

TEST_CASE("the shared print follows the settings, slots, materials and Blender version, not the plan copy", "[core][build][partial]") {
    const Json job = sampleJob();
    const BuildPrints base = printsOf(job);

    Json settings = job;
    settings["params"]["settings"]["bevel_width"] = 0.02;
    REQUIRE(printsOf(settings).shared != base.shared);

    Json slots = job;
    slots["params"]["slots"][0]["material"] = "plaster";
    REQUIRE(printsOf(slots).shared != base.shared);

    Json materials = job;
    materials["params"]["materials"].push_back(Json{{"id", "plaster"}, {"maps", Json{{"base_color", "D:/no/such/file.png"}}}});
    REQUIRE(printsOf(materials).shared != base.shared);

    Json plan = job;
    plan["params"]["plan"] = Json{{"floors", 3}};
    REQUIRE(printsOf(plan).shared == base.shared);

    REQUIRE(buildPrintsOf(job, "5.3.0").shared != base.shared);
}

TEST_CASE("a changed image file changes the shared print", "[core][build][partial]") {
    TempDir tmp("partial-stamp");
    const fs::path image = tmp.path() / "base.png";
    std::ofstream(image, std::ios::binary) << "one";
    Json job = sampleJob();
    job["params"]["materials"].push_back(Json{{"id", "m"}, {"maps", Json{{"base_color", pathToUtf8(image)}}}});
    const std::string first = printsOf(job).shared;
    std::ofstream(image, std::ios::binary) << "longer content";
    REQUIRE(printsOf(job).shared != first);
}

TEST_CASE("only the changed floors are rebuilt", "[core][build][partial]") {
    const Json job = sampleJob();
    const BuildPrints before = printsOf(job, "build-1");
    Json changed = job;
    changed["params"]["floors"][1]["wall_solids"][0] = 9;
    const BuildPrints now = printsOf(changed, "build-2");

    const PartialDecision decision = decidePartialBuild(changed, now, before, true, false);
    REQUIRE(decision.partial);
    REQUIRE(decision.floors == std::vector<std::string>{"f2"});
    REQUIRE(decision.reason.empty());

    changed["params"]["floors"][0]["elevation"] = 0.5;
    const PartialDecision two = decidePartialBuild(changed, printsOf(changed, "build-2"), before, true, false);
    REQUIRE(two.partial);
    REQUIRE(two.floors == std::vector<std::string>{"f1", "f2"});
}

TEST_CASE("anything uncertain builds everything and says why", "[core][build][partial]") {
    const Json job = sampleJob();
    const BuildPrints before = printsOf(job, "build-1");
    Json changed = job;
    changed["params"]["floors"][1]["wall_solids"][0] = 9;
    const BuildPrints now = printsOf(changed, "build-2");

    SECTION("the user asked for everything") {
        const PartialDecision d = decidePartialBuild(changed, now, before, true, true);
        REQUIRE_FALSE(d.partial);
        REQUIRE(d.floors.empty());
        REQUIRE_FALSE(d.reason.empty());
    }
    SECTION("there is no earlier build") {
        REQUIRE_FALSE(decidePartialBuild(changed, now, std::nullopt, true, false).partial);
    }
    SECTION("the earlier files are missing") {
        REQUIRE_FALSE(decidePartialBuild(changed, now, before, false, false).partial);
    }
    SECTION("the earlier build has no id") {
        BuildPrints nameless = before;
        nameless.jobId.clear();
        REQUIRE_FALSE(decidePartialBuild(changed, now, nameless, true, false).partial);
    }
    SECTION("a shared input changed") {
        Json settings = changed;
        settings["params"]["settings"]["bevel_segments"] = 3;
        REQUIRE_FALSE(decidePartialBuild(settings, printsOf(settings, "build-2"), before, true, false).partial);
    }
    SECTION("Blender is another version") {
        BuildPrints other = buildPrintsOf(changed, "5.3.0");
        other.jobId = "build-2";
        REQUIRE_FALSE(decidePartialBuild(changed, other, before, true, false).partial);
    }
    SECTION("a floor was added") {
        Json more = changed;
        more["params"]["floors"].push_back(Json{{"id", "f4"}, {"elevation", 9.0}});
        REQUIRE_FALSE(decidePartialBuild(more, printsOf(more, "build-2"), before, true, false).partial);
    }
    SECTION("a floor was removed") {
        Json fewer = changed;
        fewer["params"]["floors"].erase(fewer["params"]["floors"].begin() + 2);
        REQUIRE_FALSE(decidePartialBuild(fewer, printsOf(fewer, "build-2"), before, true, false).partial);
    }
    SECTION("the floors swapped places") {
        Json swapped = job;
        std::swap(swapped["params"]["floors"][0], swapped["params"]["floors"][1]);
        REQUIRE_FALSE(decidePartialBuild(swapped, printsOf(swapped, "build-2"), before, true, false).partial);
    }
    SECTION("nothing changed") {
        REQUIRE_FALSE(decidePartialBuild(job, printsOf(job, "build-2"), before, true, false).partial);
    }
    SECTION("every floor changed") {
        Json all = job;
        for (Json& floor : all["params"]["floors"]) floor["elevation"] = floor["elevation"].get<double>() + 1.0;
        REQUIRE_FALSE(decidePartialBuild(all, printsOf(all, "build-2"), before, true, false).partial);
    }
    SECTION("the job uses an asset, a generator, a site, furniture or light strips") {
        const auto refused = [&](Json edited) {
            const BuildPrints p = printsOf(edited, "build-2");
            const BuildPrints b = printsOf(job, "build-1");
            return !decidePartialBuild(edited, p, b, true, false).partial;
        };
        Json assets = changed;
        assets["params"]["assets"].push_back(Json{{"id", "sofa"}});
        REQUIRE(refused(assets));
        Json generators = changed;
        generators["params"]["generators"].push_back(Json{{"id", "stairs"}});
        REQUIRE(refused(generators));
        Json site = changed;
        site["params"]["site_parts"] = Json::array({Json{{"object", "Ground"}}});
        REQUIRE(refused(site));
        Json items = changed;
        items["params"]["floors"][0]["items"].push_back(Json{{"id", "i1"}});
        REQUIRE(refused(items));
        Json strips = changed;
        strips["params"]["floors"][0]["strip_lights"] = Json::array({Json{{"id", "s"}}});
        REQUIRE(refused(strips));
        Json asset = changed;
        asset["params"]["floors"][0]["openings"].push_back(Json{{"id", "o1"}, {"asset", Json{{"id", "door"}}}});
        REQUIRE(refused(asset));
    }
}

TEST_CASE("the partial part is added to the job and matches the job schema", "[core][build][partial]") {
    Json job = sampleJob();
    PartialDecision decision;
    decision.partial = true;
    decision.floors = {"f2", "f3"};
    addPartialToJob(job, decision, "build-1");
    REQUIRE(job["params"]["partial"]["floors"] == Json::array({"f2", "f3"}));
    REQUIRE(job["params"]["partial"]["previous_job"] == "build-1");
    REQUIRE(buildPrintsOf(job, "5.2.0").shared == buildPrintsOf(sampleJob(), "5.2.0").shared);
}

TEST_CASE("the prints are written, read back and removed", "[core][build][partial]") {
    TempDir tmp("partial-prints");
    const fs::path folder = tmp.path() / "build";
    fs::create_directories(folder);
    REQUIRE_FALSE(readBuildPrints(folder));
    const BuildPrints prints = printsOf(sampleJob(), "build-7");
    REQUIRE(writeBuildPrints(folder, prints));
    const auto read = readBuildPrints(folder);
    REQUIRE(read);
    REQUIRE(*read == prints);
    removeBuildPrints(folder);
    REQUIRE_FALSE(readBuildPrints(folder));

    std::ofstream(folder / "build-prints.json") << "{ not json";
    REQUIRE_FALSE(readBuildPrints(folder));
    std::ofstream(folder / "build-prints.json", std::ios::trunc) << R"({"format":"plynth-build-prints","version":99,"job_id":"a","blender_version":"","shared":"x","floors":[]})";
    REQUIRE_FALSE(readBuildPrints(folder));
}

TEST_CASE("the files a partial build starts from are checked", "[core][build][partial]") {
    TempDir tmp("partial-files");
    const fs::path folder = tmp.path();
    REQUIRE_FALSE(partialStartFilesExist(folder, false));
    std::ofstream(folder / "building.blend") << "x";
    REQUIRE_FALSE(partialStartFilesExist(folder, false));
    std::ofstream(folder / "partial-state.json") << "{}";
    REQUIRE(partialStartFilesExist(folder, false));
    REQUIRE_FALSE(partialStartFilesExist(folder, true));
    std::ofstream(folder / "building.fbx") << "x";
    std::ofstream(folder / "materials.json") << "{}";
    REQUIRE(partialStartFilesExist(folder, true));
}

namespace {

// A project with no assets and two floors, and a fake Blender, ready to build.
struct PartialFixture {
    explicit PartialFixture(const std::string& tag, const std::string& mode = "") : tmp(tag)
    {
        projectFolder = tmp.path() / "Project";
        fs::create_directories(projectFolder);
        const fs::path exe = makeFakeBlender(tmp.path() / "blender", "5.2.0", mode);
        request.projectFolder = projectFolder;
        request.reuse = false;
        request.project = buildProject();
        request.project.plan.floors[0].items.clear();
        request.project.plan.floors.push_back(Floor{.id = "f2", .name = "Upper"});
        request.blender = inspectBlender(exe);
        request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");
    }

    fs::path buildFolder() const { return projectFolder / "build"; }

    // Pretends the worker left the state file a partial build starts from.
    void leaveWorkerState() const { std::ofstream(buildFolder() / "partial-state.json") << "{}"; }

    // The partial part of the last job the fake received, or null.
    Json sentPartial() const
    {
        const Json job = Json::parse(readTextFile(buildFolder() / "job.json"));
        return job["params"].contains("partial") ? job["params"]["partial"] : Json(nullptr);
    }

    TempDir tmp;
    fs::path projectFolder;
    BuildRequest request;
};

}

TEST_CASE("a build writes its prints and the first build is a full one", "[core][build][partial][run]") {
    PartialFixture f("partial-first");
    const BuildReport report = runBuild(f.request);
    requireOk(report.status);
    REQUIRE(report.rebuiltFloors.empty());
    REQUIRE_FALSE(report.fullBuildReason.empty());
    REQUIRE(f.sentPartial().is_null());
    const auto prints = readBuildPrints(f.buildFolder());
    REQUIRE(prints);
    REQUIRE(prints->jobId == report.jobId);
    REQUIRE(prints->floors.size() == 2);
}

TEST_CASE("an edit on one floor makes the next build a partial one", "[core][build][partial][run]") {
    PartialFixture f("partial-edit");
    const BuildReport first = runBuild(f.request);
    requireOk(first.status);
    f.leaveWorkerState();

    f.request.project.plan.floors[0].openings[0].offset += 0.1;
    const BuildReport second = runBuild(f.request);
    requireOk(second.status);
    REQUIRE(second.rebuiltFloors == std::vector<std::string>{"f1"});
    REQUIRE(second.fullBuildReason.empty());
    const Json partial = f.sentPartial();
    REQUIRE(partial["floors"] == Json::array({"f1"}));
    REQUIRE(partial["previous_job"] == first.jobId);
    REQUIRE(schemaProblem("build-report.schema.json", nlohmann::json::parse(readTextFile(f.buildFolder() / "build.json"))).empty());
    const BuildReportRead read = readBuildReport(f.projectFolder);
    requireOk(read.status);
    REQUIRE(read.report.rebuiltFloors == std::vector<std::string>{"f1"});

    const auto prints = readBuildPrints(f.buildFolder());
    REQUIRE(prints);
    REQUIRE(prints->jobId == second.jobId);
}

TEST_CASE("the full option and an unchanged plan build everything", "[core][build][partial][run]") {
    PartialFixture f("partial-full");
    requireOk(runBuild(f.request).status);
    f.leaveWorkerState();

    f.request.project.plan.floors[0].openings[0].offset += 0.1;
    f.request.full = true;
    const BuildReport forced = runBuild(f.request);
    requireOk(forced.status);
    REQUIRE(forced.rebuiltFloors.empty());
    REQUIRE(f.sentPartial().is_null());
    REQUIRE(schemaProblem("build-report.schema.json", nlohmann::json::parse(readTextFile(f.buildFolder() / "build.json"))).empty());

    f.leaveWorkerState();
    f.request.full = false;
    const BuildReport same = runBuild(f.request);
    requireOk(same.status);
    REQUIRE(same.rebuiltFloors.empty());
    REQUIRE(f.sentPartial().is_null());
}

TEST_CASE("a partial build the worker refuses is built in full at once", "[core][build][partial][run]") {
    PartialFixture f("partial-refused", "refuse_partial");
    requireOk(runBuild(f.request).status);
    f.leaveWorkerState();

    f.request.project.plan.floors[0].openings[0].offset += 0.1;
    const BuildReport report = runBuild(f.request);
    requireOk(report.status);
    REQUIRE(report.rebuiltFloors.empty());
    REQUIRE(report.fullBuildReason.find("partial") != std::string::npos);
    REQUIRE(f.sentPartial().is_null());
    REQUIRE(readBuildPrints(f.buildFolder()));
}

TEST_CASE("a build that fails leaves no prints, so the next one builds everything", "[core][build][partial][run]") {
    PartialFixture f("partial-failed", "fail");
    const BuildReport report = runBuild(f.request);
    REQUIRE_FALSE(report.status.ok());
    REQUIRE_FALSE(readBuildPrints(f.buildFolder()));
}

TEST_CASE("a changed worker script changes the shared print so the build is made again", "[core][build][partial][worker]") {
    TempDir tmp("partial-worker");
    const fs::path scripts = tmp.path() / "blender";
    fs::create_directories(scripts / "plynth" / "building");
    fs::create_directories(scripts / "tests");
    std::ofstream(scripts / "plynth_worker.py") << "run()\n";
    std::ofstream(scripts / "plynth" / "building" / "walls.py") << "def walls(): pass\n";
    const std::string first = workerCodeHash(scripts);
    REQUIRE(first.size() == 16);
    REQUIRE(workerCodeHash(scripts) == first);

    // Files that are not worker code change nothing.
    std::ofstream(scripts / "tests" / "test_walls.py") << "x = 1\n";
    std::ofstream(scripts / "plynth" / "notes.txt") << "x\n";
    REQUIRE(workerCodeHash(scripts) == first);

    const Json job = sampleJob();
    const BuildPrints before = buildPrintsOf(job, "5.2.0", first);
    std::ofstream(scripts / "plynth" / "building" / "walls.py", std::ios::trunc) << "def walls(): return 1\n";
    const std::string second = workerCodeHash(scripts);
    REQUIRE(second != first);
    const BuildPrints after = buildPrintsOf(job, "5.2.0", second);
    REQUIRE(after.shared != before.shared);
    REQUIRE(after.floors == before.floors);

    // A new worker file counts too, and no folder gives no hash.
    std::ofstream(scripts / "plynth" / "building" / "roofs.py") << "pass\n";
    REQUIRE(workerCodeHash(scripts) != second);
    REQUIRE(workerCodeHash({}).empty());
    REQUIRE(workerCodeHash(tmp.path() / "missing").empty());
}

TEST_CASE("prints left by 0.5.5, with the old version, are not read", "[core][build][partial][worker]") {
    TempDir tmp("partial-055");
    std::ofstream(tmp.path() / "build-prints.json")
        << R"({"format":"plynth-build-prints","version":2,"job_id":"a","blender_version":"","shared":"x","floors":[]})";
    REQUIRE_FALSE(readBuildPrints(tmp.path()));
}
