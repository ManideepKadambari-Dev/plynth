#include "CatalogSupport.h"
#include "SymbolDrawing.h"
#include "TestSupport.h"

#include <plynth/core/Command.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/catalog/SymbolAssets.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/RailingCommands.h>
#include <plynth/core/commands/StairCommands.h>
#include <plynth/core/commands/SymbolCommands.h>
#include <plynth/core/detection/PlanSymbols.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A project with two floors, so a stair on the first one has a floor to climb to.
Project twoFloorProject()
{
    Project p = makeNewProject();
    AddFloorCommand add("Upstairs");
    requireOk(add.apply(p));
    return p;
}

// Proposals as detection would give them, with an asset on the bed.
SymbolProposals sampleProposals()
{
    SymbolProposals s;
    s.pixelsPerMetre = 100.0;
    s.imageWidth = 800;
    s.imageHeight = 600;
    ProposedFurniture bed;
    bed.kind = "bed";
    bed.symbol = "bed_double";
    bed.centre = {2.0, 3.0};
    bed.width = 1.6;
    bed.depth = 2.0;
    bed.height = 0.5;
    bed.rotation = 90.0;
    bed.score = 0.9;
    bed.asset = "bed_01";
    ProposedFurniture sofa = bed;
    sofa.kind = "sofa";
    sofa.symbol = "sofa_two";
    sofa.centre = {5.0, 1.0};
    sofa.asset.clear();
    ProposedFurniture footprint = bed;
    footprint.kind = std::string(kFootprintKind);
    footprint.symbol.clear();
    footprint.centre = {6.0, 4.0};
    footprint.asset.clear();
    s.furniture = {bed, sofa, footprint};
    ProposedRailing rail;
    rail.points = {{1.0, 1.0}, {1.0, 0.0}, {4.0, 0.0}};
    rail.height = 1.1;
    rail.score = 0.8;
    s.railings = {rail};
    ProposedStair stair;
    stair.start = {7.0, 2.0};
    stair.rotation = 180.0;
    stair.width = 1.0;
    stair.length = 2.7;
    stair.treads = 11;
    stair.going = 0.27;
    stair.score = 0.9;
    s.stairs = {stair};
    return s;
}

// Writes an asset's info.json again with another size and indexes it.
void measure(TestLibrary& lib, const std::string& id, AssetSize size)
{
    AssetInfo info = readAssetInfo(lib.paths.assetItems / id / "info.json", id).info;
    info.size = size;
    requireOk(writeAssetInfo(lib.paths.assetItems / id / "info.json", info));
    requireOk(lib.catalog->indexAsset(info));
}

}

TEST_CASE("ApplySymbolsCommand adds items, railings and stairs", "[core][command][symbols]") {
    Project p = twoFloorProject();
    ApplySymbolsCommand c("f1", sampleProposals());
    REQUIRE(c.name() == "Accept symbols");
    REQUIRE(c.itemIds().empty());
    const Project before = p;

    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.items.size() == 1);
    REQUIRE(f.items[0].asset == "bed_01");
    REQUIRE(f.items[0].x == Approx(2.0));
    REQUIRE(f.items[0].y == Approx(3.0));
    REQUIRE(f.items[0].rotation == Approx(90.0));
    REQUIRE(f.items[0].size == ItemSize{1.6, 2.0, 0.5});
    REQUIRE(f.railings.size() == 1);
    REQUIRE(f.railings[0].points.size() == 3);
    REQUIRE(f.railings[0].height == Approx(1.1));
    REQUIRE(f.railings[0].style == "posts_rails");
    REQUIRE_FALSE(f.railings[0].host);
    REQUIRE(f.stairs.size() == 1);
    REQUIRE(f.stairs[0].x == Approx(7.0));
    REQUIRE(f.stairs[0].y == Approx(2.0));
    REQUIRE(f.stairs[0].rotation == Approx(180.0));
    REQUIRE(f.stairs[0].width == Approx(1.0));
    REQUIRE(f.stairs[0].type == "straight");
    REQUIRE(c.itemIds().size() == 1);
    REQUIRE(c.railingIds().size() == 1);
    REQUIRE(c.stairIds().size() == 1);
    REQUIRE(c.skippedFurniture() == 2);
    REQUIRE(c.skippedRailings() == 0);
    REQUIRE(c.skippedStairs() == 0);
    REQUIRE(c.floorId() == "f1");
    REQUIRE(c.changes() == (Change::Items | Change::Stairs | Change::Outdoor));
    const Project after = p;

    c.undo(p);
    REQUIRE(p == before);
    requireOk(c.apply(p));
    REQUIRE(p == after);
}

TEST_CASE("ApplySymbolsCommand makes the same things as placing by hand", "[core][command][symbols]") {
    Project accepted = twoFloorProject();
    ApplySymbolsCommand c("f1", sampleProposals());
    requireOk(c.apply(accepted));

    Project byHand = twoFloorProject();
    Item item;
    item.asset = "bed_01";
    item.x = 2.0;
    item.y = 3.0;
    item.rotation = 90.0;
    item.size = {1.6, 2.0, 0.5};
    PlaceItemCommand place("f1", item);
    requireOk(place.apply(byHand));
    Railing railing;
    railing.points = {{1.0, 1.0}, {1.0, 0.0}, {4.0, 0.0}};
    railing.height = 1.1;
    AddRailingCommand rail("f1", railing);
    requireOk(rail.apply(byHand));
    Stair stair;
    stair.x = 7.0;
    stair.y = 2.0;
    stair.rotation = 180.0;
    stair.width = 1.0;
    AddStairCommand add("f1", stair);
    requireOk(add.apply(byHand));
    REQUIRE(accepted == byHand);
}

TEST_CASE("ApplySymbolsCommand works through the command stack", "[core][command][symbols]") {
    Project p = twoFloorProject();
    const Project before = p;
    CommandStack stack;
    requireOk(stack.push(std::make_unique<ApplySymbolsCommand>("f1", sampleProposals()), p));
    const Project after = p;
    REQUIRE(after.plan.floors[0].items.size() == 1);
    stack.undo(p);
    REQUIRE(p == before);
    requireOk(stack.redo(p));
    REQUIRE(p == after);
}

TEST_CASE("ApplySymbolsCommand skips what is unticked or already there", "[core][command][symbols]") {
    SECTION("an unticked proposal") {
        Project p = twoFloorProject();
        SymbolProposals s = sampleProposals();
        s.furniture[0].accepted = false;
        s.stairs[0].accepted = false;
        ApplySymbolsCommand c("f1", s);
        requireOk(c.apply(p));
        REQUIRE(p.plan.floors[0].items.empty());
        REQUIRE(p.plan.floors[0].stairs.empty());
        REQUIRE(p.plan.floors[0].railings.size() == 1);
        REQUIRE(c.skippedStairs() == 1);
    }
    SECTION("accepting twice adds nothing the second time") {
        Project p = twoFloorProject();
        ApplySymbolsCommand first("f1", sampleProposals());
        requireOk(first.apply(p));
        const Project once = p;
        ApplySymbolsCommand second("f1", sampleProposals());
        const Status s = second.apply(p);
        REQUIRE(s.code == ErrorCode::AlreadyExists);
        REQUIRE(p == once);
    }
    SECTION("a proposal with no asset is skipped, not guessed") {
        Project p = twoFloorProject();
        SymbolProposals s = sampleProposals();
        s.furniture[0].asset.clear();
        s.railings.clear();
        s.stairs.clear();
        ApplySymbolsCommand c("f1", s);
        REQUIRE(c.apply(p).code == ErrorCode::AlreadyExists);
    }
    SECTION("a footprint given an asset by the user is placed") {
        Project p = twoFloorProject();
        SymbolProposals s = sampleProposals();
        s.furniture[2].asset = "box_01";
        ApplySymbolsCommand c("f1", s);
        requireOk(c.apply(p));
        REQUIRE(p.plan.floors[0].items.size() == 2);
    }
}

TEST_CASE("ApplySymbolsCommand refuses what it cannot take", "[core][command][symbols]") {
    Project p = twoFloorProject();
    const Project before = p;
    SECTION("an unknown floor") {
        ApplySymbolsCommand c("nope", sampleProposals());
        REQUIRE(c.apply(p).code == ErrorCode::NotFound);
    }
    SECTION("proposals with an error status") {
        SymbolProposals s = sampleProposals();
        s.status = fail(ErrorCode::ImageError, "Bad image.");
        ApplySymbolsCommand c("f1", s);
        REQUIRE(c.apply(p).code == ErrorCode::InvalidValue);
    }
    SECTION("cancelled proposals") {
        SymbolProposals s = sampleProposals();
        s.cancelled = true;
        ApplySymbolsCommand c("f1", s);
        REQUIRE(c.apply(p).code == ErrorCode::InvalidValue);
    }
    SECTION("a railing with one point") {
        SymbolProposals s = sampleProposals();
        s.railings[0].points.resize(1);
        ApplySymbolsCommand c("f1", s);
        REQUIRE(c.apply(p).code == ErrorCode::InvalidValue);
    }
    SECTION("a size that is not a number") {
        SymbolProposals s = sampleProposals();
        s.furniture[0].width = std::nan("");
        ApplySymbolsCommand c("f1", s);
        REQUIRE(c.apply(p).code == ErrorCode::InvalidValue);
    }
    REQUIRE(p == before);
}

TEST_CASE("a stair on the top floor is skipped as it is when placed by hand", "[core][command][symbols]") {
    Project p = twoFloorProject();
    ApplySymbolsCommand c("f2", sampleProposals());
    requireOk(c.apply(p));
    REQUIRE(c.skippedStairs() == 1);
    REQUIRE(p.plan.floors[1].stairs.empty());
}

TEST_CASE("ApplySymbolsCommand moves proposals by the floor's image offset", "[core][command][symbols]") {
    Project p = twoFloorProject();
    p.plan.floors[0].imageOffset = {1.5, -0.5};
    SymbolProposals s = sampleProposals();
    s.pixelsPerMetre = 100.0;
    ApplySymbolsCommand c("f1", s);
    requireOk(c.apply(p));
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.items[0].x == Approx(3.5));
    REQUIRE(f.items[0].y == Approx(2.5));
    REQUIRE(f.railings[0].points[0].x == Approx(2.5));
    REQUIRE(f.stairs[0].x == Approx(8.5));
}

TEST_CASE("markExistingSymbols compares with the floor", "[core][symbols][existing]") {
    Floor floor;
    floor.id = "f1";
    Item item;
    item.id = "i1";
    item.asset = "bed_01";
    item.x = 2.1;
    item.y = 3.1;
    item.size = {1.6, 2.0, 0.5};
    floor.items = {item};
    Railing rail;
    rail.id = "ra1";
    rail.points = {{1.0, 1.0}, {1.0, 0.0}, {4.0, 0.0}};
    floor.railings = {rail};
    Stair stair;
    stair.id = "s1";
    stair.x = 7.2;
    stair.y = 2.1;
    floor.stairs = {stair};

    SymbolProposals s = sampleProposals();
    markExistingSymbols(floor, s);
    REQUIRE(s.furniture[0].state == ProposalState::Existing);
    REQUIRE(s.furniture[1].state == ProposalState::New);
    REQUIRE(s.railings[0].state == ProposalState::Existing);
    REQUIRE(s.stairs[0].state == ProposalState::Existing);
    const SymbolCounts counts = countSymbols(s);
    REQUIRE(counts.furniture == 3);
    REQUIRE(counts.newFurniture == 2);
    REQUIRE(counts.footprints == 1);
    REQUIRE(counts.railings == 1);
    REQUIRE(counts.newRailings == 0);
    REQUIRE(counts.newStairs == 0);

    SECTION("a longer railing is new") {
        s.railings[0].points.push_back({4.0, 3.0});
        markExistingSymbols(floor, s);
        REQUIRE(s.railings[0].state == ProposalState::New);
    }
    SECTION("states are worked out again each time") {
        floor.items.clear();
        markExistingSymbols(floor, s);
        REQUIRE(s.furniture[0].state == ProposalState::New);
    }
}

TEST_CASE("symbolsOnPlan shifts every position and keeps the rest", "[core][symbols][offset]") {
    Floor floor;
    floor.imageOffset = {2.0, 1.0};
    const SymbolProposals detected = sampleProposals();
    const SymbolProposals moved = symbolsOnPlan(floor, detected);
    REQUIRE(moved.furniture[0].centre.x == Approx(4.0));
    REQUIRE(moved.furniture[0].centre.y == Approx(4.0));
    REQUIRE(moved.furniture[0].width == detected.furniture[0].width);
    REQUIRE(moved.railings[0].points[2].x == Approx(6.0));
    REQUIRE(moved.stairs[0].start.y == Approx(3.0));
    REQUIRE(moved.stairs[0].rotation == detected.stairs[0].rotation);
    floor.imageOffset = {};
    REQUIRE(symbolsOnPlan(floor, detected).furniture == detected.furniture);
}

TEST_CASE("checkSymbolProposals names the first broken rule", "[core][symbols]") {
    REQUIRE(checkSymbolProposals(sampleProposals()).ok());
    SymbolProposals s = sampleProposals();
    s.furniture[0].depth = 0.0;
    REQUIRE(checkSymbolProposals(s).code == ErrorCode::InvalidValue);
    s = sampleProposals();
    s.furniture[0].kind.clear();
    REQUIRE(checkSymbolProposals(s).code == ErrorCode::InvalidValue);
    s = sampleProposals();
    s.railings[0].height = 0.0;
    REQUIRE(checkSymbolProposals(s).code == ErrorCode::InvalidValue);
    s = sampleProposals();
    s.stairs[0].width = -1.0;
    REQUIRE(checkSymbolProposals(s).code == ErrorCode::InvalidValue);
}

TEST_CASE("symbols found in a drawn plan are accepted into the floor", "[core][command][symbols][plan]") {
    GrayImage img = whiteCanvas(1000, 800);
    roomWalls(img, 0.5, 3.0, 7.5, 7.0);
    thinLine(img, 2.0, 2.9, 2.0, 1.0);
    thinLine(img, 2.0, 1.0, 5.0, 1.0);
    thinLine(img, 5.0, 1.0, 5.0, 2.9);
    stairSymbol(img, 6.5, 3.5, 0.0, 1.0, 9, 0.27, true);
    drawSymbol(img, "sofa_three", 3.5, 6.4, 2.2, 0.9, 180.0);
    SymbolParams params;
    params.footprints = false;
    SymbolProposals found = detectSymbols(img, kPpm, params);
    requireOk(found.status);
    REQUIRE(found.furniture.size() == 1);
    REQUIRE(found.railings.size() == 1);
    REQUIRE(found.stairs.size() == 1);

    // Pick a library asset for the sofa.
    TestLibrary lib("symbol-accept");
    lib.add("sofa_a", "Sofa A", {"sofa"});
    measure(lib, "sofa_a", {2.0, 0.9, 0.8});
    REQUIRE(assignSymbolAssets(*lib.catalog, found) == 1);
    REQUIRE(found.furniture[0].asset == "sofa_a");

    Project p = twoFloorProject();
    p.plan.floors[0].items.clear();
    ApplySymbolsCommand c("f1", found);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.items.size() == 1);
    REQUIRE(f.items[0].asset == "sofa_a");
    REQUIRE(f.items[0].size == ItemSize{2.0, 0.9, 0.8});
    REQUIRE(f.items[0].x == Approx(3.5).margin(0.08));
    REQUIRE(f.railings.size() == 1);
    REQUIRE(f.stairs.size() == 1);
    REQUIRE(f.stairs[0].x == Approx(6.5).margin(0.1));

    // Finding the same plan again after accepting proposes nothing new.
    SymbolProposals again = detectSymbols(img, kPpm, params);
    ApplySymbolsCommand second("f1", again);
    REQUIRE(second.apply(p).code == ErrorCode::AlreadyExists);
}

TEST_CASE("assignSymbolAssets picks the closest asset of the matching kind", "[core][catalog][symbols]") {
    TestLibrary lib("symbol-assets");
    lib.add("bed_small", "Small bed", {"bed"});
    lib.add("bed_big", "Big bed", {"bed"});
    lib.add("sofa_a", "Sofa", {"sofa"});
    lib.add("hob", "Gas stove", {"appliance"});
    lib.add("cold", "Fridge freezer", {"appliance"}, {"kitchen"});
    lib.add("lamp", "Lamp", {"lamp"});
    lib.add("broken_bed", "Broken bed", {"bed"});
    lib.add("flat_bed", "Unmeasured bed", {"bed"});
    measure(lib, "bed_small", {0.95, 2.0, 0.5});
    measure(lib, "bed_big", {1.8, 2.1, 0.55});
    measure(lib, "sofa_a", {2.2, 0.95, 0.8});
    measure(lib, "hob", {0.6, 0.6, 0.9});
    measure(lib, "cold", {0.7, 0.7, 1.8});
    measure(lib, "flat_bed", {0.0, 0.0, 0.0});
    std::filesystem::remove(lib.paths.assetItems / "broken_bed" / "asset.blend");
    lib.catalog->rescan();

    SymbolProposals s;
    const auto piece = [](std::string kind, double w, double d) {
        ProposedFurniture f;
        f.kind = std::move(kind);
        f.centre = {1.0, 1.0};
        f.width = w;
        f.depth = d;
        f.height = 0.4;
        return f;
    };
    s.furniture = {piece("bed", 1.0, 1.95), piece("bed", 1.7, 2.0), piece("sofa", 2.0, 0.9), piece("stove", 0.6, 0.6),
                   piece("fridge", 0.6, 0.65), piece("toilet", 0.4, 0.7), piece(std::string(kFootprintKind), 1.0, 1.0)};
    s.furniture[2].asset = "kept";

    REQUIRE(assignSymbolAssets(*lib.catalog, s) == 4);
    REQUIRE(s.furniture[0].asset == "bed_small");
    REQUIRE(s.furniture[0].width == Approx(0.95));
    REQUIRE(s.furniture[0].height == Approx(0.5));
    REQUIRE(s.furniture[1].asset == "bed_big");
    REQUIRE(s.furniture[2].asset == "kept");
    REQUIRE(s.furniture[3].asset == "hob");
    REQUIRE(s.furniture[4].asset == "cold");
    REQUIRE(s.furniture[5].asset.empty());
    REQUIRE(s.furniture[5].width == Approx(0.4));
    REQUIRE(s.furniture[6].asset.empty());
    REQUIRE(countSymbols(s).furnitureWithAsset == 5);
}

TEST_CASE("symbolAssetRule names a category for every kind of the set", "[core][catalog][symbols]") {
    for (const std::string& kind : symbolKinds()) {
        INFO(kind);
        const std::optional<SymbolAssetRule> rule = symbolAssetRule(kind);
        REQUIRE(rule);
        REQUIRE_FALSE(rule->category.empty());
        const auto categories = builtInCategories();
        const bool known = std::any_of(categories.begin(), categories.end(), [&](const CategoryEntry& c) { return c.id == rule->category; });
        REQUIRE(known);
    }
    REQUIRE_FALSE(symbolAssetRule(kFootprintKind));
    REQUIRE_FALSE(symbolAssetRule("spaceship"));
}
