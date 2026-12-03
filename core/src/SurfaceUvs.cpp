#include "plynth/core/SurfaceUvs.h"

#include "plynth/core/PartSlots.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace plynth {

namespace {

// Says whether a slot name is 1 to 128 letters, digits and "_".
bool isSlotName(std::string_view slot)
{
    if (slot.empty() || slot.size() > kMaxSurfaceSlotLength) return false;
    return std::all_of(slot.begin(), slot.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

}

// Checks one placement.
Status checkSurfaceUv(const SurfaceUv& uv, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!isSlotName(uv.slot)) {
        return bad("The surface \"" + uv.slot + "\" is not a part slot name: 1 to 128 letters, digits and _, such as Wall_w3_Left.",
                   "slot");
    }
    for (const double v : {uv.offsetU, uv.offsetV}) {
        if (!std::isfinite(v) || std::fabs(v) > kMaxSurfaceUvOffset) {
            return bad("The texture offset must be from -1000 to 1000 metres each way.", "offset");
        }
    }
    if (!std::isfinite(uv.rotation) || std::fabs(uv.rotation) > kMaxSurfaceUvRotation) {
        return bad("The texture rotation must be from -360 to 360 degrees.", "rotation");
    }
    if (uv.tileSize && !(std::isfinite(*uv.tileSize) && *uv.tileSize >= kMinSurfaceTileSize && *uv.tileSize <= kMaxSurfaceTileSize)) {
        return bad("The tile size must be from 0.01 to 100 metres.", "tile_size");
    }
    return {};
}

// Says whether a placement changes nothing.
bool surfaceUvIsEmpty(const SurfaceUv& uv)
{
    return uv.offsetU == 0.0 && uv.offsetV == 0.0 && uv.rotation == 0.0 && !uv.tileSize;
}

// The placement of a slot in the plan.
const SurfaceUv* findSurfaceUv(const Plan& plan, std::string_view slot)
{
    const auto it = std::find_if(plan.surfaceUvs.begin(), plan.surfaceUvs.end(), [&](const SurfaceUv& uv) { return uv.slot == slot; });
    return it == plan.surfaceUvs.end() ? nullptr : &*it;
}

// The part slot of one side of a wall.
std::string wallSideSlot(std::string_view wall, WallSide side)
{
    return "Wall_" + plainSlotName(wall) + (side == WallSide::Left ? "_Left" : "_Right");
}

// The part slot of a room's floor.
std::string roomFloorSlot(std::string_view room)
{
    return "Floor_" + plainSlotName(room);
}

// The part slot of a room's ceiling.
std::string roomCeilingSlot(std::string_view room)
{
    return "Ceiling_" + plainSlotName(room);
}

SetSurfaceUvCommand::SetSurfaceUvCommand(std::string slot, std::optional<SurfaceUv> placement)
    : slot_(std::move(slot)), placement_(std::move(placement))
{
}

std::string SetSurfaceUvCommand::name() const
{
    return placement_ ? "Place texture" : "Reset texture placement";
}

// Puts the placement in the sorted list, or takes the slot's placement out.
Status SetSurfaceUvCommand::apply(Project& project)
{
    SurfaceUv wanted = placement_.value_or(SurfaceUv{});
    wanted.slot = slot_;
    if (Status s = checkSurfaceUv(wanted, ""); !s.ok()) return s;
    std::vector<SurfaceUv>& list = project.plan.surfaceUvs;
    before_ = list;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const SurfaceUv& uv) { return uv.slot == slot_; }), list.end());
    if (placement_ && !surfaceUvIsEmpty(wanted)) {
        const auto at = std::find_if(list.begin(), list.end(), [&](const SurfaceUv& uv) { return uv.slot > slot_; });
        list.insert(at, std::move(wanted));
    }
    return {};
}

void SetSurfaceUvCommand::undo(Project& project)
{
    project.plan.surfaceUvs = before_;
}

unsigned SetSurfaceUvCommand::changes() const
{
    return Change::Content;
}

}
