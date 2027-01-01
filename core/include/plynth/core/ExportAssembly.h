#pragma once

#include "BuildGeometry.h"
#include "BuildJob.h"
#include "Export.h"
#include "GameplayData.h"
#include "Kit.h"
#include "Project.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

struct LightBudgetPlan;

using Json = nlohmann::ordered_json;

// The export assembly (Unreal 2.0, issues 238 to 241): one engine neutral file that says how a building is put
// together from the meshes, materials and textures an export wrote. Core writes it next to the other export files as
// <Stem>_assembly.json (schema/export-assembly.schema.json); an engine link reads it and builds its own form, a
// Blueprint in Unreal, so a later Unity link reads the same file. Metres, Z up, in the building frame like the
// placements files; the Unreal side converts with the placements file's to_unreal.
//
// meshes: every mesh file entry the building uses, by id, with its role, the file inside the export folder, the
// asset name and folder it gets in the engine, the hash of its data, whether it changed since the last good send,
// whether it is translucent, its slot names and the collision it carries. The ids of kit meshes are "kit:<piece id>".
// materials and textures: every entry of the materials file and every texture file with its hash and changed flag.
// components: what the building holds, in the order the engine makes them. Each has a unique name, which is also
// its component name in the engine, and a group (shell, openings or props) that the send checkboxes pick by.
//   mesh       one static mesh component: mesh, materials, transform, custom data, distances
//   instanced  copies of one mesh: mesh, materials (the override list), instances with a transform and custom data each
//   door, window  an opening with its leaf mesh, hinge point and open angle
//   light      a point, spot or rect light with real light values
//   spline     a closed or open line of points (the footprint for PCG)
//   marker     a point with a direction (the front door for PCG)
// "changed" comes from the last good send (EngineLink.h readSentRecord): everything is changed when there is none.

inline constexpr std::string_view kExportAssemblySuffix = "_assembly.json";
inline constexpr std::string_view kExportAssemblyFormat = "plynth-export-assembly";
inline constexpr int kExportAssemblyVersion = 1;

enum class AssemblyMeshRole { Shell, Part, Opening, Kit, Library, Far, Exterior }; // "shell", "part", "opening", "kit", "library", "far", "exterior"
enum class AssemblyCollision { Ucx, Box, Convex, None };                 // "ucx", "box", "convex", "none"
enum class AssemblyComponentKind { Mesh, Instanced, Door, Window, Light, Spline, Marker };
enum class AssemblyLightKind { Point, Spot, Rect };                      // "point", "spot", "rect"

std::string_view assemblyMeshRoleName(AssemblyMeshRole role);
std::optional<AssemblyMeshRole> assemblyMeshRoleFromName(std::string_view name);
std::string_view assemblyCollisionName(AssemblyCollision collision);
std::optional<AssemblyCollision> assemblyCollisionFromName(std::string_view name);
std::string_view assemblyComponentKindName(AssemblyComponentKind kind);
std::optional<AssemblyComponentKind> assemblyComponentKindFromName(std::string_view name);
std::string_view assemblyLightKindName(AssemblyLightKind kind);
std::optional<AssemblyLightKind> assemblyLightKindFromName(std::string_view name);

struct AssemblyMesh {
    std::string id;                    // for example "shell_f1", "kit:Wall_300x300x20_a1b2c3d4e5f6"
    AssemblyMeshRole role = AssemblyMeshRole::Shell;
    std::string file;                  // inside the export folder, for example "Shell/SM_My_Flat_Shell_f1.fbx"
    std::string asset;                 // the engine asset name, for example "SM_My_Flat_Shell_f1"
    std::string folder;                // inside the building's content folder, for example "Meshes/Shell"
    std::string hash;                  // 40 lower case hex digits (SHA-1 of the mesh data)
    bool changed = true;
    bool translucent = false;
    std::vector<std::string> slotNames;
    AssemblyCollision collision = AssemblyCollision::None;

    bool operator==(const AssemblyMesh&) const = default;
};

struct AssemblyMaterial {
    std::string key;   // the materials file entry's key, for example "brick_red"
    std::string hash;
    bool changed = true;

    bool operator==(const AssemblyMaterial&) const = default;
};

struct AssemblyTexture {
    std::string file;  // inside the export folder, for example "Textures/T_brick_red_C.png"
    std::string hash;
    bool changed = true;

    bool operator==(const AssemblyTexture&) const = default;
};

// {"location": [x, y, z], "rotation_z_degrees": r, "rotation": [x, y, z] degrees for tilted items, "scale": [x, y, z]}.
// rotation is written only when set; scale is written always.
struct AssemblyTransform {
    Vec3 location;
    double rotationZDegrees = 0.0;
    std::optional<Vec3> rotation;
    Vec3 scale{1.0, 1.0, 1.0};

    bool operator==(const AssemblyTransform&) const = default;
};

struct AssemblyInstance {
    AssemblyTransform transform;
    std::vector<double> customData; // tint R, G, B, wear, dirt (issue 245); empty for none

    bool operator==(const AssemblyInstance&) const = default;
};

struct AssemblyComponent {
    std::string name;                  // unique; the component's name in the engine
    AssemblyComponentKind kind = AssemblyComponentKind::Mesh;
    // "shell", "openings" or "props", the send checkboxes. A shell mesh of a building whose inside was set apart (issue 123) is
    // "shell_inside" or "shell_outside", and the mesh of the outside only version (issue 256) is "exterior"; those three are
    // sent with the shell. Empty only for a spline or marker.
    std::string group;
    std::vector<std::string> tags;

    // Mesh and Instanced.
    std::string mesh;                  // an AssemblyMesh id
    std::vector<std::string> materials; // materials file keys per slot; empty text keeps the mesh's own slot material
    std::vector<double> customData;    // Mesh only: five values as AssemblyInstance::customData
    double maxDistance = 0.0;          // metres, 0 for none (issues 124 and 258)
    double minDistance = 0.0;
    std::vector<AssemblyInstance> instances; // Instanced only

    // Mesh, Door, Window, Light and Marker.
    AssemblyTransform transform;

    // Door and Window.
    std::string opening;               // the opening's plan id
    std::string leafMesh;              // an AssemblyMesh id; empty when the opening has no moving leaf mesh
    Vec3 hinge;
    double openAngle = 90.0;           // degrees

    // Light.
    AssemblyLightKind light = AssemblyLightKind::Point;
    double intensityLm = 0.0;
    std::array<double, 3> color{1.0, 1.0, 1.0};
    double radius = 0.0;               // metres
    bool castShadows = true;
    std::array<double, 2> rectSize{0.5, 0.5};   // Rect: width and height in metres ("rect_size")
    std::array<double, 2> coneAngles{20.0, 40.0}; // Spot: inner and outer cone half angles in degrees ("cone_angles")
    // Issue 294, point and spot: the size of the bulb in metres ("source_radius", "soft_source_radius" and, for a tube
    // along the light's forward axis, "source_length"), each written only when above 0.
    double sourceRadius = 0.0;
    double softSourceRadius = 0.0;
    double sourceLength = 0.0;
    std::string fixture;               // the plan item id of the fixture the light belongs to, or empty
    // 0.6.1 (issue 299), written only when set: the IES profile that shapes the light ("ies"; its file is IES/<ies>.ies
    // beside the assembly) and whether the profile gives its brightness instead of intensityLm ("ies_brightness").
    std::string ies;
    bool iesBrightness = false;

    // Spline.
    std::vector<Vec3> points;
    bool closed = false;

    bool operator==(const AssemblyComponent&) const = default;
};

// What the project's game budget allows, for the engine side to enforce (issue 252). Missing values are null.
// makeExportAssembly fills it from project.settings.budget: lights from ExportBudget::lights, shadowedLights from
// ExportBudget::shadowLights; budgets stays empty (written as null) when neither is set.
struct AssemblyBudgets {
    std::optional<int> lights;
    std::optional<int> shadowedLights;

    bool operator==(const AssemblyBudgets&) const = default;
};

// Issue 295. The glow of a glow only light strip: no light component is made for it, and its glowing face (the
// material on the slot Light_Strip, by its materials file key; empty when the export has none) gives its light
// instead, at nits candela per square metre of real lumens (LightOutput.h glowNits). The engine scales it like the
// lights. File form {"light", "material", "nits"}.
struct AssemblyGlow {
    std::string light;
    std::string material;
    double nits = 0.0;

    bool operator==(const AssemblyGlow&) const = default;
};

struct ExportAssembly {
    std::string building;              // exportFileStem of the project name
    std::vector<AssemblyMesh> meshes;
    std::vector<AssemblyMaterial> materials;
    std::vector<AssemblyTexture> textures;
    std::vector<AssemblyComponent> components;
    std::vector<std::string> tags;     // "Plynth.Building", style tags
    std::optional<AssemblyBudgets> budgets;
    // Issue 295: the glow only strips, in the order they were met; "glow", written only when not empty.
    std::vector<AssemblyGlow> glow;
    // Issue 281: the most lights casting shadows whose reach holds one place, at worst; "shadow_overlap", written
    // always, read as 0 when missing. Virtual Shadow Maps draw at most 16 on one pixel.
    int shadowOverlap = 0;

    bool operator==(const ExportAssembly&) const = default;
};

// Works out the assembly of an export from its report (the meshes it wrote with their hashes, slot names and
// collision, the materials file, the parts, instances and openings files, the written textures), the kit and the
// project, which must hold the plan the export was built from. Meshes are listed by role:
//   shell    every mesh of every group file that is not a parts file, id "shell_<mesh name without SM_>", folder
//            "Meshes/Shell", one "Shell_<suffix>" mesh component each (the suffix is the mesh name without SM_ and the
//            building's name, "Main" when nothing is left), group "shell"
//   part     a Plynth-made part model written once (a record with a "model" object in the parts file), id
//            "part_<kind>_<hash6>", folder "Meshes/Parts"; one component "Part_<hash6>_0", a mesh component for a
//            single copy and an instanced one for several, group "props", tags "Plynth.Part" and "Part.Kind:<kind>"
//   library  a library asset and variant the parts file places, id "library:<asset>[:<variant>]". Its "file" is not a
//            file of the export (it reads "Library/<mesh>.fbx"): the engine finds the mesh through the library
//            manifest by the component's tags "Library.Asset:<asset>" and "Library.Variant:<variant>". One instanced
//            component "Lib_<asset>_<variant or 0>", group "props", tag "Plynth.Library"
//   opening  the door leaves and window sashes that swing, id "opening_<mesh>", folder "Meshes/Openings"; one door or
//            window component each, "Door_<opening>" or "Window_<opening>", group "openings", transform at the hinge
//   exterior the meshes of the outside only version (issue 256), id "exterior_<mesh name without SM_>", one "Shell_<suffix>"
//            mesh component each, group "exterior", tag "Plynth.Exterior". Only when the export wrote it. The Unreal link puts
//            them in BP_<Building>_Exterior with the components that carry the tag "Plynth.Outside" (parts and library
//            assets made for the outside), the doors and windows without the tag "Plynth.Inside" (an opening in an inside
//            wall) and the footprint and front door
//   kit      every piece of the kit, id "kit:<piece id>", folder "Kit/<Kind>"; Kit_<piece id>_<m> instanced
//            components only when ExportKitReport::replacesWalls says the shell no longer holds the walls the kit
//            covers (placing them before would draw every wall twice)
// Light components come from the plan's light markers (point), light strips (rect, "rect_size" = piece length by strip width, turned about its facing so its width axis +Y runs along the piece) and downlights (spot, "cone_angles" = inner and outer half angles, the inner half the outer), a
// Footprint spline from the ground floor's slab outline and a FrontDoor marker from its first door with outside on
// one side. Transforms are in the building's frame: "rotation_z_degrees" is the yaw and "rotation" [roll, pitch, yaw]
// in degrees of R = Rz * Ry * Rx, so a light or marker looks along +X turned by it. Everything is "changed" until
// the engine link applies the sent record (EngineSync.h applyChangesToAssembly). Ids and names come from the plan ids, mesh names and hashes, so two exports of an
// unchanged building give the same assembly, and a hash changes only when a mesh's data does.
// assets is what the library says about each asset, so the lights of lamp assets (point, spot or rect) become light
// components too; without it only the plan's own lights do. lights is the light plan of the export (LightBudgetPlan.h,
// the export's ExportSettings::lights): each light takes its shadow and chosen range from it, and a glow only light
// gives a "glow" entry instead of components. Null or an empty plan keeps the shadows by kind.
ExportAssembly makeExportAssembly(const ExportReport& report, const ModularKit* kit, const Project& project,
                                  const BuildAssetSource& assets = BuildAssetSource{}, const LightBudgetPlan* lights = nullptr);

// What the native engine takes from the assembly rules without an export report: the light components (plan markers as
// point lights, strips as rect lights, downlights and lamp asset lights as spot, point or rect lights, each with the tags of
// its room), the Footprint spline and FrontDoor marker, the glow of glow only strips, the building's tags and the shadow
// overlap. stripMaterialKey is the key of the material on the Light_Strip slot, empty when there is none. Components are named
// as makeExportAssembly names them.
struct AssemblyExtras {
    std::vector<AssemblyComponent> components;
    std::vector<AssemblyGlow> glow;
    std::vector<std::string> tags;
    int shadowOverlap = 0;
};
AssemblyExtras makeAssemblyExtras(const Project& project, const BuildPlan& plan, const std::string& stripMaterialKey,
                                  const LightBudgetPlan* lights = nullptr);

// The tags of a door leaf or window sash that swings: "Plynth.Door" or "Plynth.Window" and, for a door, the tags of the
// two rooms it joins, front side first ("Room:<id>", "Room:Outside" for none, and "Room.<Type>"), so a game knows which
// rooms a door connects.
std::vector<std::string> openingPieceTags(const Plan& plan, const GameplayData& data, std::string_view opening, bool door);

// The most lights that cast shadows whose reach holds one place: what Virtual Shadow Maps draw on one pixel at worst.
int assemblyShadowOverlap(const ExportAssembly& assembly);

// The assembly in the form of schema/export-assembly.schema.json. Numbers are rounded to a micrometre.
Json exportAssemblyToJson(const ExportAssembly& assembly);

struct ExportAssemblyRead {
    Status status; // BadFile with the JSON pointer of the first bad value, UnsupportedVersion for a newer file
    ExportAssembly assembly;
};

// Reads the file form and checks it: unique mesh ids and component names, components that name a mesh that is in
// the list, groups that are shell, openings or props, hashes of 40 hex digits, unknown fields refused.
ExportAssemblyRead exportAssemblyFromJson(const Json& json);

// Writes the assembly to a file through a temporary file and a rename.
Status writeExportAssembly(const std::filesystem::path& file, const ExportAssembly& assembly);

// Reads and checks an assembly file. CannotRead or NotFound when it cannot be opened.
ExportAssemblyRead readExportAssembly(const std::filesystem::path& file);

}
