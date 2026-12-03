#pragma once

#include "Command.h"
#include "Plan.h"
#include "Status.h"

#include <optional>
#include <string>

namespace plynth {

// Texture placement on one surface (issue 148, plan 0.4.1). Plan::surfaceUvs ("surface_uvs" in plan.json, written
// only when not empty, sorted by slot, each slot once) moves, turns and rescales the texture on the faces of one
// part slot (PartSlots.h, for example "Wall_w3_Left" or "Floor_r2"). A slot name is the one stable surface name
// Plynth has, so a placement survives rebuilds. The material's own placement (MaterialInfo) is applied first, then
// the surface's. Surfaces with no entry build as before.

inline constexpr double kMaxSurfaceUvOffset = 1000.0; // metres
inline constexpr double kMinSurfaceTileSize = 0.01;   // metres per repeat
inline constexpr double kMaxSurfaceTileSize = 100.0;

// Checks one placement as plain sentences, with where starting at path (empty: no where): a slot that is 1 to 128
// characters with no control characters, finite offsets and rotation, a tile size in range when set.
Status checkSurfaceUv(const SurfaceUv& uv, const std::string& path);

// Sets the placement of one slot, or takes it off again (placement empty). The list stays sorted by slot with each
// slot once. InvalidValue for what checkSurfaceUv refuses. One undo step.
class SetSurfaceUvCommand : public Command {
public:
    SetSurfaceUvCommand(std::string slot, std::optional<SurfaceUv> placement);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    std::string slot_;
    std::optional<SurfaceUv> placement_;
    std::optional<SurfaceUv> previous_;
};

}
