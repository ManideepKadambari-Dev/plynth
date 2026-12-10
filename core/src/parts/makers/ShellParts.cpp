#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Shells.h"

#include <algorithm>

namespace plynth {

namespace {

// True when the project has a shell on any floor.
bool hasShells(const Project& project)
{
    return std::any_of(project.plan.floors.begin(), project.plan.floors.end(), [](const Floor& f) { return !f.shells.empty(); });
}

// The level of the floor being made.
double levelOf(const PartInput& input)
{
    return input.levels && input.floorIndex < input.levels->size() ? (*input.levels)[input.floorIndex] : 0.0;
}

// Makes the shell buildings of a floor: one object per shell. Its problems are reported here, so the floor slab maker
// below only has to follow it.
class ShellMaker final : public PartMaker {
public:
    std::string_view id() const override { return "shells"; }
    int order() const override { return 70; }
    std::vector<std::string> kinds() const override { return {std::string(kShellKind)}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override { return hasShells(project); }

    // The shells of one floor.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Floor& floor = *input.floor;
        for (const Shell& shell : floor.shells) {
            ShellCheck check = checkShellBuild(shell, floor.id);
            for (BuildProblem& problem : check.problems) out.problems.push_back(std::move(problem));
            std::optional<PartShell> built = shellBuild(shell, check, levelOf(input));
            if (!built) continue;
            const Project& project = *input.project;
            PartShell& made = *built;
            made.slotSet.outer = partSlot(project, Surface::WallOutside, shell.material).slot;
            made.slotSet.inner = partSlot(project, Surface::WallInside, std::nullopt).slot;
            made.slotSet.edge = partSlot(project, Surface::WallTop, std::nullopt).slot;
            bool window = false;
            for (const PartShellOpening& o : made.openings) window = window || o.kind == "window";
            if (!made.openings.empty()) made.slotSet.frame = partSlot(project, Surface::Frame, std::nullopt).slot;
            if (window) made.slotSet.glass = partSlot(project, Surface::Glass, std::nullopt).slot;
            BuildPart part;
            part.object = floor.id + "_" + shell.id + "_Shell";
            part.kind = std::string(kShellKind);
            part.id = shell.id;
            part.bevel = false;
            part.shell = std::move(made);
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

// Makes the floor slab under each shell that is built: its foot's shape, kShellFloorThickness thick, its top at the
// floor's level.
class ShellFloorMaker final : public PartMaker {
public:
    std::string_view id() const override { return "shell_floors"; }
    int order() const override { return 71; }
    std::vector<std::string> kinds() const override { return {std::string(kShellFloorKind)}; }
    std::string_view exportGroup() const override { return "surfaces"; }
    bool listedFor(const Project& project) const override { return hasShells(project); }

    // The floor slabs of one floor's shells.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Floor& floor = *input.floor;
        const double level = levelOf(input);
        for (const Shell& shell : floor.shells) {
            const ShellCheck check = checkShellBuild(shell, floor.id);
            const std::optional<PartShell> built = shellBuild(shell, check, level);
            if (!built) continue;
            BuildPart part;
            part.object = floor.id + "_" + shell.id + "_ShellFloor";
            part.kind = std::string(kShellFloorKind);
            part.id = shell.id;
            const std::string slot = partSlot(*input.project, Surface::Floor, std::nullopt).slot;
            part.prisms.push_back({built->outline, {}, level - kShellFloorThickness, level, slot, std::string()});
            WorldPolygon polygon;
            polygon.outline = built->outline;
            for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), level - kShellFloorThickness, level});
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar shellRegistrar(std::make_unique<ShellMaker>());
const PartMakerRegistrar floorRegistrar(std::make_unique<ShellFloorMaker>());

}

}
