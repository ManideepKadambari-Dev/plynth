#include "StepKit.h"

#include "plynth/core/Plan.h"
#include "plynth/core/Project.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

namespace plynth {

namespace {

constexpr int kDecalsOrder = 405; // after uvs, which would tile the picture

// The part a decal object was made from, or null.
const BuildPart* partOf(const BuildPlan& plan, const NativeWorkObject& object)
{
    for (const std::vector<BuildPart>& floor : plan.floorParts) {
        for (const BuildPart& part : floor) {
            if (part.kind == "decal" && part.object == object.object) return &part;
        }
    }
    return nullptr;
}

// True when the slot shows a library material whose picture has an opacity map that is there, the picture's cut out.
bool hasCutOut(const BuildPlan& plan, const std::string& slotName)
{
    for (const BuildSlot& slot : plan.materialSlots) {
        if (slot.name != slotName || slot.material.empty()) continue;
        for (const BuildMaterial& material : plan.materials) {
            if (material.id != slot.material || material.opacity.empty()) continue;
            std::error_code ec;
            return std::filesystem::is_regular_file(material.opacity, ec);
        }
    }
    return false;
}

// The library id of a decal's picture: what the plan says, else the decal's own id.
std::string pictureOf(const NativeBuildContext& context, const Id& id)
{
    if (context.input->project != nullptr) {
        for (const Floor& floor : context.input->project->plan.floors) {
            for (const Decal& decal : floor.decals) {
                if (decal.id == id) return decal.decal;
            }
        }
    }
    return id;
}

// Lays the whole picture on the quad once, in the decal's own turn. The outline starts at the bottom left corner and runs
// anticlockwise seen from the front; as in glTF, v counts down from the top of the picture.
void fitPicture(NativeMesh& mesh, const std::vector<Vec3>& outline)
{
    const Vec3 across = outline[1] - outline[0];
    const Vec3 up = outline[3] - outline[0];
    const double width = nativekit::dot(across, across);
    const double height = nativekit::dot(up, up);
    if (width <= 0.0 || height <= 0.0) return;
    if (mesh.uvs.empty()) mesh.uvs.emplace_back();
    mesh.uvs[0].resize(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3 from = nativekit::toVec(mesh.positions[i]) - outline[0];
        mesh.uvs[0][i] = {static_cast<float>(nativekit::dot(from, across) / width), static_cast<float>(1.0 - nativekit::dot(from, up) / height)};
    }
}

// Gives every decal its picture. A decal whose slot has no picture with an opacity map is left out with a warning, because a
// flat quad of a wall's look would hide the wall instead of marking it.
class DecalsStep final : public NativeStep {
public:
    std::string_view id() const override { return "decals"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kDecalsOrder; }

    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        std::erase_if(context.objects, [&](NativeWorkObject& object) {
            if (object.kind != "decal") return false;
            const BuildPart* part = partOf(plan, object);
            if (part == nullptr || part->faces.empty() || part->faces.front().outline.size() != 4) return false;
            const PartFace& face = part->faces.front();
            if (!hasCutOut(plan, face.slot)) {
                nativekit::report(context, "decals", "decal_picture_missing", BuildSeverity::Warning,
                                  "The decal " + object.id + " has no picture in the library (the material " + pictureOf(context, object.id) +
                                      " with an opacity map), so it is left out.",
                                  Id(), object.id);
                return true;
            }
            fitPicture(object.mesh, face.outline);
            return false;
        });
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<DecalsStep>());

}

}
