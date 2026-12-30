#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// The class of a material: what it is made of, not where it goes (groups say that). Engine links make one parent
// instance per class, so changing that one instance in the engine changes every material of the class (issue 71).
// Stored in a material's info.json as "class" (optional; MaterialInfo.h) and may be given in material.json.
enum class MaterialClass {
    Metal,    // "metal"
    Wood,     // "wood"
    Stone,    // "stone"
    Brick,    // "brick"
    Concrete, // "concrete"
    Plaster,  // "plaster": paint, render, stucco
    Ceramic,  // "ceramic": tiles, porcelain, clay roof tiles
    Glass,    // "glass"
    Fabric,   // "fabric": cloth, carpet, leather
    Plastic,  // "plastic": rubber, vinyl
    Ground,   // "ground": grass, soil, gravel
    Light,    // "light": surfaces that glow, such as light strips
    Other,    // "other"
};

// Every class in the order above.
std::span<const MaterialClass> allMaterialClasses();

// "metal" and back. Empty for an unknown name.
std::string_view materialClassName(MaterialClass value);
std::optional<MaterialClass> materialClassFromName(std::string_view name);

// The name for people and engine asset names: "Metal", "Wood" and so on.
std::string_view materialClassLabel(MaterialClass value);

// Works out a class from words, case ignored: first the tags; when none matches, the groups; when none matches,
// the words of the name (split on "_", "-" and spaces). Among the classes the words of one step match, the
// first in the order above wins, so "painted wood" is wood and "sand render" is plaster:
//   metal     metal steel iron aluminium aluminum brass copper chrome zinc bronze
//   wood      wood wooden oak pine walnut timber plank planks boards birch maple teak bamboo
//   stone     stone marble granite slate limestone sandstone pebble cobble
//   brick     brick bricks
//   concrete  concrete cement
//   plaster   plaster paint painted render stucco
//   ceramic   tile tiles ceramic porcelain clay terracotta
//   glass     glass
//   fabric    fabric cloth textile carpet rug leather velvet linen cotton wool
//   plastic   plastic rubber vinyl
//   ground    grass lawn soil dirt gravel mud sand ground
// Other when nothing matches.
MaterialClass guessMaterialClass(std::string_view name, const std::vector<std::string>& tags,
                                 const std::vector<std::string>& groups);

// The class of a neutral look by its surface name (build-materials surface): Glass glass, Handle metal,
// Light_Strip and Light_Bulb light, Ground ground, Paving stone, everything else other.
MaterialClass neutralSurfaceClass(std::string_view surface);

}
