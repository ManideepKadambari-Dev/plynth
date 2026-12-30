#pragma once

#include "UvProject.h"

#include "plynth/core/PartSlots.h"

#include <map>
#include <string>
#include <vector>

namespace plynth::nativekit {

// The texture placements of the plan's surfaces (Plan::surfaceUvs), tied to the objects and faces their part slots take
// (PartFaces.h): a wall side, the wall tops, one threshold, one plane of a roof, or every face of a slot or an object.
class SurfacePlacements {
public:
    // Reads the objects the build has made so far, so it is made once they all exist.
    explicit SurfacePlacements(const NativeBuildContext& context);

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
