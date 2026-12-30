#pragma once

#include "plynth/core/native/NativeScene.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>

// Which material a face of the building shows, for the export steps that need it.
namespace plynth::nativelook {

inline constexpr std::size_t kNoMaterial = static_cast<std::size_t>(-1);

// Finds the material of a submesh of an instance: the key the instance names, else the material whose key is the slot,
// since slot names repeat between the building and library assets, else the first with that slot name.
class SlotLook {
public:
    explicit SlotLook(const NativeScene& scene)
    {
        for (std::size_t i = 0; i < scene.materials.size(); ++i) {
            byKey_.emplace(scene.materials[i].key, i);
            bySlot_.emplace(scene.materials[i].slot, i);
        }
    }

    std::size_t of(const NativeInstance& instance, std::size_t submesh, const std::string& slot) const
    {
        if (submesh < instance.materials.size() && !instance.materials[submesh].empty()) {
            if (const auto found = byKey_.find(instance.materials[submesh]); found != byKey_.end()) return found->second;
        }
        if (const auto found = byKey_.find(slot); found != byKey_.end()) return found->second;
        if (const auto found = bySlot_.find(slot); found != bySlot_.end()) return found->second;
        return kNoMaterial;
    }

private:
    std::map<std::string, std::size_t> byKey_;
    std::map<std::string, std::size_t> bySlot_;
};

// The largest side in metres of a mesh as it is placed, along its own axes.
inline double placedSide(const NativeMesh& mesh, const NativeMatrix& placement)
{
    const double low[3] = {mesh.boundsMin.x, mesh.boundsMin.y, mesh.boundsMin.z};
    const double high[3] = {mesh.boundsMax.x, mesh.boundsMax.y, mesh.boundsMax.z};
    double side = 0.0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double scale = std::hypot(placement[axis * 4], placement[axis * 4 + 1], placement[axis * 4 + 2]);
        side = std::max(side, (high[axis] - low[axis]) * scale);
    }
    return side;
}

}
