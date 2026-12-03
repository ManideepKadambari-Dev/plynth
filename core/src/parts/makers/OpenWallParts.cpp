#include "plynth/core/BuildParts.h"
#include "plynth/core/Columns.h"
#include "plynth/core/WallGeometry.h"

#include "parts/PartGeometry.h"

#include <algorithm>
#include <memory>
#include <string>

namespace plynth {

namespace {

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Makes the beam along the top of every open wall that has one: the wall's band, from the beam's depth below the
// wall's top up to the top.
class OpenWallBeamParts final : public PartMaker {
public:
    std::string_view id() const override { return "open_wall_beams"; }
    int order() const override { return 23; }
    std::vector<std::string> kinds() const override { return {"beam"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each open wall with a beam. A beam deeper than the wall is high is cut to the wall's height.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Wall& wall : floor.walls) {
            if (wall.kind != WallKind::Open || !wall.beam) continue;
            const double height = wallHeight(floor, wall);
            const double depth = std::min(*wall.beam, height);
            const std::string slot = partSlot(*input.project, Surface::WallOutside, wall.materialOutside).slot;
            BuildPart part;
            part.object = plain(floor.id) + "_" + plain(wall.id) + "_Beam";
            part.kind = "beam";
            part.id = wall.id;
            for (const std::vector<Vec2>& band : wallOutline(floor, wall)) {
                if (band.size() < 3) continue;
                WorldPolygon ring;
                ring.outline = partgeometry::anticlockwise(partgeometry::worldRingOf(band));
                const double bottom = elevation + height - depth;
                const double top = elevation + height;
                part.prisms.push_back({ring.outline, {}, bottom, top, slot, std::string()});
                for (std::vector<Vec2>& piece : convexPieces(ring)) part.collision.push_back({std::move(piece), bottom, top});
            }
            if (!part.prisms.empty()) out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<OpenWallBeamParts>());

}

}
