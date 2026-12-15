#include "plynth/core/ExportJob.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/ExportFormat.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/MaterialSlots.h"
#include "plynth/core/Plan.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <limits>

namespace plynth {

namespace fs = std::filesystem;

// The hidden face gap stays below the thinnest slab, so the top and bottom of a slab never count as touching
// (issue 287).
static_assert(kHiddenFaceGap < kMinSlabThickness);

namespace {

// Base color pixels per metre below which a surface gets a warning.
constexpr double kLowTexelDensity = 256.0;

struct Problem {
    std::string where;
    std::string message;
};

// A field that must be there.
const Json& field(const Json& object, const char* key, const std::string& where)
{
    if (!object.is_object() || !object.contains(key)) throw Problem{where + "/" + key, std::string("Missing field \"") + key + "\"."};
    return object[key];
}

// A whole number of at least zero.
long long count(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_number_integer() || v.get<long long>() < 0) throw Problem{where + "/" + key, "Must be a whole number of at least 0."};
    return v.get<long long>();
}

// A required text.
std::string text(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_string()) throw Problem{where + "/" + key, "Must be text."};
    return v.get<std::string>();
}

// Says whether a name is a plain file name, with no folder in it.
bool isPlainFileName(const std::string& name)
{
    return !name.empty() && name.find('/') == std::string::npos && name.find('\\') == std::string::npos && name != "." &&
           name != "..";
}

// A file name with no folder in it.
std::string fileName(const Json& object, const char* key, const std::string& where)
{
    std::string name = text(object, key, where);
    if (!isPlainFileName(name)) throw Problem{where + "/" + key, "Must be a file name without a folder."};
    return name;
}

// Text, or null for an empty text.
std::string optionalText(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_null() && !v.is_string()) throw Problem{where + "/" + key, "Must be text or null."};
    return v.is_string() ? v.get<std::string>() : std::string();
}

// A list.
const Json& list(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_array()) throw Problem{where + "/" + key, "Must be a list."};
    return v;
}

// A true or false.
bool flag(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_boolean()) throw Problem{where + "/" + key, "Must be true or false."};
    return v.get<bool>();
}

// One mesh of a written file: name, slots, triangles and whether a slot is translucent.
ExportMeshOutput readMesh(const Json& object, const std::string& where)
{
    ExportMeshOutput mesh;
    mesh.name = text(object, "name", where);
    mesh.slotCount = static_cast<int>(count(object, "slots", where));
    mesh.triangles = count(object, "triangles", where);
    mesh.translucent = flag(object, "translucent", where);
    if (object.contains("floor")) mesh.floor = text(object, "floor", where);
    if (object.contains("floor_triangles")) {
        const Json& spread = object["floor_triangles"];
        if (!spread.is_object()) throw Problem{where + "/floor_triangles", "Must be an object."};
        for (const auto& [floor, triangles] : spread.items()) {
            if (!triangles.is_number_integer() || triangles.get<long long>() < 0) {
                throw Problem{where + "/floor_triangles", "Must map floors to whole numbers of at least 0."};
            }
            mesh.floorTriangles[floor] = triangles.get<long long>();
        }
    }
    if (object.contains("materials")) {
        for (const Json& name : list(object, "materials", where)) {
            if (!name.is_string()) throw Problem{where + "/materials", "Must be a list of text."};
            mesh.materials.push_back(name.get<std::string>());
        }
    }
    if (object.contains("hash")) mesh.hash = text(object, "hash", where);
    if (object.contains("slot_names")) {
        const Json& names = list(object, "slot_names", where);
        for (const Json& name : names) {
            if (!name.is_string()) throw Problem{where + "/slot_names", "Must be a list of text."};
            mesh.slotNames.push_back(name.get<std::string>());
        }
    }
    if (object.contains("collision")) {
        mesh.collision = text(object, "collision", where);
        if (mesh.collision != "ucx" && mesh.collision != "box" && mesh.collision != "convex" && mesh.collision != "none") {
            throw Problem{where + "/collision", "Must be ucx, box, convex or none."};
        }
    }
    if (object.contains("zone")) {
        mesh.zone = text(object, "zone", where);
        if (mesh.zone != "inside" && mesh.zone != "outside") throw Problem{where + "/zone", "Must be inside or outside."};
    }
    return mesh;
}

// An absolute path in the file form: UTF-8 with forward slashes.
std::string absolutePath(const fs::path& path)
{
    std::error_code ec;
    const fs::path full = fs::absolute(path, ec);
    return pathToUtf8(ec ? path : full);
}

// A path in the file form, or null when empty.
Json pathOrNull(const fs::path& path)
{
    return path.empty() ? Json(nullptr) : Json(absolutePath(path));
}

// [x, y, z].
Json xyz(const Vec3& p)
{
    return Json::array({p.x, p.y, p.z});
}

// [x, y].
Json xy(const Vec2& p)
{
    return Json::array({p.x, p.y});
}

// A list of [x, y].
Json xyList(const std::vector<Vec2>& points)
{
    Json list = Json::array();
    for (const Vec2& p : points) list.push_back(xy(p));
    return list;
}

// A list of [x, y, z].
Json xyzList(const std::vector<Vec3>& points)
{
    Json list = Json::array();
    for (const Vec3& p : points) list.push_back(xyz(p));
    return list;
}

// Text, or null for an empty text.
Json textOrNull(const std::string& value)
{
    return value.empty() ? Json(nullptr) : Json(value);
}

// A kit ring in the form of a build wall ring, with kit_cut on the faces that lie on a cut. A cut has no wall.
Json kitRingJson(const KitRing& ring)
{
    Json edges = Json::array();
    for (const KitEdge& e : ring.edges) {
        Json edge = Json::object();
        edge["wall"] = textOrNull(e.edge.wall);
        edge["side"] = e.edge.side ? Json(std::string(wallSideName(*e.edge.side))) : Json(nullptr);
        edge["room"] = textOrNull(e.edge.room);
        edge["material"] = textOrNull(e.material);
        edge["slot"] = e.slot;
        if (e.cut) edge["kit_cut"] = true;
        edges.push_back(std::move(edge));
    }
    Json json = Json::object();
    json["points"] = xyList(ring.points);
    json["edges"] = std::move(edges);
    if (!ring.slope.empty()) json["slope"] = xyList(ring.slope);
    return json;
}

// One opening of a kit piece in the form of a build opening.
Json kitOpeningJson(const KitOpening& k)
{
    const OpeningBuild& o = k.opening;
    const OpeningMaterialIds& ids = k.materials;
    Json json = Json::object();
    json["id"] = o.id;
    json["wall"] = o.wall;
    json["type"] = std::string(openingTypeName(o.type));
    json["shape"] = o.shape;
    json["width"] = o.width;
    json["height"] = o.height;
    json["sill"] = o.sill;
    json["hinge"] = std::string(hingeEndName(o.hinge));
    json["swing"] = std::string(wallSideName(o.swing));
    json["frame"] = o.frame ? Json(*o.frame) : Json(nullptr);
    json["centre"] = xy(o.centre);
    json["tangent"] = xy(o.tangent);
    json["right"] = xy(o.right);
    json["thickness"] = o.thickness;
    json["curved"] = o.curved;
    json["outline"] = xyList(o.outline);
    json["inner_outline"] = xyList(o.innerOutline);
    json["cutter"] = Json{{"right", xyzList(o.cutter.right)}, {"left", xyzList(o.cutter.left)}};
    json["threshold"] = xyList(o.threshold);
    json["materials"] = Json{{"reveal", textOrNull(ids.reveal)}, {"threshold", textOrNull(ids.threshold)}, {"door", textOrNull(ids.door)},
                             {"frame", textOrNull(ids.frame)},   {"glass", textOrNull(ids.glass)},         {"handle", textOrNull(ids.handle)}};
    const auto slot = [](const std::string& name, std::string_view fallback) { return name.empty() ? std::string(fallback) : name; };
    json["slots"] = Json{{"reveal", slot(ids.revealSlot, kExteriorWallSlot)}, {"threshold", slot(ids.thresholdSlot, kThresholdSlot)},
                         {"door", slot(ids.doorSlot, kDoorSlot)},             {"frame", slot(ids.frameSlot, kFrameSlot)},
                         {"glass", slot(ids.glassSlot, kGlassSlot)},          {"handle", slot(ids.handleSlot, kHandleSlot)}};
    if (k.asset) {
        Json asset = Json::object();
        asset["id"] = k.asset->asset;
        asset["location"] = Json::array({k.asset->location.x, k.asset->location.y, k.asset->location.z});
        asset["rotation_z"] = k.asset->rotationZ;
        asset["scale"] = Json::array({k.asset->scale.x, k.asset->scale.y, k.asset->scale.z});
        json["asset"] = std::move(asset);
    }
    return json;
}

// One kit piece in the form of the job's kitPiece definition.
Json kitPieceJson(const KitPiece& piece)
{
    Json solids = Json::array();
    for (const KitSolid& s : piece.solids) {
        Json holes = Json::array();
        for (const KitRing& h : s.holes) holes.push_back(kitRingJson(h));
        Json solid = Json::object();
        solid["height"] = s.height;
        if (s.bottom != 0.0) solid["bottom"] = s.bottom;
        solid["top_material"] = textOrNull(s.topMaterial);
        solid["top_slot"] = s.topSlot;
        solid["outline"] = kitRingJson(s.outline);
        solid["holes"] = std::move(holes);
        solids.push_back(std::move(solid));
    }
    Json openings = Json::array();
    Json fills = Json::array();
    for (const KitOpening& o : piece.openings) {
        openings.push_back(kitOpeningJson(o));
        if (o.fill) fills.push_back(o.opening.id);
    }
    Json collision = Json::array();
    for (const CollisionPiece& c : piece.collision) {
        collision.push_back(Json{{"outline", xyList(c.outline)}, {"bottom", c.bottom}, {"top", c.top}});
    }
    Json json = Json::object();
    json["id"] = piece.id;
    json["mesh"] = piece.mesh;
    json["kind"] = std::string(kitPieceKindName(piece.kind));
    json["wall_solids"] = std::move(solids);
    json["openings"] = std::move(openings);
    json["fills"] = std::move(fills);
    json["collision"] = std::move(collision);
    return json;
}

// One built material in the form of build/materials.json.
Json materialJson(const BuiltMaterial& m)
{
    Json json = Json::object();
    json["name"] = m.name;
    json["material"] = m.material.empty() ? Json(nullptr) : Json(m.material);
    json["surface"] = m.surface.empty() ? Json(nullptr) : Json(m.surface);
    if (!m.asset.empty()) json["asset"] = m.asset;
    if (!m.sourceName.empty()) json["source_name"] = m.sourceName;
    Json maps = Json::object();
    maps["base_color"] = absolutePath(m.baseColor);
    maps["normal"] = absolutePath(m.normal);
    maps["roughness"] = absolutePath(m.roughness);
    maps["metallic"] = absolutePath(m.metallic);
    maps["opacity"] = pathOrNull(m.opacity);
    maps["occlusion"] = pathOrNull(m.occlusion);
    json["maps"] = std::move(maps);
    json["alpha_mode"] = m.alphaMode == AlphaMode::Blend ? "blend" : "opaque";
    if (m.glass) json["glass"] = true;
    if (m.uvOffset) json["uv_offset"] = Json::array({(*m.uvOffset)[0], (*m.uvOffset)[1]});
    if (m.uvRotation) json["uv_rotation"] = *m.uvRotation;
    return json;
}

}

// "pass", "warning", "fail", "skipped" or "error".
std::string_view qualityStatusName(QualityStatus status)
{
    switch (status) {
    case QualityStatus::Pass: return "pass";
    case QualityStatus::Warning: return "warning";
    case QualityStatus::Fail: return "fail";
    case QualityStatus::Skipped: return "skipped";
    case QualityStatus::Error: return "error";
    }
    return "pass";
}

// The status with this name. Empty when unknown.
std::optional<QualityStatus> qualityStatusFromName(std::string_view name)
{
    for (const QualityStatus s : {QualityStatus::Pass, QualityStatus::Warning, QualityStatus::Fail, QualityStatus::Skipped,
                                  QualityStatus::Error}) {
        if (qualityStatusName(s) == name) return s;
    }
    return std::nullopt;
}

// "scene" or "file".
std::string_view qualityPhaseName(QualityPhase phase)
{
    return phase == QualityPhase::File ? "file" : "scene";
}

// The phase with this name. Empty when unknown.
std::optional<QualityPhase> qualityPhaseFromName(std::string_view name)
{
    if (name == "scene") return QualityPhase::Scene;
    if (name == "file") return QualityPhase::File;
    return std::nullopt;
}

// "plain" or "unreal".
std::string_view exportProfileName(ExportProfile profile)
{
    return profile == ExportProfile::Unreal ? "unreal" : "plain";
}

// The profile with this name. Empty when unknown.
std::optional<ExportProfile> exportProfileFromName(std::string_view name)
{
    if (name == "plain") return ExportProfile::Plain;
    if (name == "unreal") return ExportProfile::Unreal;
    return std::nullopt;
}

// The world bounds of every wall of the project.
std::optional<ExportBounds> expectedWallBounds(const Project& project)
{
    const std::vector<double> levels = floorElevations(project.plan);
    constexpr double inf = std::numeric_limits<double>::infinity();
    ExportBounds bounds{{inf, inf, inf}, {-inf, -inf, -inf}};
    bool any = false;
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        for (const WallSolid& solid : wallSolids(project.plan.floors[i])) {
            const double low = levels[i] + solid.bottom;
            const double high = levels[i] + solid.height;
            for (std::size_t i2 = 0; i2 < solid.outline.points.size(); ++i2) {
                const Vec2 p = solid.outline.points[i2];
                bounds.min = {std::min(bounds.min.x, p.x), std::min(bounds.min.y, p.y), std::min(bounds.min.z, low)};
                bounds.max = {std::max(bounds.max.x, p.x), std::max(bounds.max.y, p.y), std::max(bounds.max.z, high)};
                if (i2 < solid.outline.slope.size()) {
                    const Vec2 top{p.x + solid.outline.slope[i2].x * solid.height, p.y + solid.outline.slope[i2].y * solid.height};
                    bounds.min = {std::min(bounds.min.x, top.x), std::min(bounds.min.y, top.y), bounds.min.z};
                    bounds.max = {std::max(bounds.max.x, top.x), std::max(bounds.max.y, top.y), bounds.max.z};
                }
                any = true;
            }
        }
    }
    if (!any) return std::nullopt;
    return bounds;
}

// Makes the export job.
Json makeExportJob(const Project& project, const std::vector<ExportGroup>& groups,
                   const std::vector<BuiltMaterial>& materials, const ExportBuildState& build,
                   const ExportSettings& settings, const fs::path& projectFolder, const fs::path& stagingFolder,
                   std::string_view jobId, const fs::path& resultFile, const ModularKit* kit,
                   const std::map<std::string, TileSize>* tileSizes, const std::vector<PartSlot>* partSlots,
                   const std::vector<std::string>* translucentSlots)
{
    Json params = Json::object();
    Json info = Json::object();
    info["name"] = project.settings.name;
    info["folder"] = absolutePath(projectFolder);
    params["project"] = std::move(info);
    params["profile"] = std::string(exportProfileName(settings.profile));
    params["blend_file"] = absolutePath(projectFolder / pathFromUtf8("build") / pathFromUtf8("building.blend"));
    params["output_folder"] = absolutePath(stagingFolder);
    params["textures_folder"] = std::string(kExportTexturesFolder);

    Json groupList = Json::array();
    for (const ExportGroup& g : groups) {
        Json group = Json::object();
        group["id"] = g.id;
        group["file"] = g.file;
        group["kinds"] = g.kinds;
        group["ids"] = g.ids;
        if (!g.name.empty()) group["name"] = g.name;
        Json members = Json::array();
        for (const ExportMember& m : g.members) {
            members.push_back(Json{{"kind", m.kind}, {"id", m.id.empty() ? Json(nullptr) : Json(m.id)}});
        }
        group["members"] = std::move(members);
        group["rest"] = g.rest;
        groupList.push_back(std::move(group));
    }
    params["groups"] = std::move(groupList);
    // The kit belongs to the Unreal link, so a plain job never carries one.
    if (settings.profile == ExportProfile::Unreal && kit && !kit->pieces.empty()) {
        const BuildSettings kitBuild;
        Json pieces = Json::array();
        for (const KitPiece& piece : kit->pieces) pieces.push_back(kitPieceJson(piece));
        Json kitJson = Json::object();
        kitJson["file"] = exportFileStem(project.settings.name) + std::string(kKitFileSuffix);
        kitJson["fill_openings"] = kitBuild.fillOpenings;
        // The kit pieces follow the project's own bevel width when it has one, so they match the walls.
        const double kitBevel = project.settings.look.bevel.value_or(kitBuild.bevelWidth);
        kitJson["bevel"] = Json{{"width", kitBevel}, {"segments", kitBuild.bevelSegments}};
        kitJson["pieces"] = std::move(pieces);
        // The kinds of object the pieces replace: the worker leaves them out of the group files.
        kitJson["covers"] = kitCovers(*kit);
        // Of the stairs, only those the pieces hold.
        if (!kit->coveredStairs.empty()) kitJson["covers_ids"] = Json{{"stair", kit->coveredStairs}};
        // Where each piece goes, so the worker can put the glass of the pieces the building places into the building's
        // glass mesh (the Unreal link's glassTogether).
        Json placements = Json::array();
        for (const KitPlacement& placed : kit->placements) {
            Json entry = Json{{"piece", placed.piece}, {"floor", placed.floor}, {"wall", placed.wall}, {"location", xyz(placed.location)}, {"rotation_z", placed.rotationZ}};
            // The build slot on each generic slot of the piece, so the worker can join the placed pieces into the shell
            // with the materials they show (the Unreal link's mergeParts).
            if (!placed.slotNames.empty()) entry["slots"] = placed.slotNames;
            placements.push_back(std::move(entry));
        }
        kitJson["placements"] = std::move(placements);
        params["kit"] = std::move(kitJson);
    } else {
        params["kit"] = nullptr;
    }

    Json materialList = Json::array();
    for (const BuiltMaterial& m : materials) {
        Json entry = materialJson(m);
        if (m.tileSize) {
            entry["tile_size"] = Json{{"width", m.tileSize->width}, {"height", m.tileSize->height}};
        } else if (tileSizes && !m.material.empty()) {
            if (const auto tile = tileSizes->find(m.material); tile != tileSizes->end()) {
                entry["tile_size"] = Json{{"width", tile->second.width}, {"height", tile->second.height}};
            }
        }
        materialList.push_back(std::move(entry));
    }
    params["materials"] = std::move(materialList);
    if (partSlots && !partSlots->empty()) params["part_slots"] = partSlotsToJob(*partSlots);

    if (const std::optional<ExportBounds> bounds = expectedWallBounds(project)) {
        params["expected_bounds"] = Json{{"min", xyz(bounds->min)}, {"max", xyz(bounds->max)}};
    } else {
        params["expected_bounds"] = nullptr;
    }

    Json problems = Json::array();
    for (const BuildProblem& p : build.problems) problems.push_back(buildProblemToJson(p));
    params["build"] = Json{{"report_found", build.reportFound}, {"plan_changed", build.planChanged}, {"problems", std::move(problems)}};

    params["limits"] = Json{{"object_triangles", kObjectTriangleWarning},
                            {"total_triangles", kTotalTriangleWarning},
                            {"low_texel_density", kLowTexelDensity},
                            {"texel_warning_ratio", kTexelWarningRatio},
                            {"texel_fail_ratio", kTexelFailRatio},
                            {"bounds_tolerance", kBoundsTolerance},
                            {"hidden_face_gap", kHiddenFaceGap}};
    const ExportShaping& shaping = settings.shaping;
    Json floors = Json::array();
    const std::vector<double> levels = floorElevations(project.plan);
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        const Floor& floor = project.plan.floors[i];
        floors.push_back(Json{{"id", floor.id}, {"bottom", levels[i]}, {"top", levels[i] + floor.ceilingHeight}});
    }
    Json translucent = Json::array();
    if (translucentSlots) {
        for (const std::string& slot : *translucentSlots) translucent.push_back(slot);
    }
    params["shaping"] = Json{{"remove_hidden_faces", shaping.removeHiddenFaces},
                             {"instances", shaping.instances},
                             {"split_by_floor", shaping.splitByFloor},
                             {"translucent_apart", shaping.translucentApart},
                             {"max_mesh_slots", shaping.maxMeshSlots},
                             {"pack_orm", shaping.packOrm},
                             {"instances_file", shaping.instances ? Json(exportFileStem(project.settings.name) + std::string(kInstancesFileSuffix))
                                                                  : Json(nullptr)},
                             {"floors", std::move(floors)},
                             {"translucent_slots", std::move(translucent)}};
    // The quality target's switches, written only when they differ from the full target's, so a job without a
    // target stays as it was.
    const ExportShaping plainShaping;
    if (shaping.nanite != plainShaping.nanite) params["shaping"]["nanite"] = shaping.nanite;
    if (shaping.lodCount != plainShaping.lodCount) params["shaping"]["lod_count"] = shaping.lodCount;
    if (shaping.collision != plainShaping.collision) params["shaping"]["collision"] = shaping.collision;
    if (!shaping.extras.empty()) params["shaping"]["extras"] = shaping.extras;
    if (shaping.partsApart) {
        params["shaping"]["parts_apart"] = true;
        params["shaping"]["parts_file"] = exportFileStem(project.settings.name) + std::string(kPartsDataSuffix);
    }
    if (!shaping.libraryMaterials.empty()) params["shaping"]["library_materials"] = shaping.libraryMaterials;
    if (!shaping.lighten) params["shaping"]["lighten"] = false;
    if (!shaping.shareRepeats) params["shaping"]["share_repeats"] = false;
    if (shaping.atlas) params["shaping"]["atlas"] = true;
    if (shaping.trimSheet) params["shaping"]["trim_sheet"] = true;
    if (shaping.bakeWear) params["shaping"]["bake_wear"] = true;
    if (shaping.splitInterior) params["shaping"]["split_interior"] = true;
    if (shaping.glassTogether) params["shaping"]["glass_together"] = true;
    if (shaping.surfacesApart) params["shaping"]["surfaces_apart"] = true;
    if (shaping.mergeParts) params["shaping"]["merge_parts"] = true;
    if (shaping.exteriorOnly) params["shaping"]["exterior_only"] = true;
    if (shaping.fakeInteriors) {
        const bool folder = !shaping.fakeInteriorsFolder.empty();
        params["shaping"]["fake_interiors"] = Json{{"source", folder ? "folder" : "rooms"},
                                                   {"folder", folder ? Json(shaping.fakeInteriorsFolder) : Json(nullptr)},
                                                   {"cell", shaping.fakeInteriorsCell}};
    }
    const auto cap = [](const std::optional<int>& size) { return size ? Json(*size) : Json(nullptr); };
    params["texture_budget"] = Json{{"max_size", cap(settings.budget.textureSize)},
                                    {"small_item_max_size", cap(settings.budget.smallItemTextureSize)},
                                    {"small_item_size", kSmallItemSize}};
    // Issues 249, 252, 258 and 124. Each is written only when the user turned it on, so a job without them is as before.
    const PartTextureBudget& partTextures = settings.budget.partTextures;
    if (!partTextures.sizes.empty()) {
        Json sizes = Json::object();
        for (const auto& [kind, size] : partTextures.sizes) sizes[kind] = size;
        params["texture_budget"]["part_max_size"] = std::move(sizes);
    }
    if (!partTextures.heroMaterials.empty()) params["texture_budget"]["hero_materials"] = partTextures.heroMaterials;
    if (partTextures.streaming && !partTextures.sizes.empty()) params["texture_budget"]["part_streaming"] = true;
    if (settings.lights.enabled) params["light_budget"] = lightBudgetPlanToJob(settings.lights);
    if (const std::vector<CullClass> classes = cullClasses(settings.budget.cull); !classes.empty()) {
        Json list = Json::array();
        for (const CullClass& c : classes) list.push_back(Json{{"name", c.name}, {"max_side", c.maxSide}, {"distance", c.distance}});
        params["cull"] = Json{{"classes", std::move(list)}};
    }
    if (settings.budget.farProxy.enabledFor(settings.profile == ExportProfile::Unreal)) {
        const std::string stem = exportFileStem(project.settings.name);
        params["far_proxy"] = Json{{"file", stem + std::string(kFarFileSuffix)},
                                   {"texture", stem + std::string(kFarTextureSuffix)},
                                   {"texture_size", settings.budget.farProxy.textureSize},
                                   {"triangles", settings.budget.farProxy.triangles},
                                   {"distance", settings.budget.farProxy.distance}};
    }
    params["force"] = settings.force;
    params["write"] = settings.write;
    if (settings.format != kFbxFormatId) params["format"] = settings.format;
    if (settings.embedTextures) params["embed_textures"] = true;
    if (settings.lodGroups) params["lod_groups"] = true;
    if (settings.reuse) {
        params["reuse"] = Json{{"folder", pathToUtf8(settings.reuse->folder)},
                               {"files", settings.reuse->files},
                               {"textures", settings.reuse->textures}};
    }
    return makeBlenderJob(kExportTask, jobId, resultFile, std::move(params));
}

// Reads the result of an export job.
ExportWorkerOutput readExportResult(const Json& result, std::string_view jobId)
{
    ExportWorkerOutput out;
    out.header = readBlenderResultHeader(result, kExportTask, jobId);
    if (!out.header.status.ok()) return out;
    try {
        const Json& output = field(result, "output", "");
        if (!output.is_object()) throw Problem{"/output", "Must be an object."};
        const Json& written = field(output, "written", "/output");
        if (!written.is_boolean()) throw Problem{"/output/written", "Must be true or false."};
        out.written = written.get<bool>();

        const Json& files = list(output, "files", "/output");
        for (std::size_t i = 0; i < files.size(); ++i) {
            const std::string where = "/output/files/" + std::to_string(i);
            ExportFileOutput file;
            file.group = text(files[i], "group", where);
            file.file = fileName(files[i], "file", where);
            file.objects = count(files[i], "objects", where);
            file.triangles = count(files[i], "triangles", where);
            if (files[i].contains("slots")) file.slotCount = static_cast<int>(count(files[i], "slots", where));
            if (files[i].contains("role")) {
                file.role = text(files[i], "role", where);
                if (file.role != "parts") throw Problem{where + "/role", "Must be parts."};
            }
            if (files[i].contains("hash")) file.hash = text(files[i], "hash", where);
            if (files[i].contains("reused")) file.reused = flag(files[i], "reused", where);
            if (files[i].contains("meshes")) {
                const Json& meshes = list(files[i], "meshes", where);
                for (std::size_t k = 0; k < meshes.size(); ++k) file.meshes.push_back(readMesh(meshes[k], where + "/meshes/" + std::to_string(k)));
            }
            out.files.push_back(std::move(file));
        }
        if (output.contains("empty_groups")) {
            const Json& empty = list(output, "empty_groups", "/output");
            for (std::size_t i = 0; i < empty.size(); ++i) {
                if (!empty[i].is_string()) throw Problem{"/output/empty_groups/" + std::to_string(i), "Must be text."};
                out.emptyGroups.push_back(empty[i].get<std::string>());
            }
        }
        if (output.contains("part_slots")) {
            const Json& used = list(output, "part_slots", "/output");
            for (std::size_t i = 0; i < used.size(); ++i) {
                const std::string where = "/output/part_slots/" + std::to_string(i);
                UsedPartSlot slot;
                slot.name = text(used[i], "name", where);
                slot.base = text(used[i], "base", where);
                slot.object = text(used[i], "object", where);
                out.partSlots.push_back(std::move(slot));
            }
        }
        if (output.contains("lightmap_uvs") && output["lightmap_uvs"].is_object()) {
            out.lightmapMeshes = count(output["lightmap_uvs"], "meshes", "/output/lightmap_uvs");
        }
        if (output.contains("lods") && output["lods"].is_object()) {
            out.lodMeshes = count(output["lods"], "meshes", "/output/lods");
            out.lodFiles = list(output["lods"], "files", "/output/lods").size();
            if (output["lods"].contains("level_triangles")) {
                const Json& levels = list(output["lods"], "level_triangles", "/output/lods");
                for (std::size_t i = 0; i < levels.size(); ++i) {
                    if (!levels[i].is_number_integer() || levels[i].get<long long>() < 0) {
                        throw Problem{"/output/lods/level_triangles/" + std::to_string(i), "Must be a whole number, 0 or more."};
                    }
                    out.lodTriangles.push_back(levels[i].get<long long>());
                }
            }
        }
        if (output.contains("kit") && !output["kit"].is_null()) {
            const Json& kit = output["kit"];
            if (!kit.is_object()) throw Problem{"/output/kit", "Must be an object or null."};
            ExportKitOutput wroteKit;
            wroteKit.file = fileName(kit, "file", "/output/kit");
            wroteKit.pieces = static_cast<int>(count(kit, "pieces", "/output/kit"));
            wroteKit.objects = count(kit, "objects", "/output/kit");
            wroteKit.triangles = count(kit, "triangles", "/output/kit");
            if (kit.contains("meshes")) {
                const Json& pieces = list(kit, "meshes", "/output/kit");
                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    wroteKit.meshes.push_back(readMesh(pieces[i], "/output/kit/meshes/" + std::to_string(i)));
                }
            }
            if (kit.contains("covers") && kit["covers"].is_array()) {
                for (const Json& item : kit["covers"]) {
                    if (item.is_string()) wroteKit.covers.push_back(item.get<std::string>());
                }
            }
            if (kit.contains("merged_pieces") && kit["merged_pieces"].is_array()) {
                for (const Json& item : kit["merged_pieces"]) {
                    if (item.is_string()) wroteKit.merged.push_back(item.get<std::string>());
                }
            }
            out.kit = std::move(wroteKit);
        }
        if (output.contains("texture_files")) {
            const Json& pictures = list(output, "texture_files", "/output");
            for (std::size_t i = 0; i < pictures.size(); ++i) {
                const std::string where = "/output/texture_files/" + std::to_string(i);
                ExportTextureOutput picture;
                picture.file = fileName(pictures[i], "file", where);
                picture.width = static_cast<int>(count(pictures[i], "width", where));
                picture.height = static_cast<int>(count(pictures[i], "height", where));
                picture.sourceWidth = static_cast<int>(count(pictures[i], "source_width", where));
                picture.sourceHeight = static_cast<int>(count(pictures[i], "source_height", where));
                picture.bytes = count(pictures[i], "bytes", where);
                const Json& packed = list(pictures[i], "packed", where);
                for (const Json& channel : packed) {
                    if (!channel.is_string()) throw Problem{where + "/packed", "Must be a list of text."};
                    picture.packed.push_back(channel.get<std::string>());
                }
                if (pictures[i].contains("source_pixels")) picture.packedSourcePixels = count(pictures[i], "source_pixels", where);
                if (pictures[i].contains("constant")) picture.constant = flag(pictures[i], "constant", where);
                if (pictures[i].contains("value")) picture.value = flag(pictures[i], "value", where);
                if (pictures[i].contains("memory")) picture.memory = count(pictures[i], "memory", where);
                if (pictures[i].contains("part_kind")) picture.partKind = text(pictures[i], "part_kind", where);
                if (pictures[i].contains("hash")) picture.hash = text(pictures[i], "hash", where);
                if (pictures[i].contains("source_hash")) picture.sourceHash = text(pictures[i], "source_hash", where);
                if (pictures[i].contains("reused")) picture.reused = flag(pictures[i], "reused", where);
                out.textureFiles.push_back(std::move(picture));
            }
        }
        if (output.contains("items")) {
            const Json& items = list(output, "items", "/output");
            for (std::size_t i = 0; i < items.size(); ++i) {
                const std::string where = "/output/items/" + std::to_string(i);
                ExportItemOutput item;
                item.name = text(items[i], "name", where);
                item.kind = text(items[i], "kind", where);
                item.placed = static_cast<int>(count(items[i], "placed", where));
                item.instanced = flag(items[i], "instanced", where);
                item.smallItem = flag(items[i], "small", where);
                item.triangles = count(items[i], "triangles", where);
                out.items.push_back(std::move(item));
            }
        }
        if (output.contains("lights")) {
            const Json& found = list(output, "lights", "/output");
            for (std::size_t i = 0; i < found.size(); ++i) {
                const std::string where = "/output/lights/" + std::to_string(i);
                ExportLightOutput light;
                light.name = text(found[i], "name", where);
                light.floor = text(found[i], "floor", where);
                light.kind = text(found[i], "kind", where);
                light.shadow = flag(found[i], "shadow", where);
                out.lights.push_back(std::move(light));
            }
        }
        if (output.contains("instances") && !output["instances"].is_null()) {
            const Json& found = output["instances"];
            if (!found.is_object()) throw Problem{"/output/instances", "Must be an object or null."};
            ExportInstancesOutput instances;
            instances.file = fileName(found, "file", "/output/instances");
            instances.objects = count(found, "objects", "/output/instances");
            instances.triangles = count(found, "triangles", "/output/instances");
            const Json& meshes = list(found, "meshes", "/output/instances");
            for (std::size_t i = 0; i < meshes.size(); ++i) {
                const std::string where = "/output/instances/meshes/" + std::to_string(i);
                ExportInstanceMesh mesh;
                mesh.mesh = readMesh(meshes[i], where);
                mesh.asset = text(meshes[i], "asset", where);
                mesh.kind = text(meshes[i], "kind", where);
                mesh.mirrored = flag(meshes[i], "mirrored", where);
                if (meshes[i].contains("cull_distance")) {
                    const Json& distance = meshes[i]["cull_distance"];
                    if (!distance.is_number() || distance.get<double>() < 0.0) throw Problem{where + "/cull_distance", "Must be a number of metres."};
                    mesh.cullDistance = distance.get<double>();
                }
                const Json& placements = list(meshes[i], "placements", where);
                for (std::size_t k = 0; k < placements.size(); ++k) {
                    const std::string at = where + "/placements/" + std::to_string(k);
                    ExportPlacement placement;
                    placement.id = optionalText(placements[k], "id", at);
                    placement.group = text(placements[k], "group", at);
                    if (placements[k].contains("floor")) placement.floor = text(placements[k], "floor", at);
                    const Json& matrix = list(placements[k], "matrix", at);
                    if (matrix.size() != placement.matrix.size()) throw Problem{at + "/matrix", "Must hold 16 numbers."};
                    for (std::size_t n = 0; n < matrix.size(); ++n) {
                        if (!matrix[n].is_number()) throw Problem{at + "/matrix", "Must hold 16 numbers."};
                        placement.matrix[n] = matrix[n].get<double>();
                    }
                    mesh.placements.push_back(std::move(placement));
                }
                instances.meshes.push_back(std::move(mesh));
            }
            out.instances = std::move(instances);
        }
        if (output.contains("parts") && !output["parts"].is_null()) {
            const Json& found = output["parts"];
            if (!found.is_object()) throw Problem{"/output/parts", "Must be an object or null."};
            ExportPartsOutput parts;
            parts.file = fileName(found, "file", "/output/parts");
            parts.placements = count(found, "placements", "/output/parts");
            const Json& assets = list(found, "assets", "/output/parts");
            for (std::size_t i = 0; i < assets.size(); ++i) {
                const std::string where = "/output/parts/assets/" + std::to_string(i);
                ExportPartsAsset asset;
                asset.asset = text(assets[i], "asset", where);
                asset.variant = optionalText(assets[i], "variant", where);
                for (const Json& hidden : list(assets[i], "hidden_parts", where)) {
                    if (!hidden.is_string()) throw Problem{where + "/hidden_parts", "Must be a list of text."};
                    asset.hiddenParts.push_back(hidden.get<std::string>());
                }
                const Json& materials = field(assets[i], "materials", where);
                if (!materials.is_object()) throw Problem{where + "/materials", "Must be an object."};
                for (const auto& [slot, id] : materials.items()) {
                    if (!id.is_string()) throw Problem{where + "/materials", "Must map names to text."};
                    asset.materials[slot] = id.get<std::string>();
                }
                parts.assets.push_back(std::move(asset));
            }
            if (found.contains("meshes")) {
                const Json& meshes = list(found, "meshes", "/output/parts");
                for (std::size_t i = 0; i < meshes.size(); ++i) {
                    const std::string where = "/output/parts/meshes/" + std::to_string(i);
                    ExportPartsMesh mesh;
                    mesh.mesh = text(meshes[i], "mesh", where);
                    mesh.asset = text(meshes[i], "asset", where);
                    mesh.variant = text(meshes[i], "variant", where);
                    mesh.slotCount = static_cast<int>(count(meshes[i], "slots", where));
                    mesh.triangles = count(meshes[i], "triangles", where);
                    mesh.texturesUnknown = flag(meshes[i], "textures_unknown", where);
                    for (const Json& picture : list(meshes[i], "textures", where)) {
                        ExportAssetTexture texture;
                        texture.key = text(picture, "key", where + "/textures");
                        texture.memory = count(picture, "memory", where + "/textures");
                        mesh.textures.push_back(std::move(texture));
                    }
                    for (const Json& floor : list(meshes[i], "floors", where)) {
                        if (!floor.is_string()) throw Problem{where + "/floors", "Must be a list of text."};
                        mesh.floors.push_back(floor.get<std::string>());
                    }
                    parts.meshes.push_back(std::move(mesh));
                }
            }
            out.parts = std::move(parts);
        }
        if (output.contains("far_proxy") && !output["far_proxy"].is_null()) {
            const Json& found = output["far_proxy"];
            if (!found.is_object()) throw Problem{"/output/far_proxy", "Must be an object or null."};
            ExportFarOutput farFound;
            farFound.file = fileName(found, "file", "/output/far_proxy");
            farFound.texture = fileName(found, "texture", "/output/far_proxy");
            farFound.textureSize = static_cast<int>(count(found, "texture_size", "/output/far_proxy"));
            farFound.triangles = count(found, "triangles", "/output/far_proxy");
            farFound.sourceTriangles = count(found, "source_triangles", "/output/far_proxy");
            if (found.contains("distance") && found["distance"].is_number()) farFound.distance = found["distance"].get<double>();
            out.farOutput = std::move(farFound);
        }
        if (output.contains("culled_props")) out.culledProps = count(output, "culled_props", "/output");
        if (output.contains("hidden_faces_removed")) out.hiddenFacesRemoved = count(output, "hidden_faces_removed", "/output");
        if (output.contains("hidden_triangles_removed")) out.hiddenTrianglesRemoved = count(output, "hidden_triangles_removed", "/output");
        if (output.contains("sheets") && !output["sheets"].is_null()) {
            if (!output["sheets"].is_object()) throw Problem{"/output/sheets", "Must be an object or null."};
            out.sheets = output["sheets"];
        }
        if (output.contains("openings") && !output["openings"].is_null()) {
            const Json& openings = output["openings"];
            if (!openings.is_object()) throw Problem{"/output/openings", "Must be an object or null."};
            ExportOpeningsOutput wrote;
            wrote.file = fileName(openings, "file", "/output/openings");
            wrote.data = fileName(openings, "data", "/output/openings");
            wrote.pieces = static_cast<int>(count(openings, "pieces", "/output/openings"));
            wrote.triangles = count(openings, "triangles", "/output/openings");
            out.openings = std::move(wrote);
        }
        if (output.contains("exterior") && !output["exterior"].is_null()) {
            const Json& exterior = output["exterior"];
            if (!exterior.is_object()) throw Problem{"/output/exterior", "Must be an object or null."};
            ExportExteriorOutput wrote;
            wrote.file = fileName(exterior, "file", "/output/exterior");
            wrote.data = fileName(exterior, "data", "/output/exterior");
            wrote.meshes = static_cast<int>(count(exterior, "meshes", "/output/exterior"));
            wrote.triangles = count(exterior, "triangles", "/output/exterior");
            wrote.backPlanes = count(exterior, "back_planes", "/output/exterior");
            out.exterior = std::move(wrote);
        }
        if (output.contains("interior_split") && !output["interior_split"].is_null()) {
            const Json& split = output["interior_split"];
            if (!split.is_object()) throw Problem{"/output/interior_split", "Must be an object or null."};
            ExportInteriorSplit found;
            found.insideFaces = count(split, "inside_faces", "/output/interior_split");
            found.outsideFaces = count(split, "outside_faces", "/output/interior_split");
            found.insideTriangles = count(split, "inside_triangles", "/output/interior_split");
            found.outsideTriangles = count(split, "outside_triangles", "/output/interior_split");
            found.splitObjects = count(split, "split_objects", "/output/interior_split");
            const Json& openings = list(split, "inside_openings", "/output/interior_split");
            for (const Json& id : openings) {
                if (!id.is_string()) throw Problem{"/output/interior_split/inside_openings", "Must be a list of text."};
                found.insideOpenings.push_back(id.get<std::string>());
            }
            out.interiorSplit = std::move(found);
        }
        const Json& textures = list(output, "textures", "/output");
        for (std::size_t i = 0; i < textures.size(); ++i) {
            const std::string where = "/output/textures/" + std::to_string(i);
            if (!textures[i].is_string() || !isPlainFileName(textures[i].get<std::string>())) {
                throw Problem{where, "Must be a file name without a folder."};
            }
            out.textures.push_back(textures[i].get<std::string>());
        }
        out.objects = count(output, "objects", "/output");
        out.triangles = count(output, "triangles", "/output");
        out.collisionObjects = count(output, "collision_objects", "/output");

        const Json& checks = list(output, "checks", "/output");
        for (std::size_t i = 0; i < checks.size(); ++i) {
            const std::string where = "/output/checks/" + std::to_string(i);
            QualityCheckResult check;
            check.id = text(checks[i], "id", where);
            check.name = text(checks[i], "name", where);
            const std::optional<QualityPhase> phase = qualityPhaseFromName(text(checks[i], "phase", where));
            if (!phase) throw Problem{where + "/phase", "Must be scene or file."};
            check.phase = *phase;
            const std::optional<QualityStatus> status = qualityStatusFromName(text(checks[i], "status", where));
            if (!status) throw Problem{where + "/status", "Must be pass, warning, fail, skipped or error."};
            check.status = *status;
            check.message = text(checks[i], "message", where);
            const Json& findings = list(checks[i], "findings", where);
            for (std::size_t k = 0; k < findings.size(); ++k) {
                const std::string at = where + "/findings/" + std::to_string(k);
                QualityFinding finding;
                finding.object = optionalText(findings[k], "object", at);
                finding.planId = optionalText(findings[k], "plan_id", at);
                finding.message = text(findings[k], "message", at);
                check.findings.push_back(std::move(finding));
            }
            out.checks.push_back(std::move(check));
        }

        if (output.contains("weight") && !output["weight"].is_null()) {
            Status weightStatus;
            out.weight = exportWeightFromJson(output["weight"], weightStatus);
            if (!weightStatus.ok()) throw Problem{"/output/weight" + weightStatus.where, weightStatus.message};
        }
        if (output.contains("no_collision")) {
            const Json& names = list(output, "no_collision", "/output");
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (!names[i].is_string()) throw Problem{"/output/no_collision/" + std::to_string(i), "Must be text."};
                out.noCollision.push_back(names[i].get<std::string>());
            }
        }
        if (output.contains("texture_names")) {
            const Json& names = output["texture_names"];
            if (!names.is_object()) throw Problem{"/output/texture_names", "Must be an object."};
            for (const auto& [stem, file] : names.items()) {
                if (!file.is_string() || !isPlainFileName(file.get<std::string>())) {
                    throw Problem{"/output/texture_names/" + stem, "Must be a file name without a folder."};
                }
                out.textureNames[stem] = file.get<std::string>();
            }
        }
        if (output.contains("texture_values")) {
            const Json& values = output["texture_values"];
            if (!values.is_object()) throw Problem{"/output/texture_values", "Must be an object."};
            for (const auto& [file, numbers] : values.items()) {
                const std::string where = "/output/texture_values/" + file;
                if (!isPlainFileName(file) || !numbers.is_array() || numbers.size() < 3 || numbers.size() > 4) {
                    throw Problem{where, "Must be 3 or 4 numbers from 0 to 1."};
                }
                std::vector<double> found;
                for (const Json& number : numbers) {
                    if (!number.is_number() || number.get<double>() < 0.0 || number.get<double>() > 1.0) {
                        throw Problem{where, "Must be 3 or 4 numbers from 0 to 1."};
                    }
                    found.push_back(number.get<double>());
                }
                out.textureValues[file] = std::move(found);
            }
        }

        const Json& steps = list(output, "steps", "/output");
        for (std::size_t i = 0; i < steps.size(); ++i) {
            const std::string where = "/output/steps/" + std::to_string(i);
            out.steps.push_back({text(steps[i], "step", where), count(steps[i], "ms", where)});
        }
    } catch (const Problem& p) {
        const BlenderResultHeader header = out.header;
        out = ExportWorkerOutput{};
        out.header = header;
        out.header.status = fail(ErrorCode::BadFile, "The Blender result is not valid: " + p.message, p.where);
    }
    return out;
}

}
