#include "ObjectFixtures.h"

#include <plynth/core/PlanObjects.h>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace plynth;
using namespace plynth::test;

TEST_CASE("object kinds have names that read back", "[core][objects]") {
    for (int i = static_cast<int>(ObjectKind::Point); i <= static_cast<int>(ObjectKind::Shell); ++i) {
        const ObjectKind kind = static_cast<ObjectKind>(i);
        const std::string_view name = objectKindName(kind);
        INFO(name);
        REQUIRE(!name.empty());
        REQUIRE(objectKindFromName(name) == kind);
    }
    REQUIRE(objectKindName(ObjectKind::LightStrip) == "light_strip");
    REQUIRE(objectKindName(ObjectKind::SlatScreen) == "slat_screen");
    REQUIRE_FALSE(objectKindFromName("sofa").has_value());
}

TEST_CASE("findObject names the kind and the floor", "[core][objects]") {
    Project p = objectsProject();
    REQUIRE(findObject(p.plan, "w1") == ref(ObjectKind::Wall, "w1"));
    REQUIRE(findObject(p.plan, "o1") == ref(ObjectKind::Opening, "o1"));
    REQUIRE(findObject(p.plan, "i2") == ref(ObjectKind::Item, "i2"));
    REQUIRE(findObject(p.plan, "r2") == ref(ObjectKind::Room, "r2"));
    REQUIRE(findObject(p.plan, "l1") == ref(ObjectKind::Light, "l1"));
    REQUIRE(findObject(p.plan, "ss1") == ref(ObjectKind::Site, "ss1"));
    REQUIRE(findObject(p.plan, "g1") == ref(ObjectKind::Site, "g1"));
    REQUIRE_FALSE(findObject(p.plan, "nothing").has_value());
    REQUIRE_FALSE(findObject(p.plan, "").has_value());
}

TEST_CASE("a rectangle takes the walls that lie wholly inside it", "[core][objects]") {
    Project p = objectsProject();
    const std::vector<ObjectRef> all = objectsInRect(p.plan, "f1", {{-1.0, -1.0}, {7.0, 5.0}});
    // Every point in the rectangle is used by a wall; p9, the fence and the lawn lie outside it.
    const std::vector<ObjectRef> want = {ref(ObjectKind::Wall, "w1"), ref(ObjectKind::Wall, "w2"), ref(ObjectKind::Wall, "w3"),
                                         ref(ObjectKind::Wall, "w4"), ref(ObjectKind::Wall, "w5"), ref(ObjectKind::Wall, "w6"),
                                         ref(ObjectKind::Wall, "w7"), ref(ObjectKind::Room, "r1"), ref(ObjectKind::Room, "r2"),
                                         ref(ObjectKind::Opening, "o1"), ref(ObjectKind::Item, "i1"), ref(ObjectKind::Item, "i2"),
                                         ref(ObjectKind::Light, "l1")};
    REQUIRE(all == want);

    const std::vector<ObjectRef> left = objectsInRect(p.plan, "f1", {{-0.5, -0.5}, {3.5, 4.5}});
    const std::vector<ObjectRef> wantLeft = {ref(ObjectKind::Wall, "w1"), ref(ObjectKind::Wall, "w5"), ref(ObjectKind::Wall, "w6"),
                                             ref(ObjectKind::Wall, "w7"), ref(ObjectKind::Room, "r1"), ref(ObjectKind::Opening, "o1"),
                                             ref(ObjectKind::Item, "i1"), ref(ObjectKind::Item, "i2")};
    REQUIRE(left == wantLeft);
}

TEST_CASE("a rectangle takes its edges and its corners in any order", "[core][objects]") {
    Project p = objectsProject();
    const std::vector<ObjectRef> exact = objectsInRect(p.plan, "f1", {{0.0, 0.0}, {3.0, 4.0}});
    const std::vector<ObjectRef> swapped = objectsInRect(p.plan, "f1", {{3.0, 4.0}, {0.0, 0.0}});
    REQUIRE(exact == swapped);
    REQUIRE(exact.size() == 8);
    REQUIRE(exact.front() == ref(ObjectKind::Wall, "w1"));
}

TEST_CASE("a point is listed only when no listed wall uses it", "[core][objects]") {
    Project p = objectsProject();
    const std::vector<ObjectRef> corner = objectsInRect(p.plan, "f1", {{-0.5, -0.5}, {0.5, 0.5}});
    REQUIRE(corner == std::vector<ObjectRef>{ref(ObjectKind::Point, "p1")});
    const std::vector<ObjectRef> loose = objectsInRect(p.plan, "f1", {{7.5, 7.5}, {8.5, 8.5}});
    REQUIRE(loose == std::vector<ObjectRef>{ref(ObjectKind::Point, "p9")});
}

TEST_CASE("an opening is taken by its span on its wall", "[core][objects]") {
    Project p = objectsProject();
    const std::vector<ObjectRef> span = objectsInRect(p.plan, "f1", {{1.0, -0.5}, {2.0, 0.5}});
    REQUIRE(span == std::vector<ObjectRef>{ref(ObjectKind::Opening, "o1")});
    const std::vector<ObjectRef> tooSmall = objectsInRect(p.plan, "f1", {{1.2, -0.5}, {2.0, 0.5}});
    REQUIRE(tooSmall.empty());
}

TEST_CASE("an item is taken by its turned footprint", "[core][objects]") {
    Project p = objectsProject();
    p.plan.floors[0].items.pop_back();
    Item& chair = p.plan.floors[0].items[0];
    chair.size = {0.6, 0.6, 0.9};
    REQUIRE(objectsInRect(p.plan, "f1", {{1.1, 1.6}, {1.9, 2.4}}).size() == 1);
    chair.rotation = 45.0;
    REQUIRE(objectsInRect(p.plan, "f1", {{1.1, 1.6}, {1.9, 2.4}}).empty());
    REQUIRE(objectsInRect(p.plan, "f1", {{1.0, 1.5}, {2.0, 2.5}}).size() == 1);
}

TEST_CASE("site objects count only on the ground level floor", "[core][objects]") {
    Project p = objectsProject();
    addSecondFloor(p);
    const std::vector<ObjectRef> ground = objectsInRect(p.plan, "f1", {{-1.0, -1.0}, {11.0, 9.0}});
    REQUIRE(ground.size() >= 3);
    REQUIRE(ground[ground.size() - 2] == ref(ObjectKind::Site, "sb1"));
    REQUIRE(ground.back() == ref(ObjectKind::Site, "ss1"));
    const std::vector<ObjectRef> upstairs = objectsInRect(p.plan, "f2", {{-1.0, -1.0}, {11.0, 9.0}});
    REQUIRE(upstairs.empty());
    REQUIRE(objectsOnFloor(p.plan, "f2").empty());
    REQUIRE(objectsInRect(p.plan, "nope", {{-1.0, -1.0}, {11.0, 9.0}}).empty());

    p.plan.groundFloor = "f2";
    REQUIRE(objectsInRect(p.plan, "f1", {{-1.0, -1.0}, {11.0, 9.0}}).back().kind != ObjectKind::Site);
    const std::vector<ObjectRef> nowGround = objectsOnFloor(p.plan, "f2");
    REQUIRE(nowGround.size() == 2);
    REQUIRE(nowGround.back().floor == "f2");
}

TEST_CASE("select all lists every object in order", "[core][objects]") {
    Project p = objectsProject();
    const std::vector<ObjectRef> all = objectsOnFloor(p.plan, "f1");
    const std::vector<ObjectRef> want = {ref(ObjectKind::Point, "p9"), ref(ObjectKind::Wall, "w1"), ref(ObjectKind::Wall, "w2"),
                                         ref(ObjectKind::Wall, "w3"), ref(ObjectKind::Wall, "w4"), ref(ObjectKind::Wall, "w5"),
                                         ref(ObjectKind::Wall, "w6"), ref(ObjectKind::Wall, "w7"), ref(ObjectKind::Room, "r1"),
                                         ref(ObjectKind::Room, "r2"), ref(ObjectKind::Opening, "o1"), ref(ObjectKind::Item, "i1"),
                                         ref(ObjectKind::Item, "i2"), ref(ObjectKind::Light, "l1"), ref(ObjectKind::Site, "sb1"),
                                         ref(ObjectKind::Site, "ss1")};
    REQUIRE(all == want);
}

TEST_CASE("an object label is a short name, never an id", "[core][objects]") {
    Project p = objectsProject();
    Floor& f = p.plan.floors[0];
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Wall, "w1")) == "Wall");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Opening, "o1")) == "Door");
    f.openings[0].type = OpeningType::Window;
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Opening, "o1")) == "Window");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Item, "i1")) == "Oak chair");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Room, "r1")) == "Bedroom");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Room, "r2")) == "Bedroom 2");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Light, "l1")) == "Ceiling light");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Site, "ss1")) == "Lawn");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Site, "sb1")) == "Fence");
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Site, "g1")) == "Gate");

    LightStrip strip;
    strip.id = "ls1";
    strip.points = {{1.0, 1.0}, {2.0, 1.0}};
    f.lightStrips.push_back(strip);
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::LightStrip, "ls1")) == "Cove strip");
    Deck deck;
    deck.id = "dk1";
    deck.outline = {{0.0, 6.0}, {1.0, 6.0}, {1.0, 7.0}};
    f.decks.push_back(deck);
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Deck, "dk1")) == "Deck");

    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Wall, "gone")).empty());
    REQUIRE(objectLabel(p.plan, ref(ObjectKind::Wall, "w1", "nofloor")).empty());
}
