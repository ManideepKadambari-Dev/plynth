#pragma once

#include "UvProject.h"

#include "plynth/core/PartSlots.h"

#include <map>
#include <string>
#include <vector>

namespace plynth::nativekit {

// The texture placements of the plan's surfaces (Plan::surfaceUvs), tied to the objects and faces their part slots
// take, as the Blender build does with the face attributes. A wall face is tied by where it stands: on the edge of
// the floor's wall rings that gives its wall and side. The faces of a reveal or a threshold fall to the object's
// shared slot entry or the entry for the whole object.
class SurfacePlacements {
public:
    SurfacePlacements(const BuildPlan& plan, const Project& project, const std::filesystem::path& projectFolder);

    // True when some entry belongs to the object.
    bool has(const std::string& object) const { return entries_.count(object) != 0; }

    // Moves the metre UVs of the object's faces, one corner of its own for each triangle. Run before scaleToTiles.
    void apply(NativeWorkObject& object, SlotLooks& looks) const;

private:
    struct Entry {
        SurfaceUv uv;
        PartMatch match;
    };
    const BuildPlan* plan_;
    std::map<std::string, std::vector<Entry>> entries_;
};

}
