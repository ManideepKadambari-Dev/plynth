#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/MaterialDefaults.h>
#include <plynth/core/Materials.h>
#include <plynth/core/commands/MaterialCommands.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// The square project with a deck dk1 east of it, no materials of its own, and deck_boards as the deck default.
Project deckProject()
{
    Project p = squareProjectWithWalls();
    Deck deck;
    deck.id = "dk1";
    deck.outline = {{4.1, 0.0}, {7.0, 0.0}, {7.0, 2.0}, {4.1, 2.0}};
    p.plan.floors[0].decks.push_back(deck);
    setMaterialDefault(p.settings.materials, Surface::Deck, std::string("deck_boards"));
    return p;
}

// Says whether a list holds a text.
bool holds(const std::vector<std::string>& list, const std::string& text)
{
    return std::find(list.begin(), list.end(), text) != list.end();
}

}

TEST_CASE("a deck and its skirt are material targets", "[decks][materials]")
{
    const Project p = deckProject();
    const MaterialTargetParse floor = parseMaterialTarget(p.plan, "dk1");
    requireOk(floor.status);
    CHECK(floor.target.kind == MaterialTarget::Kind::Deck);
    CHECK(floor.target.object == "dk1");

    const MaterialTargetParse skirt = parseMaterialTarget(p.plan, "dk1.skirt");
    requireOk(skirt.status);
    CHECK(skirt.target.kind == MaterialTarget::Kind::DeckSkirt);
    CHECK(skirt.target.object == "dk1");

    const MaterialTargetParse missing = parseMaterialTarget(p.plan, "dk9");
    CHECK(missing.status.code == ErrorCode::NotFound);
    CHECK(missing.status.message == "There is no deck dk9.");
    CHECK(parseMaterialTarget(p.plan, "dk9.skirt").status.message == "There is no deck dk9.");
    CHECK_FALSE(parseMaterialTarget(p.plan, "dk1.top").status.ok());
}

TEST_CASE("a deck target shows its own material, then the deck default", "[decks][materials]")
{
    Project p = deckProject();
    MaterialTarget floor{MaterialTarget::Kind::Deck, "dk1"};
    MaterialTarget skirt{MaterialTarget::Kind::DeckSkirt, "dk1"};
    CHECK(materialAt(p, floor).material == std::optional<std::string>("deck_boards"));
    CHECK(materialAt(p, floor).origin == MaterialOrigin::Default);
    CHECK(materialAt(p, skirt).origin == MaterialOrigin::Default);

    p.plan.floors[0].decks[0].skirtMaterial = "painted_wood";
    const ResolvedMaterial own = materialAt(p, skirt);
    CHECK(own.material == std::optional<std::string>("painted_wood"));
    CHECK(own.origin == MaterialOrigin::Deck);
    CHECK(own.from == "dk1");
    CHECK(materialOriginName(own.origin) == "deck");
    CHECK(materialAt(p, floor).material == std::optional<std::string>("deck_boards"));

    CHECK_FALSE(materialAt(p, MaterialTarget{MaterialTarget::Kind::Deck, "dk9"}).material);
}

TEST_CASE("makeMaterialCommand sets and clears a deck's materials with undo", "[decks][materials][commands]")
{
    Project p = deckProject();
    const Project before = p;
    std::unique_ptr<Command> floor = makeMaterialCommand(p.plan, {MaterialTarget::Kind::Deck, "dk1"}, "red_brick");
    REQUIRE(floor != nullptr);
    requireOk(floor->apply(p));
    requirePlanValid(p.plan);
    CHECK(p.plan.floors[0].decks[0].material == std::optional<std::string>("red_brick"));
    CHECK_FALSE(p.plan.floors[0].decks[0].skirtMaterial);
    CHECK(floor->changes() == Change::Outdoor);
    floor->undo(p);
    CHECK(p.plan == before.plan);

    std::unique_ptr<Command> skirt = makeMaterialCommand(p.plan, {MaterialTarget::Kind::DeckSkirt, "dk1"}, "painted_wood");
    REQUIRE(skirt != nullptr);
    requireOk(skirt->apply(p));
    CHECK(p.plan.floors[0].decks[0].skirtMaterial == std::optional<std::string>("painted_wood"));
    CHECK_FALSE(p.plan.floors[0].decks[0].material);
    std::unique_ptr<Command> clear = makeMaterialCommand(p.plan, {MaterialTarget::Kind::DeckSkirt, "dk1"}, std::nullopt);
    requireOk(clear->apply(p));
    CHECK(p.plan == before.plan);

    std::unique_ptr<Command> bad = makeMaterialCommand(p.plan, {MaterialTarget::Kind::Deck, "dk1"}, "red brick");
    REQUIRE(bad != nullptr);
    CHECK(bad->apply(p).code == ErrorCode::InvalidValue);
    CHECK(p.plan == before.plan);

    CHECK(makeMaterialCommand(p.plan, {MaterialTarget::Kind::Deck, "dk9"}, "red_brick") == nullptr);
}

TEST_CASE("makeMaterialCommand picks the command of every other target", "[materials][commands]")
{
    Project p = deckProject();
    MaterialTarget wall{MaterialTarget::Kind::Wall, "w1"};
    wall.wallFace = WallFace::Outside;
    std::unique_ptr<Command> onWall = makeMaterialCommand(p.plan, wall, "red_brick");
    REQUIRE(onWall != nullptr);
    requireOk(onWall->apply(p));
    CHECK(p.plan.floors[0].walls[0].materialOutside == std::optional<std::string>("red_brick"));

    MaterialTarget fallback{MaterialTarget::Kind::Default};
    fallback.surface = Surface::Deck;
    std::unique_ptr<Command> onDefault = makeMaterialCommand(p.plan, fallback, "concrete");
    REQUIRE(onDefault != nullptr);
    requireOk(onDefault->apply(p));
    CHECK(materialDefault(p.settings.materials, Surface::Deck) == std::optional<std::string>("concrete"));

    CHECK(makeMaterialCommand(p.plan, {MaterialTarget::Kind::Wall, "w9"}, "red_brick") == nullptr);
    CHECK(makeMaterialCommand(p.plan, {MaterialTarget::Kind::Room, "r9"}, "red_brick") == nullptr);
    CHECK(makeMaterialCommand(p.plan, {MaterialTarget::Kind::Stair, "s9"}, "red_brick") == nullptr);
    CHECK(makeMaterialCommand(p.plan, {MaterialTarget::Kind::Roof, "rf9"}, "red_brick") == nullptr);
}

TEST_CASE("materialsUsed takes deck materials only where a deck uses them", "[decks][materials]")
{
    Project plain = squareProjectWithWalls();
    setMaterialDefault(plain.settings.materials, Surface::Deck, std::string("deck_boards"));
    CHECK_FALSE(holds(materialsUsed(plain), "deck_boards"));

    Project p = deckProject();
    CHECK(holds(materialsUsed(p), "deck_boards"));
    p.plan.floors[0].decks[0].skirtMaterial = "cedar_skirt";
    CHECK(holds(materialsUsed(p), "cedar_skirt"));
    p.plan.floors[0].decks[0].skirt = false;
    CHECK_FALSE(holds(materialsUsed(p), "cedar_skirt"));
}
