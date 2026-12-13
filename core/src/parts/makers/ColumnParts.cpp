#include "plynth/core/BuildParts.h"
#include "plynth/core/Columns.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/SplitLevels.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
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

// The box a column asset fills: the column's footprint, its blocks included, from its foot to its top, turned as
// the column is.
PartAssetTarget columnBox(const Column& column, double bottom, double top)
{
    double side = std::max(column.width, column.topWidth.value_or(column.width));
    if (column.base > 0.0 || column.capital > 0.0) side *= kColumnBlockScale;
    PartAssetTarget box;
    box.base = {column.x, -column.y, bottom};
    box.rotationZ = column.rotation == 0.0 ? 0.0 : -column.rotation * std::numbers::pi / 180.0;
    box.width = side;
    box.depth = side;
    box.height = top - bottom;
    return box;
}

// Makes one part for each column of a floor, and gives the problems of the floor's columns and open walls.
class ColumnParts final : public PartMaker {
public:
    std::string_view id() const override { return "columns"; }
    int order() const override { return 22; }
    std::vector<std::string> kinds() const override { return {"column"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each column whose shape is known.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Floor& floor = *input.floor;
        out.problems = columnProblems(floor);
        if (!input.levels || input.floorIndex >= input.levels->size()) return out;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Column& column : floor.columns) {
            const RoomLevel room = roomLevelAt(floor, {column.x, column.y});
            const double foot = elevation + room.floor;
            const double top = column.height ? foot + *column.height : elevation + room.ceiling;
            PartAssetFitResult fitted = fitPartAsset(input, column.id, "column", "column", column.asset, PartAssetFit::Post,
                                                     {columnBox(column, foot, top)});
            for (BuildProblem& problem : fitted.problems) out.problems.push_back(std::move(problem));
            if (!fitted.usePlynthPart) {
                for (PartAssetPlacement& placement : fitted.placements) out.assets.push_back(std::move(placement));
                continue;
            }
            BuildPart part = columnPart(*input.project, column, foot, top,
                                        plain(floor.id) + "_" + plain(column.id) + "_Column");
            if (part.prisms.empty() && part.faces.empty()) continue;
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<ColumnParts>());

}

}
