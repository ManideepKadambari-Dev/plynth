#include "plynth/core/commands/SelectionCommands.h"

#include "plynth/core/SurfaceUvs.h"
#include "plynth/core/commands/FinishCommands.h"
#include "plynth/core/commands/ItemCommands.h"
#include "plynth/core/commands/MaterialCommands.h"
#include "plynth/core/commands/OpeningCommands.h"
#include "plynth/core/commands/RoomCommands.h"
#include "plynth/core/commands/WallCommands.h"

#include <utility>

namespace plynth {

namespace {

// A text that clears a value when empty.
std::optional<std::string> materialValue(const std::string& text)
{
    if (text.empty()) return std::nullopt;
    return text;
}

// Adds the command that changes the texture placement of one surface: the fields the change gives, the
// surface's own placement for the rest.
void addPlacement(CommandGroup& group, const Project& project, const std::string& slot, const PartChange& c)
{
    if (c.uvReset) {
        group.add(std::make_unique<SetSurfaceUvCommand>(slot, std::nullopt));
        return;
    }
    const SurfaceUv* now = findSurfaceUv(project.plan, slot);
    SurfaceUv placement = now ? *now : SurfaceUv{};
    placement.slot = slot;
    if (c.uvOffset) {
        placement.offsetU = (*c.uvOffset)[0];
        placement.offsetV = (*c.uvOffset)[1];
    }
    if (c.uvRotation) placement.rotation = *c.uvRotation;
    if (c.uvTileSize) placement.tileSize = *c.uvTileSize == 0.0 ? std::nullopt : c.uvTileSize;
    group.add(std::make_unique<SetSurfaceUvCommand>(slot, placement));
}

// Says whether a change sets a texture placement.
bool placesTexture(const PartChange& c)
{
    return c.uvOffset || c.uvRotation || c.uvTileSize || c.uvReset;
}

// Adds the commands that change one wall.
Status addWall(CommandGroup& group, const Project& project, const PartRef& part, const PartChange& c)
{
    const Floor* floor = findFloor(project.plan, part.floor);
    const Wall* wall = floor ? findWall(*floor, part.id) : nullptr;
    if (!wall) return fail(ErrorCode::NotFound, "There is no wall " + part.id + ".");
    if (c.thickness) group.add(std::make_unique<SetWallThicknessCommand>(part.id, *c.thickness));
    if (c.height) group.add(std::make_unique<SetWallHeightCommand>(part.id, *c.height));
    if (c.clearHeight) group.add(std::make_unique<SetWallHeightCommand>(part.id, std::nullopt));
    if (c.materialInside) group.add(std::make_unique<SetWallMaterialCommand>(part.id, WallFace::Inside, materialValue(*c.materialInside)));
    if (c.materialOutside) group.add(std::make_unique<SetWallMaterialCommand>(part.id, WallFace::Outside, materialValue(*c.materialOutside)));
    if (placesTexture(c)) {
        if (c.uvSurface.value_or("left") == "left") addPlacement(group, project, wallSideSlot(part.id, WallSide::Left), c);
        if (c.uvSurface.value_or("right") == "right") addPlacement(group, project, wallSideSlot(part.id, WallSide::Right), c);
    }
    return {};
}

// Adds the commands that change one opening.
Status addOpening(CommandGroup& group, const Project& project, const PartRef& part, const PartChange& c)
{
    const Floor* floor = findFloor(project.plan, part.floor);
    const Opening* opening = floor ? findOpening(*floor, part.id) : nullptr;
    if (!opening) return fail(ErrorCode::NotFound, "There is no opening " + part.id + ".");
    if (c.type || c.shape) {
        OpeningStyle style{opening->type, opening->shape, opening->hinge, opening->swing};
        if (c.type) {
            const std::optional<OpeningType> type = openingTypeFromName(*c.type);
            if (!type) return fail(ErrorCode::InvalidValue, "The opening type '" + *c.type + "' is unknown. Use door, window or plain.");
            style.type = *type;
        }
        if (c.shape) style.shape = *c.shape;
        group.add(std::make_unique<SetOpeningStyleCommand>(part.id, style));
    }
    if (c.width || c.height || c.sill) {
        group.add(std::make_unique<ResizeOpeningCommand>(part.id, opening->offset, c.width.value_or(opening->width),
                                                         c.sill.value_or(opening->sill), c.height.value_or(opening->height)));
    }
    if (c.asset) {
        if (c.asset->empty()) {
            group.add(std::make_unique<SetOpeningFrameCommand>(part.id, std::nullopt, true));
        } else {
            group.add(std::make_unique<SetOpeningFrameCommand>(part.id, *c.asset, opening->autoFrame));
        }
    }
    return {};
}

// Adds the commands that change one item.
Status addItem(CommandGroup& group, const Project& project, const PartRef& part, const PartChange& c)
{
    const Floor* floor = findFloor(project.plan, part.floor);
    const Item* item = floor ? findItem(*floor, part.id) : nullptr;
    if (!item) return fail(ErrorCode::NotFound, "There is no item " + part.id + ".");
    if (c.asset) {
        if (c.asset->empty()) return fail(ErrorCode::InvalidValue, "An item needs an asset. Give an asset id.");
        if (!c.assetSize) return fail(ErrorCode::InvalidValue, "The size of the new asset is not known.");
        group.add(std::make_unique<SwapItemAssetCommand>(part.id, *c.asset, *c.assetSize));
    }
    return {};
}

// Adds the commands that change one room.
Status addRoom(CommandGroup& group, const Project& project, const PartRef& part, const PartChange& c)
{
    const Floor* floor = findFloor(project.plan, part.floor);
    const Room* room = floor ? findRoom(*floor, part.id) : nullptr;
    if (!room) return fail(ErrorCode::NotFound, "There is no room " + part.id + ".");
    if (c.type) group.add(std::make_unique<SetRoomTypeCommand>(part.id, materialValue(*c.type)));
    if (c.floorMaterial) group.add(std::make_unique<SetRoomMaterialCommand>(part.id, RoomSurface::Floor, materialValue(*c.floorMaterial)));
    if (c.wallMaterial) group.add(std::make_unique<SetRoomMaterialCommand>(part.id, RoomSurface::Walls, materialValue(*c.wallMaterial)));
    if (c.ceilingMaterial) group.add(std::make_unique<SetRoomMaterialCommand>(part.id, RoomSurface::Ceiling, materialValue(*c.ceilingMaterial)));
    if (placesTexture(c)) {
        if (c.uvSurface.value_or("floor") == "floor") addPlacement(group, project, roomFloorSlot(part.id), c);
        if (c.uvSurface.value_or("ceiling") == "ceiling") addPlacement(group, project, roomCeilingSlot(part.id), c);
    }
    return {};
}

}

BulkChangeCommand::BulkChangeCommand(SelectKind kind, std::vector<PartRef> parts, PartChange change)
    : kind_(kind), parts_(std::move(parts)), change_(std::move(change))
{
}

std::string BulkChangeCommand::name() const
{
    return "Change " + std::to_string(parts_.size()) + " " + std::string(selectKindName(kind_)) + (parts_.size() == 1 ? "" : "s");
}

// Builds one command per change per part on the first call, then applies them as a group.
Status BulkChangeCommand::apply(Project& project)
{
    if (parts_.empty()) return fail(ErrorCode::InvalidValue, "No part is selected.");
    if (const Status s = checkPartChange(kind_, change_); !s.ok()) return s;
    if (!group_) {
        auto group = std::make_unique<CommandGroup>(name());
        for (const PartRef& part : parts_) {
            Status s;
            switch (kind_) {
            case SelectKind::Wall: s = addWall(*group, project, part, change_); break;
            case SelectKind::Opening: s = addOpening(*group, project, part, change_); break;
            case SelectKind::Item: s = addItem(*group, project, part, change_); break;
            case SelectKind::Room: s = addRoom(*group, project, part, change_); break;
            }
            if (!s.ok()) return s;
        }
        group_ = std::move(group);
    }
    return group_->apply(project);
}

// Takes every part's change back, in the opposite order.
void BulkChangeCommand::undo(Project& project)
{
    if (group_) group_->undo(project);
}

unsigned BulkChangeCommand::changes() const
{
    if (group_) return group_->changes();
    switch (kind_) {
    case SelectKind::Wall: return Change::Walls;
    case SelectKind::Opening: return Change::Openings;
    case SelectKind::Item: return Change::Items;
    case SelectKind::Room: return Change::Rooms;
    }
    return 0;
}

Id BulkChangeCommand::floorId() const
{
    Id shared;
    for (const PartRef& part : parts_) {
        if (shared.empty()) shared = part.floor;
        else if (shared != part.floor) return {};
    }
    return shared;
}

}
