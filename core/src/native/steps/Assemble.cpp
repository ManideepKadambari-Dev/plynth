#include "GlbPictures.h"
#include "StepSupport.h"

#include "Sha1.h"
#include "../NativeWeld.h"
#include "plynth/core/ExportAssembly.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/Lighting.h"
#include "plynth/core/ProjectFiles.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

struct Look {
    std::array<float, 3> colour;
    float roughness;
    float metallic;
    float alpha;
};

// The neutral looks of the surfaces a slot shows when it has no library material (blender/plynth/surfaces.py LOOKS and
// the looks of the part surfaces in building/parts.py). sRGB colours.
const std::map<std::string, Look>& neutralLooks()
{
    static const std::map<std::string, Look> looks{
        {"Wall_Inside", {{0.82f, 0.80f, 0.77f}, 0.9f, 0.0f, 1.0f}},
        {"Wall_Outside", {{0.70f, 0.68f, 0.65f}, 0.9f, 0.0f, 1.0f}},
        {"Wall_Top", {{0.60f, 0.59f, 0.57f}, 0.9f, 0.0f, 1.0f}},
        {"Reveal", {{0.82f, 0.80f, 0.77f}, 0.9f, 0.0f, 1.0f}},
        {"Threshold", {{0.55f, 0.50f, 0.44f}, 0.7f, 0.0f, 1.0f}},
        {"Floor", {{0.55f, 0.50f, 0.44f}, 0.7f, 0.0f, 1.0f}},
        {"Ceiling", {{0.93f, 0.93f, 0.92f}, 0.95f, 0.0f, 1.0f}},
        {"Door", {{0.62f, 0.52f, 0.42f}, 0.6f, 0.0f, 1.0f}},
        {"Frame", {{0.88f, 0.88f, 0.87f}, 0.5f, 0.0f, 1.0f}},
        {"Glass", {{0.80f, 0.88f, 0.92f}, 0.05f, 0.0f, 0.25f}},
        {"Handle", {{0.70f, 0.70f, 0.72f}, 0.3f, 1.0f, 1.0f}},
        {"Stair", {{0.60f, 0.46f, 0.32f}, 0.65f, 0.0f, 1.0f}},
        {"Roof", {{0.52f, 0.28f, 0.22f}, 0.85f, 0.0f, 1.0f}},
        {"Flat_Roof", {{0.45f, 0.45f, 0.44f}, 0.9f, 0.0f, 1.0f}},
        {"Soffit", {{0.90f, 0.90f, 0.89f}, 0.95f, 0.0f, 1.0f}},
        {"Fascia", {{0.40f, 0.38f, 0.36f}, 0.8f, 0.0f, 1.0f}},
        {"Generated", {{0.75f, 0.75f, 0.74f}, 0.6f, 0.0f, 1.0f}},
        {"Light_Strip", {{0.94f, 0.94f, 0.92f}, 0.35f, 0.0f, 1.0f}},
        {"Light_Bulb", {{1.0f, 0.94f, 0.82f}, 0.3f, 0.0f, 1.0f}},
        {"Deck", {{0.56f, 0.42f, 0.30f}, 0.75f, 0.0f, 1.0f}},
        {"Awning", {{0.62f, 0.14f, 0.12f}, 0.85f, 0.0f, 1.0f}},
        {"Foundation", {{0.55f, 0.55f, 0.54f}, 0.9f, 0.0f, 1.0f}},
        {"Ground", {{0.30f, 0.42f, 0.22f}, 0.95f, 0.0f, 1.0f}},
        {"Paving", {{0.62f, 0.61f, 0.58f}, 0.85f, 0.0f, 1.0f}},
        {"Fence", {{0.50f, 0.40f, 0.30f}, 0.8f, 0.0f, 1.0f}},
        {"Boundary_Wall", {{0.66f, 0.64f, 0.60f}, 0.9f, 0.0f, 1.0f}},
        {"Thatch", {{0.72f, 0.60f, 0.36f}, 0.95f, 0.0f, 1.0f}},
    };
    return looks;
}

// An sRGB value from 0 to 1 as linear.
float toLinear(float v)
{
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

// The look of a slot with no library material: the neutral look of its surface, or of its own name.
Look lookOf(const BuildSlot& slot)
{
    const auto& looks = neutralLooks();
    if (const auto it = looks.find(slot.surface); it != looks.end()) return it->second;
    if (const auto it = looks.find(slot.name); it != looks.end()) return it->second;
    return looks.at("Generated");
}

// The size and write time of a file, as text, so a material's hash changes when a texture file does.
std::string fileStamp(const std::filesystem::path& file)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    const auto time = std::filesystem::last_write_time(file, ec);
    return pathToUtf8(file) + "|" + std::to_string(ec ? 0 : size) + "|" + std::to_string(ec ? 0 : time.time_since_epoch().count());
}

void addTexture(NativeMaterial& material, const std::filesystem::path& file, std::string_view role, bool srgb)
{
    if (file.empty()) return;
    LibraryTexture texture;
    texture.file = file;
    texture.role = std::string(role);
    texture.colourSpace = srgb ? "srgb" : "linear";
    material.textures.push_back(std::move(texture));
}

// The colour and strength a light strip or a bulb with no material of its own glows with.
struct Glow {
    Vec3 colour;
    double strength = 0.0;
};

// One step of glow for every 2 W of a lamp, or for every 2 W per metre of a strip.
constexpr double kWattsPerGlow = 2.0;

// The glow of the given lights: their mean colour and mean power, or the given warm white when there are none.
Glow meanGlow(const std::vector<std::pair<Vec3, double>>& lights, const Glow& none)
{
    if (lights.empty()) return none;
    const double count = static_cast<double>(lights.size());
    Glow mean{Vec3{0.0, 0.0, 0.0}, 0.0};
    for (const auto& [colour, watts] : lights) {
        mean.colour.x += colour.x / count;
        mean.colour.y += colour.y / count;
        mean.colour.z += colour.z / count;
        mean.strength += watts / count / kWattsPerGlow;
    }
    return mean;
}

// The glow of a light strip or bulb slot that has no material, from the building's own strips or lamps. Empty for
// every other slot.
std::optional<Glow> glowOf(const BuildSlot& slot, const BuildPlan& plan)
{
    if (!slot.material.empty()) return std::nullopt;
    std::vector<std::pair<Vec3, double>> lights;
    if (slot.surface == "Light_Strip") {
        for (const std::vector<StripLight>& floor : plan.stripLights) {
            for (const StripLight& strip : floor) {
                const double length = std::hypot(strip.end.x - strip.start.x, strip.end.y - strip.start.y, strip.end.z - strip.start.z);
                lights.emplace_back(strip.colour, length > 1e-6 ? strip.power / length : strip.power);
            }
        }
        return meanGlow(lights, Glow{Vec3{1.0, 0.85, 0.66}, 22.5 / kWattsPerGlow});
    }
    if (slot.surface == "Light_Bulb") {
        for (const std::vector<SpotLight>& floor : plan.spotLights) {
            for (const SpotLight& lamp : floor) lights.emplace_back(lamp.colour, lamp.power);
        }
        for (const FloorFinish& floor : plan.finish) {
            for (const LightBuild& lamp : floor.lights) lights.emplace_back(lamp.colour, lamp.power);
        }
        return meanGlow(lights, Glow{Vec3{1.0, 0.9, 0.8}, 60.0 / kWattsPerGlow});
    }
    return std::nullopt;
}

// The material of a slot: a library material's textures, or the neutral look of its surface.
NativeMaterial makeMaterial(const BuildSlot& slot, const BuildPlan& plan)
{
    NativeMaterial m;
    m.key = slot.name;
    m.slot = slot.name;
    const BuildMaterial* library = nullptr;
    if (!slot.material.empty()) {
        for (const BuildMaterial& candidate : plan.materials) {
            if (candidate.id == slot.material) library = &candidate;
        }
    }
    const Look look = lookOf(slot);
    if (library) {
        m.library = library->id;
        m.baseColour = {1.0f, 1.0f, 1.0f, 1.0f};
        m.roughness = 1.0f;
        m.metallic = 0.0f;
        m.tileSize = library->tileSize.width;
        addTexture(m, library->baseColor, "base_color", true);
        addTexture(m, library->normal, "normal", false);
        addTexture(m, library->roughness, "roughness", false);
        addTexture(m, library->metallic, "metallic", false);
        addTexture(m, library->opacity, "opacity", false);
        addTexture(m, library->occlusion, "occlusion", false);
        for (const auto& [channel, file] : library->extraMaps) {
            const bool colour = channel == MapChannel::Emission || channel == MapChannel::SpecularTint || channel == MapChannel::SheenTint;
            addTexture(m, file, mapChannelName(channel), colour);
        }
        nativeglb::setLibraryOpacity(m, library->glass || library->extraMaps.contains(MapChannel::Transmission));
        // The glow picture of a material has the colour, so the glow itself is white.
        if (library->extraMaps.contains(MapChannel::Emission)) {
            m.emission = {1.0f, 1.0f, 1.0f};
            m.emissionStrength = static_cast<float>(library->surface.emissionStrength);
        }
    } else {
        m.baseColour = {toLinear(look.colour[0]), toLinear(look.colour[1]), toLinear(look.colour[2]), look.alpha};
        m.roughness = look.roughness;
        m.metallic = look.metallic;
        if (look.alpha < 1.0f) m.alpha = NativeAlpha::Blend;
        m.surface = slot.surface.empty() ? slot.name : slot.surface;
        if (const std::optional<Glow> glow = glowOf(slot, plan)) {
            const std::array<float, 3> colour{static_cast<float>(glow->colour.x), static_cast<float>(glow->colour.y), static_cast<float>(glow->colour.z)};
            m.baseColour = {toLinear(colour[0]), toLinear(colour[1]), toLinear(colour[2]), 1.0f};
            m.roughness = 0.4f;
            m.emission = colour;
            m.emissionStrength = static_cast<float>(glow->strength);
        }
    }
    Sha1 sha;
    sha.add(m.key);
    sha.add(m.library);
    sha.add(m.baseColour.data(), sizeof(float) * 4);
    sha.add(&m.metallic, sizeof(float));
    sha.add(&m.roughness, sizeof(float));
    sha.add(m.emission.data(), sizeof(float) * 3);
    sha.add(&m.emissionStrength, sizeof(float));
    sha.add(&m.tileSize, sizeof(double));
    const unsigned char alpha = static_cast<unsigned char>(m.alpha);
    sha.add(&alpha, 1);
    for (const LibraryTexture& t : m.textures) {
        sha.add(t.role);
        sha.add(fileStamp(t.file));
    }
    m.hash = sha.finish();
    return m;
}

// Puts an object's collision on its mesh, joins equal vertices, moves the mesh to its pivot and hashes it. Gives the place
// of the instance. Touches nothing but the object, so many can run at once.
NativeMatrix finishMesh(NativeWorkObject& object, const std::string& building)
{
    NativeMesh& mesh = object.mesh;
    double lowX = 1e300, lowY = 1e300, lowZ = 1e300, highX = -1e300, highY = -1e300;
    for (const Float3& p : mesh.positions) {
        lowX = std::min<double>(lowX, p.x);
        lowY = std::min<double>(lowY, p.y);
        lowZ = std::min<double>(lowZ, p.z);
        highX = std::max<double>(highX, p.x);
        highY = std::max<double>(highY, p.y);
    }
    for (const CollisionPiece& piece : object.collision) {
        if (piece.outline.size() < 3) continue;
        std::vector<Float3> hull;
        for (const double z : {piece.bottom, piece.top}) {
            for (const Vec2& p : piece.outline) hull.push_back(Float3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(z)});
        }
        mesh.hulls.push_back(std::move(hull));
    }
    for (const std::vector<Vec3>& points : object.hulls) {
        std::vector<Float3> hull;
        for (const Vec3& p : points) hull.push_back(Float3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
        if (hull.size() >= 4) mesh.hulls.push_back(std::move(hull));
    }
    if (!mesh.hulls.empty()) mesh.collision = AssemblyCollision::Ucx;
    nativeweld::weldVertices(mesh);
    mesh.name = "SM_" + building + "_" + object.object;
    // A leaf or sash hangs on its hinge: its points are relative to the hinge, which is the instance's place.
    const Vec3 pivot = object.hinge ? *object.hinge
                                    : Vec3{std::round((lowX + highX) / 2.0 * 1000.0) / 1000.0, std::round((lowY + highY) / 2.0 * 1000.0) / 1000.0, std::round(lowZ * 1000.0) / 1000.0};
    const NativeMatrix matrix = moveMeshToPivot(mesh, pivot);
    setMeshHash(mesh);
    return matrix;
}

class AssembleStep final : public NativeStep {
public:
    std::string_view id() const override { return "assemble"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 900; }

    // Turns the work objects into the scene: every unique mesh once, a material for every slot and an instance for every
    // object, each mesh moved to its own pivot.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        const Project& project = *context.input->project;
        NativeScene& scene = context.scene;
        scene.building = exportFileStem(project.settings.name);

        for (const FloorBuild& floor : plan.floors) {
            NativeFloor f;
            f.id = floor.id;
            f.elevation = floor.elevation;
            f.top = floor.elevation + floor.ceilingHeight;
            for (const Floor& planFloor : project.plan.floors) {
                if (planFloor.id == floor.id) f.name = planFloor.name;
            }
            scene.floors.push_back(std::move(f));
        }

        std::map<std::string, const BuildSlot*> slots;
        for (const BuildSlot& slot : plan.materialSlots) slots[slot.name] = &slot;
        const auto materialFor = [&](const std::string& slotName) {
            if (std::any_of(scene.materials.begin(), scene.materials.end(), [&](const NativeMaterial& m) { return m.key == slotName; })) return;
            BuildSlot slot;
            if (const auto it = slots.find(slotName); it != slots.end()) {
                slot = *it->second;
            } else {
                slot.name = slotName;
                slot.surface = slotName;
            }
            scene.materials.push_back(makeMaterial(slot, plan));
        };

        for (NativeWorkObject& object : context.objects) {
            NativeMesh& mesh = object.mesh;
            if (mesh.indices.empty()) continue;
            for (const NativeSubmesh& s : mesh.submeshes) {
                materialFor(s.slot);
                for (const NativeMaterial& m : scene.materials) {
                    if (m.key == s.slot && m.alpha != NativeAlpha::Opaque) mesh.translucent = true;
                }
            }
        }
        std::vector<NativeMatrix> places(context.objects.size());
        tbb::parallel_for(std::size_t(0), context.objects.size(), [&](std::size_t i) {
            if (!context.stop.stop_requested() && !context.objects[i].mesh.indices.empty()) places[i] = finishMesh(context.objects[i], scene.building);
        });
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");

        for (std::size_t i = 0; i < context.objects.size(); ++i) {
            NativeWorkObject& object = context.objects[i];
            NativeMesh& mesh = object.mesh;
            if (mesh.indices.empty()) continue;
            NativeInstance instance;
            instance.mesh = addSceneMesh(scene, std::move(mesh));
            instance.transform = places[i];
            instance.object = object.object;
            instance.kind = object.kind;
            instance.id = object.id;
            instance.floor = object.floor;
            instance.group = object.group;
            instance.interior = object.interior;
            if (object.hinge) {
                NativeOpening opening;
                opening.opening = object.id;
                opening.hinge = *object.hinge;
                opening.openAngle = object.openAngle;
                opening.door = object.kind == "door";
                instance.opening = std::move(opening);
            }
            if (object.kind == "walls" || object.kind == "slab" || object.kind == "floor" || object.kind == "ceiling" ||
                object.kind == "roof" || object.kind == "stair")
                instance.tags = {};
            else
                instance.tags = {"Plynth.Part", "Part.Kind:" + object.kind};
            scene.instances.push_back(std::move(instance));
        }
        // Lights, the footprint, the front door marker and the glow of glow only strips, as the export assembly makes them.
        const bool stripSlot = slots.count("Light_Strip") != 0;
        AssemblyExtras extras = makeAssemblyExtras(project, plan, stripSlot ? "Light_Strip" : std::string());
        scene.others = std::move(extras.components);
        scene.glow = std::move(extras.glow);
        scene.tags = std::move(extras.tags);
        if (scene.tags.empty()) scene.tags.push_back("Plynth.Building");

        const ResolvedLighting resolved = resolveLighting(project.settings.lighting);
        NativeLighting lighting;
        if (resolved.sun) {
            lighting.sun = NativeSun{resolved.direction, resolved.sunEnergy, resolved.position.azimuth, resolved.position.elevation};
        }
        if (resolved.sky) lighting.sky = NativeSky{resolved.skyStrength, kSkyTopColour, kSkyHorizonColour};
        scene.lighting = lighting;

        context.objects.clear();
        context.objects.shrink_to_fit();
        context.counts.materials = static_cast<int>(scene.materials.size());
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<AssembleStep>());

}

}
