#pragma once

#include "../Command.h"
#include "../Geometry.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Every item command checks the result with checkItemPlacement (Items.h) before changing anything and refuses
// with what it says. Fit and overlap problems never refuse; front ends show them from checkItem. Commands do
// not know the library: the app and the CLI look the asset up with itemAssetFor (catalog/ItemAssets.h) before
// building PlaceItemCommand or SwapItemAssetCommand, and refuse a missing or unmeasured asset themselves.
// After each change of position the item's room is roomAt its position (empty when in no room). A wall item is
// always put flush on its wall again with wallItemPose, on the side its position is on, at the place along the
// wall nearest its position. Moves with the same non zero mergeKey and item merge into one undo step; the app
// takes every key from ToolController::nextMergeKey. Every command here changes Items only.
// Stacks (Stacking.h): what stands on an item comes along in the same undo step. Moving or turning an item moves
// or turns the items on it with it, a change of its height, size or asset lifts them to its new top, and
// removing it or hanging it on a wall lets them down to where it stood.

// Adds an item at the end of the floor's item list, an asset item or a generator item (the caller makes the
// generator's values and size with makeGeneratorUse in Generators.h first). item.id is ignored: the new id comes from newId with
// kItemIdPrefix on the first apply and is kept for redo. rotation is normalized. When item.room is set it must
// be a room of the floor and is kept; otherwise it is roomAt the position. A wall item is put flush as above,
// with z as given and kept fully on the wall (slid inward from an end when it fits; wider than the wall is refused
// by checkItemPlacement). When item.on is set the item stands on that item of the floor, with z its top
// (NotFound for an unknown item, InvalidValue when either hangs on a wall). NotFound for an unknown floor,
// otherwise as checkItemPlacement.
class PlaceItemCommand : public Command {
public:
    PlaceItemCommand(Id floorId, Item item);

    // The id of the new item. Empty until apply has succeeded once.
    const Id& itemId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Item item_;
};

// Moves an item on the plan. A floor item goes to the position as given (the caller snaps it first with
// snapItemPosition). A wall item slides along its wall to the place nearest the position and stays flush.
// z and rotation stay. An item standing on another one stays on it while its centre is over that item's
// footprint; otherwise it goes back on the floor (z 0). NotFound for an unknown item, InvalidValue for a
// position that is not finite.
class MoveItemCommand : public Command {
public:
    MoveItemCommand(Id itemId, Vec2 position, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id itemId_;
    Vec2 position_;
    int mergeKey_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items on it the command changed, as they were
    bool released_ = false;     // it left the item it stood on, in this move or one folded into it
};

// Moves a wall item on its wall face, for the wall view: offset along the wall's true centre line to its
// centre, and z for its bottom. NotFound for an unknown item, InvalidValue for an item that is not on a wall,
// InvalidValue also when offset puts the item past either end of the wall (offset below half its width or above
// the wall's length minus half its width), otherwise as wallItemPose and checkItemPlacement (for example its top
// above the wall).
class MoveItemOnWallCommand : public Command {
public:
    MoveItemOnWallCommand(Id itemId, double offset, double z, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id itemId_;
    double offset_;
    double z_;
    int mergeKey_;
    Id floorId_;
    Item previous_;
};

// Sets the height of an item's bottom above the floor, for floor and wall items. An item standing on another
// one that is set to any height but that item's top no longer stands on it. NotFound for an unknown item,
// otherwise as checkItemPlacement.
class SetItemHeightCommand : public Command {
public:
    SetItemHeightCommand(Id itemId, double z, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id itemId_;
    double z_;
    int mergeKey_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items on it the command changed, as they were
    bool released_ = false;     // it left the item it stood on, in this change or one folded into it
};

// Turns a floor item about its centre to a rotation in degrees (normalized). The position stays. NotFound for
// an unknown item, InvalidValue for a rotation that is not finite or for a wall item (it faces away from its
// wall; detach it first).
class RotateItemCommand : public Command {
public:
    RotateItemCommand(Id itemId, double rotation, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id itemId_;
    double rotation_;
    int mergeKey_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items on it the command changed, as they were
};

// Puts another asset in an item's place, or the same asset with its new size from the library. size is the library size:
// the item takes it and loses any size of its own (Item::assetSize), except that the same asset keeps a size the
// user chose, with the library size remembered as the new asset size. Position and
// rotation stay; a wall item is put flush again for the new depth and keeps its centre height (z becomes the
// old centre minus half the new height, never below 0). Id and room stay. A generator item becomes an asset
// item: its generator is cleared. A different asset clears the item's materials and hidden parts; the same asset
// with a new size keeps them. NotFound for an unknown item, otherwise as checkItemPlacement.
class SwapItemAssetCommand : public Command {
public:
    SwapItemAssetCommand(Id itemId, std::string asset, ItemSize size);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    std::string asset_;
    ItemSize size_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items on it the command changed, as they were
};

// Sets the size of an asset item, or puts it back to the library size. A size sets the item's own width, depth and height
// in metres (Item::size) and remembers the library size in Item::assetSize, so the asset is scaled to it in the build and
// the size_changed check still compares the library with the library size. Choosing the library size again, or an
// empty size, clears assetSize. A wall item keeps its centre height and is put flush again for the new depth; an item
// hanging from the ceiling stays under it; what stands on the item is lifted to its new top, as with a swap.
// Every size must be from kItemSizeMin to kItemSizeMax. NotFound for an unknown item, InvalidValue for a generator item
// (its size comes from its values) or a size outside the limits, otherwise as checkItemPlacement. Changes with the same
// non zero mergeKey and item merge into one undo step, so a drag in the inspector is one undo.
class SetItemSizeCommand : public Command {
public:
    SetItemSizeCommand(Id itemId, std::optional<ItemSize> size, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id itemId_;
    std::optional<ItemSize> size_;
    int mergeKey_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items on it the command changed, as they were
};

// Mounts an item on a wall of its floor, or takes it off. Mounting puts it flush on the side of the wall its
// position is on, at the nearest place along it, slid inward from an end so it stays fully on the wall when it fits
// (an item wider than the wall is refused by checkItemPlacement); z stays when above 0, otherwise it is defaultWallItemZ from
// the project's default sizes. A mounted item no longer stands on anything. Taking it off clears wall and keeps position, rotation and z. NotFound for an
// unknown item or wall, InvalidValue for a wall on another floor, otherwise as checkItemPlacement.
class SetItemWallCommand : public Command {
public:
    SetItemWallCommand(Id itemId, std::optional<Id> wallId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    std::optional<Id> wallId_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items that stood on it, as they were
};

// Hangs an item from its room's ceiling, or takes it off. Hanging it clears its wall and what it stands on, and puts its
// top at the underside of the ceiling of the room its centre is in, false ceiling included (ceilingItemZ in
// Items.h); the items that stood on it come down as when it is hung on a wall. Taking it off clears the flag and
// keeps position, rotation and z. From then on the ceiling commands move a hung item with its ceiling. InvalidValue
// when the item is in no room, or is taller than the space under the ceiling. NotFound for an unknown item,
// otherwise as checkItemPlacement. Doing it to an item already in that state changes nothing.
class SetItemCeilingCommand : public Command {
public:
    SetItemCeilingCommand(Id itemId, bool onCeiling);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    bool onCeiling_;
    Id floorId_;
    Item previous_;
    std::vector<Item> stacked_; // the items that stood on it, as they were
};

// Leans an item: tiltX about its own left to right axis and tiltY about its own front to back axis, in degrees from
// -180 to 180, after its turn on the plan (Item::tiltX). Works for floor, wall and ceiling items. NotFound for an
// unknown item, InvalidValue for a tilt that is not finite or beyond the limit. Changes with the same non zero
// mergeKey and item merge into one undo step.
class SetItemTiltCommand : public Command {
public:
    SetItemTiltCommand(Id itemId, double tiltX, double tiltY, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id itemId_;
    double tiltX_;
    double tiltY_;
    int mergeKey_;
    Id floorId_;
    Item previous_;
};

// Removes an item. The items on it go down to where it stood. NotFound for an unknown item. Undo puts it back
// at the same place in the list.
class RemoveItemCommand : public Command {
public:
    explicit RemoveItemCommand(Id itemId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    Id floorId_;
    Item removed_;
    std::size_t index_ = 0;
    std::vector<Item> released_; // the items that stood on it, as they were
};

}
