#include "SurfacePlacement.h"

#include "PartFaces.h"
#include "StepKit.h"

#include "plynth/core/PartSlots.h"

#include <cmath>

namespace plynth::nativekit {

namespace {

// The undo of a placement on a point in metres, as the Blender build does it: shift back, then turn back.
void undoPlacement(double& u, double& v, double offsetU, double offsetV, double degrees) {
    u -= offsetU;
    v -= offsetV;
    if (degrees != 0.0) {
        const double angle = -degrees * 3.14159265358979323846 / 180.0;
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        const double ru = u * c - v * s;
        const double rv = u * s + v * c;
        u = ru;
        v = rv;
    }
}

// Where a corner's metre UV goes so that the slot's own scaling gives what the surface asks for: the surface's
// placement is undone first and a surface tile size becomes a stretch about the slot's own placement.
Float2 place(Float2 uv, const SurfaceUv& surface, const SlotLook& look) {
    double u = uv.x;
    double v = uv.y;
    if (surface.offsetU != 0.0 || surface.offsetV != 0.0 || surface.rotation != 0.0) {
        undoPlacement(u, v, surface.offsetU, surface.offsetV, surface.rotation);
    }
    if (surface.tileSize && *surface.tileSize > 0.0) {
        const double k = look.tileWidth / *surface.tileSize;
        const double du = look.placed ? look.offsetU : 0.0;
        const double dv = look.placed ? look.offsetV : 0.0;
        u = k * (u - du) + du;
        v = k * (v - dv) + dv;
    }
    return {static_cast<float>(u), static_cast<float>(v)};
}

}

SurfacePlacements::SurfacePlacements(const NativeBuildContext& context) : plan_(context.input->plan) {
    const Project& project = *context.input->project;
    if (project.plan.surfaceUvs.empty()) {
        return;
    }
    std::map<std::string, const SurfaceUv*> byName;
    for (const SurfaceUv& uv : project.plan.surfaceUvs) {
        byName[uv.slot] = &uv;
    }
    // The part slots of what this build made, so a frame, a deck or a slab edge is placed in its first build too.
    std::vector<BuiltMaterial> materials;
    for (const BuildSlot& slot : plan_->materialSlots) {
        BuiltMaterial material;
        material.name = slot.name;
        material.material = slot.material;
        material.surface = slot.surface;
        materials.push_back(std::move(material));
    }
    std::vector<BuiltObjectSlots> objects;
    for (const NativeWorkObject& object : context.objects) {
        if (!object.mesh.indices.empty()) {
            objects.push_back({object.object, meshSlotNames(object.mesh)});
        }
    }
    for (const PartSlot& slot : partSlots(project.plan, materials, objects)) {
        const auto found = byName.find(slot.name);
        if (found != byName.end() && !slot.object.empty()) {
            entries_[slot.object].push_back({*found->second, slot.match});
        }
    }
}

void SurfacePlacements::apply(NativeWorkObject& object, SlotLooks& looks) const {
    const auto found = entries_.find(object.object);
    if (found == entries_.end()) {
        return;
    }
    const std::vector<Entry>& entries = found->second;
    NativeMesh& mesh = object.mesh;
    if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) {
        return;
    }
    std::vector<PartMatch> matches;
    for (const Entry& e : entries) {
        matches.push_back(e.match);
    }
    const PartFaces faces(*plan_, object.kind, object.floor, object.index, matches);
    const std::vector<std::string> slots = triangleSlots(mesh);
    for (std::size_t t = 0; t < mesh.indices.size() / 3; ++t) {
        const Vec3 a = toVec(mesh.positions[mesh.indices[t * 3]]);
        const Vec3 b = toVec(mesh.positions[mesh.indices[t * 3 + 1]]);
        const Vec3 c = toVec(mesh.positions[mesh.indices[t * 3 + 2]]);
        const int entry = faces.entryOf(a, b, c, slots[t]);
        if (entry < 0) {
            continue;
        }
        const SlotLook& look = looks.of(slots[t]);
        for (int k = 0; k < 3; ++k) {
            Float2& uv = mesh.uvs[0][mesh.indices[t * 3 + static_cast<std::size_t>(k)]];
            uv = place(uv, entries[static_cast<std::size_t>(entry)].uv, look);
        }
    }
}

}
