#pragma once

#include "Command.h"
#include "Plan.h"
#include "Status.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Texture placement on one surface (issue 148, plan 0.4.1). Plan::surfaceUvs ("surface_uvs" in plan.json, written
// only when not empty, sorted by slot, each slot once) moves, turns and rescales the texture on the faces of one
// part slot (PartSlots.h, for example "Wall_w3_Left" or "Floor_r2"). A slot name is the one stable surface name
// Plynth has, so a placement survives rebuilds. The build bakes it into the UVs: a face gets its material's
// placement (MaterialInfo uvOffset and uvRotation) first, then its surface's, so building.blend, the FBX, the 3D
// view and every export show the same. The offset moves the texture that many metres along the surface's U and V,
// the rotation turns it counter clockwise, and a tile size replaces the material's tile width (its height keeps the
// material's proportion). Surfaces with no entry build as before.

inline constexpr double kMaxSurfaceUvOffset = 1000.0;  // metres
inline constexpr double kMaxSurfaceUvRotation = 360.0; // degrees either way
inline constexpr double kMinSurfaceTileSize = 0.01;    // metres per repeat
inline constexpr double kMaxSurfaceTileSize = 100.0;
inline constexpr std::size_t kMaxSurfaceSlotLength = 128;

// Checks one placement as plain sentences, with where starting at path (empty: no where): a slot of 1 to 128
// letters, digits and "_", offsets from -1000 to 1000 metres, a rotation from -360 to 360 degrees, a tile size
// from 0.01 to 100 metres when set.
Status checkSurfaceUv(const SurfaceUv& uv, const std::string& path);

// Says whether a placement changes nothing: no offset, no rotation and the material's tile size.
bool surfaceUvIsEmpty(const SurfaceUv& uv);

// The placement of a slot in the plan, or null.
const SurfaceUv* findSurfaceUv(const Plan& plan, std::string_view slot);

// The part slot names (PartSlots.h) of one side of a wall and of a room's floor and ceiling.
std::string wallSideSlot(std::string_view wall, WallSide side);
std::string roomFloorSlot(std::string_view room);
std::string roomCeilingSlot(std::string_view room);

// Sets the placement of one slot, or takes it off again (placement empty, or one that changes nothing). The
// placement's own slot is replaced by the command's. The list stays sorted by slot with each slot once.
// InvalidValue for what checkSurfaceUv refuses. Taking off a slot that has no placement changes nothing. One undo
// step.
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
    std::vector<SurfaceUv> before_;
};

}
