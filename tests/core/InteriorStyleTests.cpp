#include "SchemaSupport.h"

#include <plynth/core/InteriorStyles.h>
#include <plynth/core/commands/InteriorStyleCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

using namespace plynth;

TEST_CASE("assets tagged with a style come first and the interior schema is valid", "[core][interiorstyle][contract433]")
{
    AssetChoice plain;
    plain.id = "chair";
    AssetChoice tagged;
    tagged.id = "gold_chair";
    tagged.tags = {"luxury"};
    const std::vector<AssetChoice> choices{plain, tagged};
    const std::vector<AssetChoice> ordered = assetsForStyle(choices, "luxury");
    REQUIRE(ordered.size() == 2);
    CHECK(ordered[0].id == "gold_chair");
    CHECK(assetsForStyle(choices, "shack") == choices);
    CHECK(assetsForStyle(choices, "") == choices);
    CHECK(interiorStyleFileName("plain") == "plain.interior.json");
    CHECK_FALSE(ApplyInteriorStyleCommand(std::nullopt, "plain").name().empty());

    const nlohmann::json style = nlohmann::json::parse(R"({"format": "plynth-interior", "version": 1, "id": "luxury",
        "name": "Luxury", "materials": {"floor": "oak_planks", "ceiling": "white_paint"},
        "false_ceiling": {"style": "cove", "drop": 0.3}, "fixtures": [{"kind": "downlight", "layout": "grid"}],
        "light_level": 1.0, "window_fill": null, "dressing_tags": ["luxury"]})");
    const std::string problem = test::schemaProblem("interior-style.schema.json", style);
    INFO(problem);
    CHECK(problem.empty());
    nlohmann::json bad = style;
    bad["surprise"] = 1;
    CHECK_FALSE(test::schemaProblem("interior-style.schema.json", bad).empty());
}
