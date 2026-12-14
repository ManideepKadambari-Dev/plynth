#pragma once

#include "Status.h"

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The choices a user makes to keep an engine export light (issues 249, 252, 258 and 124). Every one is off by
// default and changes nothing then: textures keep their full size, lights keep today's values, nothing is culled
// and no far version is made for a plain export (a send to Unreal Engine makes one, see FarProxyBudget). They are part of the game budget (ExportBudget.h) and are saved in project.json
// "budget" only when they are not at their defaults. Nothing here is engine specific.

// Issue 249: a largest texture size for the textures that only one kind of part uses. The kinds are the ones the
// parts file names (exporting/part_kinds.py).
inline constexpr std::string_view kPartTextureKinds[] = {"item", "door", "window", "railing", "stair", "part"};

// The kind set dressing had before 0.6.0 removed it. A saved size for it is dropped when the project is read.
inline constexpr std::string_view kRemovedDressingKind = "dressing";

// True for a kind of part a texture size can be set for.
bool isPartTextureKind(std::string_view kind);

struct PartTextureBudget {
    // Kind of part to the largest side of its textures, a power of two. A kind that is not in the map keeps full size.
    std::map<std::string, int> sizes;
    // Catalog material ids that are hero surfaces: their textures never get a part cap, nor the small item cap.
    std::vector<std::string> heroMaterials;
    // The engine imports the textures of capped part kinds with mipmaps and streaming on.
    bool streaming = false;

    bool isDefault() const { return sizes.empty() && heroMaterials.empty() && !streaming; }
    bool operator==(const PartTextureBudget&) const = default;
};

// Issue 295: what a light is for. A main light lights the room, a task light lights a place in it (a lamp, a wall
// light), an accent light only shows: a cove, a shelf strip, a step light, a soffit edge. In an Unreal Engine send an
// accent light is glow only (its strip or fitting glows and no real light is made) unless it asks for a real light.
enum class LightRole { Main, Task, Accent };

// "main", "task" and "accent".
std::string_view lightRoleName(LightRole role);
std::optional<LightRole> lightRoleFromName(std::string_view name);

// Issue 252: lights. Off, lights keep today's shadows and range. On, every light casts shadows only when the
// project default or its own choice says so, its range is fitted to its room, and a room holds at most
// shadowLightsPerRoom lights that cast shadows (the loudest keep them, the rest are listed in the report).
// role and realLight (issue 295) count whether the budget is on or not: they change what an Unreal Engine send makes.
struct LightChoice {
    std::optional<bool> shadow; // empty: the project default
    std::optional<double> range; // metres; empty: fitted to the room when the project fits ranges
    std::optional<LightRole> role; // empty: the role its kind gives (LightBudgetPlan.h defaultLightRole)
    std::optional<bool> realLight; // empty: a real light for a main or task light, glow only for an accent light

    bool isDefault() const { return !shadow && !range && !role && !realLight; }
    bool operator==(const LightChoice&) const = default;
};

inline constexpr double kMinLightRange = 0.5;
inline constexpr double kMaxLightRange = 500.0;
// A fitted range never goes below this many metres, so a light in a small room still reaches its walls.
inline constexpr double kMinFittedRange = 1.0;

struct LightBudget {
    bool enabled = false;
    bool shadows = false;                      // the project default for a light without its own choice
    bool fitRange = true;                      // lights without their own range get one fitted to their room
    std::optional<int> shadowLightsPerRoom;    // empty: no limit
    std::map<std::string, LightChoice> perLight; // by the light's plan id (a marker, a strip, a fixture set or a lamp item)

    bool isDefault() const { return *this == LightBudget{}; }
    bool operator==(const LightBudget&) const = default;
};

// Issue 258: small props stop drawing beyond a distance. Props are sorted into size classes by their largest side.
struct CullClass {
    std::string name;
    double maxSide = 0.0;  // metres; the class holds props up to this size
    double distance = 0.0; // metres; 0 means this class is never culled

    bool operator==(const CullClass&) const = default;
};

inline constexpr double kMinCullDistance = 1.0;
inline constexpr double kMaxCullDistance = 10000.0;

struct CullBudget {
    bool enabled = false;
    // Class name ("tiny", "small", "medium") to its distance in metres, 0 for never. A class not in the map takes
    // its default (cullClasses).
    std::map<std::string, double> distances;

    bool isDefault() const { return *this == CullBudget{}; }
    bool operator==(const CullBudget&) const = default;
};

// The size classes with the distances the budget gives them, smallest first: tiny up to 0.15 m (default 10 m),
// small up to 0.5 m (25 m), medium up to 1.5 m (60 m). Bigger props are never culled. Empty when the budget is off.
std::vector<CullClass> cullClasses(const CullBudget& budget);

// True for the name of a size class.
bool isCullClassName(std::string_view name);

// The distance for a prop whose largest side is largestSide metres: the first class that holds it, or empty when
// the budget is off, no class holds it or its class is never culled.
std::optional<double> cullDistanceFor(const CullBudget& budget, double largestSide);

// Issue 124: one merged mesh with one baked texture per building, for long distances.
inline constexpr int kDefaultFarTextureSize = 1024;
inline constexpr int kDefaultFarTriangles = 3000;
inline constexpr double kDefaultFarDistance = 200.0;
inline constexpr int kMinFarTextureSize = 128;
inline constexpr int kMaxFarTextureSize = 8192;
inline constexpr int kMinFarTriangles = 100;
inline constexpr int kMaxFarTriangles = 200000;
inline constexpr double kMinFarDistance = 10.0;
inline constexpr double kMaxFarDistance = 100000.0;

// enabled only counts once the user has chosen (chosen is true): a choice left alone is off for plain exports and on
// for Unreal link sends, so a project that never touched it gets the far version in Unreal and its plain exports stay
// as they were. A saved off stays off everywhere. enabledFor gives the answer for one kind of export.
struct FarProxyBudget {
    bool enabled = false;
    bool chosen = false;
    int textureSize = kDefaultFarTextureSize;  // the baked texture's side in pixels, a power of two
    int triangles = kDefaultFarTriangles;      // the most triangles the far mesh holds
    double distance = kDefaultFarDistance;     // metres from where the engine swaps to it

    bool enabledFor(bool unrealSend) const { return chosen ? enabled : unrealSend; }
    bool isDefault() const { return *this == FarProxyBudget{}; }
    bool operator==(const FarProxyBudget&) const = default;
};

// Checks each choice. InvalidValue with one plain sentence for the first that is out of range.
Status checkPartTextureBudget(const PartTextureBudget& budget);
Status checkLightBudget(const LightBudget& budget);
Status checkCullBudget(const CullBudget& budget);
Status checkFarProxyBudget(const FarProxyBudget& budget);

// The JSON forms, as written in project.json "budget" under "part_textures", "light_budget", "cull" and
// "far_proxy". The writers return null for a choice at its defaults, so a project without them reads and writes
// as before. The readers refuse a wrong type or an out of range value with one plain sentence.
Json partTextureBudgetToJson(const PartTextureBudget& budget);
Json lightBudgetToJson(const LightBudget& budget);
Json cullBudgetToJson(const CullBudget& budget);
Json farProxyBudgetToJson(const FarProxyBudget& budget);

Status partTextureBudgetFromJson(const Json& json, PartTextureBudget& out);
Status lightBudgetFromJson(const Json& json, LightBudget& out);
Status cullBudgetFromJson(const Json& json, CullBudget& out);
Status farProxyBudgetFromJson(const Json& json, FarProxyBudget& out);

}
