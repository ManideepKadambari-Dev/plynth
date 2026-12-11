#include "plynth/core/commands/ShapeCommands.h"

#include "plynth/core/Decals.h"
#include "plynth/core/Items.h"
#include "plynth/core/PlanShapes.h"
#include "plynth/core/Railings.h"
#include "plynth/core/SplitLevels.h"

#include "StackSupport.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// The flags a shell change sets: it is wall, roof and room together.
constexpr unsigned kShellChanges = Change::Walls | Change::Rooms | Change::Roofs | Change::Outdoor;

// A wall decal must stand on a wall of its own floor.
Status checkDecalWall(const Floor& floor, const Decal& decal)
{
    if (decal.surface == DecalSurface::Wall && decal.wall && !findWall(floor, *decal.wall)) {
        return fail(ErrorCode::NotFound, "There is no wall " + *decal.wall + " on floor " + floor.id + ".");
    }
    return {};
}

// Checks a decal's values, its wall and its asset.
Status checkDecal(const Floor& floor, const Decal& decal)
{
    if (Status s = checkDecalValues(decal, {}); !s.ok()) return s;
    if (Status s = checkDecalWall(floor, decal); !s.ok()) return s;
    if (decal.asset) {
        if (Status s = checkPartAssetValues(*decal.asset, {}); !s.ok()) return s;
    }
    return {};
}

// Checks a shell with the ids of its openings still empty: each gets a stand in id for the check.
Status checkShell(const Shell& shell)
{
    Shell copy = shell;
    for (std::size_t i = 0; i < copy.openings.size(); ++i) {
        if (copy.openings[i].id.empty()) copy.openings[i].id = "pending" + std::to_string(i);
    }
    if (Status s = checkShellValues(copy, {}); !s.ok()) return s;
    for (std::size_t i = 0; i < copy.openings.size(); ++i) {
        for (std::size_t k = i + 1; k < copy.openings.size(); ++k) {
            if (copy.openings[i].id == copy.openings[k].id) {
                return fail(ErrorCode::AlreadyExists, "The shell opening id " + copy.openings[i].id + " is used more than once.");
            }
        }
    }
    return {};
}

// Gives every opening of the shell at the end of the floor's list that has no id a new one, one at a time so the
// next draw sees the one before.
void mintOpeningIds(Plan& plan, Shell& shell)
{
    for (std::size_t i = 0; i < shell.openings.size(); ++i) {
        if (shell.openings[i].id.empty()) shell.openings[i].id = newId(plan, kShellOpeningIdPrefix);
    }
}

}

SetRoomLevelCommand::SetRoomLevelCommand(Id roomId, double offset) : roomId_(std::move(roomId)), offset_(offset) {}

std::string SetRoomLevelCommand::name() const
{
    return "Set room level";
}

// Checks the offset and puts it on the room.
Status SetRoomLevelCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, roomId_);
    Room* room = floor ? findRoom(*floor, roomId_) : nullptr;
    if (!room) return fail(ErrorCode::NotFound, "There is no room " + roomId_ + ".");
    if (Status s = checkLevelOffset(offset_, {}); !s.ok()) return s;
    floorId_ = floor->id;
    previous_ = room->levelOffset;
    room->levelOffset = offset_;
    return {};
}

// Puts the old offset back.
void SetRoomLevelCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (Room* room = floor ? findRoom(*floor, roomId_) : nullptr) room->levelOffset = previous_;
}

unsigned SetRoomLevelCommand::changes() const
{
    return Change::Rooms | Change::Walls;
}

Id SetRoomLevelCommand::floorId() const
{
    return floorId_;
}

SetRoomCeilingCommand::SetRoomCeilingCommand(Id roomId, std::optional<double> height)
    : roomId_(std::move(roomId)), height_(height)
{
}

std::string SetRoomCeilingCommand::name() const
{
    return "Set room ceiling height";
}

// Checks the height against the floor and puts it on the room.
Status SetRoomCeilingCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, roomId_);
    Room* room = floor ? findRoom(*floor, roomId_) : nullptr;
    if (!room) return fail(ErrorCode::NotFound, "There is no room " + roomId_ + ".");
    if (height_) {
        if (Status s = checkRoomCeilingHeight(*height_, floor->ceilingHeight, {}); !s.ok()) return s;
    }
    floorId_ = floor->id;
    previous_ = room->ceilingHeight;
    room->ceilingHeight = height_;
    // Ceiling items hang from the ceiling as it will be built, which is held to what the floors allow.
    ceilingItems_.clear();
    const std::optional<Plan> limited = limitedLevels(project.plan);
    if (limited) {
        Floor held = *findFloor(*limited, floor->id);
        std::vector<Item> moved;
        followCeilings(held, moved);
        for (const Item& old : moved) {
            Item* item = findItem(*floor, old.id);
            const Item* changed = findItem(held, old.id);
            if (!item || !changed || item->z == changed->z) continue;
            ceilingItems_.push_back(*item);
            item->z = changed->z;
        }
    } else {
        followCeilings(*floor, ceilingItems_);
    }
    return {};
}

// Puts the old height back, and the ceiling items where they were.
void SetRoomCeilingCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Room* room = findRoom(*floor, roomId_)) room->ceilingHeight = previous_;
    detail::restoreItems(*floor, ceilingItems_);
}

unsigned SetRoomCeilingCommand::changes() const
{
    return Change::Rooms | Change::Walls | Change::Items;
}

Id SetRoomCeilingCommand::floorId() const
{
    return floorId_;
}

SetFloorStepsAtDoorsCommand::SetFloorStepsAtDoorsCommand(Id floorId, bool stepsAtDoors)
    : floorId_(std::move(floorId)), stepsAtDoors_(stepsAtDoors)
{
}

std::string SetFloorStepsAtDoorsCommand::name() const
{
    return "Set steps at doors";
}

// Sets the flag on the floor.
Status SetFloorStepsAtDoorsCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    previous_ = floor->stepsAtDoors;
    floor->stepsAtDoors = stepsAtDoors_;
    return {};
}

// Puts the old value back.
void SetFloorStepsAtDoorsCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) floor->stepsAtDoors = previous_;
}

unsigned SetFloorStepsAtDoorsCommand::changes() const
{
    return Change::Floors | Change::Rooms;
}

Id SetFloorStepsAtDoorsCommand::floorId() const
{
    return floorId_;
}

SetOpeningJaliCommand::SetOpeningJaliCommand(Id openingId, std::optional<JaliFill> jali)
    : openingId_(std::move(openingId)), jali_(std::move(jali))
{
}

std::string SetOpeningJaliCommand::name() const
{
    return jali_ ? "Set jali screen" : "Clear jali screen";
}

// Checks the pattern and puts it on the opening with the fill "jali", or takes it off.
Status SetOpeningJaliCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, openingId_);
    Opening* opening = floor ? findOpening(*floor, openingId_) : nullptr;
    if (!opening) return fail(ErrorCode::NotFound, "There is no opening " + openingId_ + ".");
    if (jali_) {
        if (Status s = checkJaliValues(*jali_, {}); !s.ok()) return s;
        if (jali_->asset) {
            if (Status s = checkPartAssetValues(*jali_->asset, {}); !s.ok()) return s;
        }
    }
    floorId_ = floor->id;
    previousJali_ = opening->jali;
    previousFill_ = opening->fill;
    if (jali_) {
        opening->jali = jali_;
        opening->fill = "jali";
    } else {
        opening->jali.reset();
        if (opening->fill && *opening->fill == "jali") opening->fill.reset();
    }
    return {};
}

// Puts the old pattern and fill back.
void SetOpeningJaliCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Opening* opening = floor ? findOpening(*floor, openingId_) : nullptr;
    if (!opening) return;
    opening->jali = previousJali_;
    opening->fill = previousFill_;
}

unsigned SetOpeningJaliCommand::changes() const
{
    return Change::Openings;
}

Id SetOpeningJaliCommand::floorId() const
{
    return floorId_;
}

SetWallLeanCommand::SetWallLeanCommand(Id wallId, double lean, double batter)
    : wallId_(std::move(wallId)), lean_(lean), batter_(batter)
{
}

std::string SetWallLeanCommand::name() const
{
    return "Set wall lean";
}

// Checks the lean and batter against the wall and puts them on it.
Status SetWallLeanCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, wallId_);
    Wall* wall = floor ? findWall(*floor, wallId_) : nullptr;
    if (!wall) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    if (Status s = checkWallLean(lean_, batter_, {}); !s.ok()) return s;
    if (Status s = checkBatterFits(batter_, wall->thickness, {}); !s.ok()) return s;
    floorId_ = floor->id;
    previousLean_ = wall->lean;
    previousBatter_ = wall->batter;
    wall->lean = lean_;
    wall->batter = batter_;
    return {};
}

// Puts the old lean and batter back.
void SetWallLeanCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Wall* wall = floor ? findWall(*floor, wallId_) : nullptr;
    if (!wall) return;
    wall->lean = previousLean_;
    wall->batter = previousBatter_;
}

unsigned SetWallLeanCommand::changes() const
{
    return Change::Walls | Change::Openings | Change::Rooms;
}

Id SetWallLeanCommand::floorId() const
{
    return floorId_;
}

AddDecalCommand::AddDecalCommand(Id floorId, Decal decal) : floorId_(std::move(floorId)), decal_(std::move(decal))
{
    decal_.id.clear();
}

// The id of the new decal, empty until the first apply.
const Id& AddDecalCommand::newDecalId() const
{
    return decal_.id;
}

std::string AddDecalCommand::name() const
{
    return "Add decal";
}

// Checks the decal and adds it at the end of the floor's list, with the same id on redo.
Status AddDecalCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (Status s = checkDecal(*floor, decal_); !s.ok()) return s;
    Decal added = decal_;
    if (added.id.empty()) added.id = newId(project.plan, kDecalIdPrefix);
    decal_.id = added.id;
    floor->decals.push_back(std::move(added));
    return {};
}

// Removes the decal that apply added.
void AddDecalCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->decals, [&](const Decal& d) { return d.id == decal_.id; });
}

unsigned AddDecalCommand::changes() const
{
    return Change::Outdoor;
}

Id AddDecalCommand::floorId() const
{
    return floorId_;
}

PlaceDecalsCommand::PlaceDecalsCommand(Id floorId, std::string rule, std::string decal, unsigned seed)
    : floorId_(std::move(floorId)), rule_(std::move(rule)), decal_(std::move(decal)), seed_(seed)
{
}

const std::vector<Id>& PlaceDecalsCommand::addedIds() const
{
    return added_;
}

std::string PlaceDecalsCommand::name() const
{
    return "Place decals";
}

// Works out the decals of the rule and adds each to the floor with a new id.
Status PlaceDecalsCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    const DecalRule* rule = findDecalRule(rule_);
    if (!rule) return fail(ErrorCode::NotFound, "There is no decal rule " + rule_ + ".");
    const DecalEntry* entry = findDecalEntry(decal_.empty() ? rule->defaultDecal() : std::string_view(decal_));
    if (!entry) return fail(ErrorCode::NotFound, "There is no decal " + decal_ + " in the decal library.");
    std::vector<Decal> placed = rule->place(*floor, *entry, seed_);
    if (placed.empty()) return fail(ErrorCode::InvalidValue, "The rule " + rule_ + " finds no place for a decal on this floor.");
    for (const Decal& decal : placed) {
        if (Status s = checkDecal(*floor, decal); !s.ok()) return s;
    }
    added_.clear();
    for (Decal& decal : placed) {
        decal.id = newId(project.plan, kDecalIdPrefix);
        added_.push_back(decal.id);
        floor->decals.push_back(std::move(decal));
    }
    return {};
}

// Removes the decals that apply added.
void PlaceDecalsCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->decals, [&](const Decal& d) { return std::find(added_.begin(), added_.end(), d.id) != added_.end(); });
}

unsigned PlaceDecalsCommand::changes() const
{
    return Change::Outdoor;
}

Id PlaceDecalsCommand::floorId() const
{
    return floorId_;
}

SetDecalCommand::SetDecalCommand(Id decalId, Decal values) : decalId_(std::move(decalId)), values_(std::move(values))
{
    values_.id = decalId_;
}

std::string SetDecalCommand::name() const
{
    return "Change decal";
}

// Checks the new values and puts them on the decal, keeping its id.
Status SetDecalCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, decalId_);
    Decal* decal = floor ? findDecal(*floor, decalId_) : nullptr;
    if (!decal) return fail(ErrorCode::NotFound, "There is no decal " + decalId_ + ".");
    if (Status s = checkDecal(*floor, values_); !s.ok()) return s;
    floorId_ = floor->id;
    previous_ = *decal;
    *decal = values_;
    decal->style.reset(); // an edited decal is the user's, so the next style keeps it
    return {};
}

// Puts the decal back as it was.
void SetDecalCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (Decal* decal = floor ? findDecal(*floor, decalId_) : nullptr) *decal = previous_;
}

unsigned SetDecalCommand::changes() const
{
    return Change::Outdoor;
}

Id SetDecalCommand::floorId() const
{
    return floorId_;
}

AddShellCommand::AddShellCommand(Id floorId, Shell shell) : floorId_(std::move(floorId)), shell_(std::move(shell))
{
    shell_.id.clear();
}

// The id of the new shell, empty until the first apply.
const Id& AddShellCommand::newShellId() const
{
    return shell_.id;
}

std::string AddShellCommand::name() const
{
    return "Add shell";
}

// Checks the shell and adds it at the end of the floor's list, with the same ids on redo.
Status AddShellCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (Status s = checkShell(shell_); !s.ok()) return s;
    Shell added = shell_;
    if (added.id.empty()) added.id = newId(project.plan, kShellIdPrefix);
    for (const ShellOpening& o : added.openings) {
        if (!o.id.empty() && idInUse(project.plan, o.id)) {
            return fail(ErrorCode::AlreadyExists, "The id " + o.id + " is already used.");
        }
    }
    floor->shells.push_back(std::move(added));
    mintOpeningIds(project.plan, floor->shells.back());
    shell_ = floor->shells.back();
    return {};
}

// Removes the shell that apply added.
void AddShellCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->shells, [&](const Shell& s) { return s.id == shell_.id; });
}

unsigned AddShellCommand::changes() const
{
    return kShellChanges;
}

Id AddShellCommand::floorId() const
{
    return floorId_;
}

SetShellCommand::SetShellCommand(Id shellId, Shell values) : shellId_(std::move(shellId)), values_(std::move(values))
{
    values_.id = shellId_;
}

std::string SetShellCommand::name() const
{
    return "Change shell";
}

// Checks the new values and puts them on the shell, keeping its id and giving new openings their ids.
Status SetShellCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, shellId_);
    Shell* shell = floor ? findShell(*floor, shellId_) : nullptr;
    if (!shell) return fail(ErrorCode::NotFound, "There is no shell " + shellId_ + ".");
    if (Status s = checkShell(values_); !s.ok()) return s;
    for (const ShellOpening& o : values_.openings) {
        if (o.id.empty()) continue;
        const bool ownOpening = std::any_of(shell->openings.begin(), shell->openings.end(),
                                            [&](const ShellOpening& own) { return own.id == o.id; });
        if (!ownOpening && idInUse(project.plan, o.id)) {
            return fail(ErrorCode::AlreadyExists, "The id " + o.id + " is already used.");
        }
    }
    floorId_ = floor->id;
    previous_ = *shell;
    *shell = values_;
    mintOpeningIds(project.plan, *shell);
    values_ = *shell;
    return {};
}

// Puts the shell back as it was.
void SetShellCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (Shell* shell = floor ? findShell(*floor, shellId_) : nullptr) *shell = previous_;
}

unsigned SetShellCommand::changes() const
{
    return kShellChanges;
}

Id SetShellCommand::floorId() const
{
    return floorId_;
}

SetRoomGalleryCommand::SetRoomGalleryCommand(Id roomId, bool railing, std::optional<std::string> style)
    : roomId_(std::move(roomId)), railing_(railing), style_(std::move(style))
{
}

std::string SetRoomGalleryCommand::name() const
{
    return "Set gallery railing";
}

// Checks the style and puts the rail settings on the room.
Status SetRoomGalleryCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, roomId_);
    Room* room = floor ? findRoom(*floor, roomId_) : nullptr;
    if (!room) return fail(ErrorCode::NotFound, "There is no room " + roomId_ + ".");
    std::optional<std::string> style = style_;
    if (style && style->empty()) style.reset();
    if (style && !findRailingStyle(*style)) {
        return fail(ErrorCode::InvalidValue, "There is no railing style " + *style + ".");
    }
    floorId_ = floor->id;
    previousRailing_ = room->galleryRailing;
    previousStyle_ = room->galleryRailingStyle;
    room->galleryRailing = railing_;
    room->galleryRailingStyle = style;
    return {};
}

// Puts the old rail settings back.
void SetRoomGalleryCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Room* room = floor ? findRoom(*floor, roomId_) : nullptr;
    if (!room) return;
    room->galleryRailing = previousRailing_;
    room->galleryRailingStyle = previousStyle_;
}

unsigned SetRoomGalleryCommand::changes() const
{
    return Change::Rooms;
}

Id SetRoomGalleryCommand::floorId() const
{
    return floorId_;
}


}
