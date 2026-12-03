#include "plynth/core/BuildParts.h"
#include "plynth/core/Columns.h"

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
            BuildPart part = columnPart(*input.project, column, elevation, elevation + columnHeight(floor, column),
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
