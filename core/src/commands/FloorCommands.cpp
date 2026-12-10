#include "plynth/core/commands/FloorCommands.h"

#include "plynth/core/Openings.h"

#include "CommandSupport.h"
#include "StackSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include <string>
#include <utility>

namespace plynth {

SetFloorImageCommand::SetFloorImageCommand(Id floorId, std::optional<std::string> image)
    : floorId_(std::move(floorId)), image_(std::move(image))
{
}

std::string SetFloorImageCommand::name() const
{
    return image_ ? "Set plan image" : "Clear plan image";
}

// Sets or clears the image of the floor, remembering the old one.
Status SetFloorImageCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (image_ && image_->empty()) return fail(ErrorCode::InvalidValue, "The plan image path is empty.");
    previous_ = floor->image;
    floor->image = image_;
    return {};
}

// Puts the old image back.
void SetFloorImageCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) floor->image = previous_;
}

unsigned SetFloorImageCommand::changes() const
{
    return Change::FloorImage;
}

Id SetFloorImageCommand::floorId() const
{
    return floorId_;
}

SetScaleCommand::SetScaleCommand(std::optional<double> pixelsPerMetre) : pixelsPerMetre_(pixelsPerMetre) {}

SetScaleCommand::SetScaleCommand(std::optional<double> pixelsPerMetre, ScaleKeep keep)
    : pixelsPerMetre_(pixelsPerMetre), keep_(keep)
{
}

// True when the last apply moved marks.
bool SetScaleCommand::movedMarks() const
{
    return moved_;
}

std::string SetScaleCommand::name() const
{
    return pixelsPerMetre_ ? "Set scale" : "Clear scale";
}

// Sets or clears the scale. When an old scale changes and marks keep their image place, their metre values are
// rescaled and the floors are saved whole so undo is exact.
Status SetScaleCommand::apply(Project& project)
{
    if (pixelsPerMetre_ && !detail::isPositive(*pixelsPerMetre_)) {
        return fail(ErrorCode::InvalidValue, "The scale must be a number above zero.");
    }
    previous_ = project.plan.scale.pixelsPerMetre;
    moved_ = false;
    previousFloors_.clear();
    if (keep_ == ScaleKeep::ImagePositions && previous_ && pixelsPerMetre_ && *previous_ != *pixelsPerMetre_) {
        bool hasMarks = !project.plan.roofSections.empty() || !project.plan.stairCores.empty() || !project.plan.frames.empty();
        for (const Floor& f : project.plan.floors) {
            if (!f.points.empty() || !f.openings.empty() || !f.items.empty() || !f.stairs.empty() || !f.lights.empty() ||
                !f.lightStrips.empty()) {
                hasMarks = true;
            }
        }
        if (hasMarks) {
            const double factor = *previous_ / *pixelsPerMetre_;
            previousFloors_ = project.plan.floors;
            previousRoofSections_ = project.plan.roofSections;
            previousCores_ = project.plan.stairCores;
            previousFrames_ = project.plan.frames;
            for (Floor& f : project.plan.floors) {
                const ImageOffset o = f.imageOffset;
                const auto about = [&](double& x, double& y) {
                    x = o.x + (x - o.x) * factor;
                    y = o.y + (y - o.y) * factor;
                };
                for (Point& p : f.points) about(p.x, p.y);
                for (Item& i : f.items) about(i.x, i.y);
                for (Stair& s : f.stairs) about(s.x, s.y);
                for (LightMarker& l : f.lights) about(l.x, l.y);
                for (LightStrip& l : f.lightStrips) {
                    for (PlanXY& p : l.points) about(p.x, p.y);
                }
                for (Wall& w : f.walls) w.bulge *= factor;
                for (Opening& op : f.openings) op.offset *= factor;
            }
            for (RoofSection& r : project.plan.roofSections) {
                const Floor* f = findFloor(project.plan, r.floor);
                const ImageOffset o = f ? f->imageOffset : ImageOffset{};
                r.x = o.x + (r.x - o.x) * factor;
                r.y = o.y + (r.y - o.y) * factor;
            }
            for (StairCore& c : project.plan.stairCores) {
                const Floor* f = findFloor(project.plan, c.fromFloor);
                const ImageOffset o = f ? f->imageOffset : ImageOffset{};
                for (PlanXY& p : c.outline) {
                    p.x = o.x + (p.x - o.x) * factor;
                    p.y = o.y + (p.y - o.y) * factor;
                }
            }
            for (FacadeFrame& f : project.plan.frames) {
                f.start *= factor;
                f.end *= factor;
            }
            moved_ = true;
        }
    }
    project.plan.scale.pixelsPerMetre = pixelsPerMetre_;
    return {};
}

// Puts the old scale back, and the old floors when marks were moved.
void SetScaleCommand::undo(Project& project)
{
    project.plan.scale.pixelsPerMetre = previous_;
    if (moved_) {
        project.plan.floors = previousFloors_;
        project.plan.roofSections = previousRoofSections_;
        project.plan.stairCores = previousCores_;
        project.plan.frames = previousFrames_;
    }
}

unsigned SetScaleCommand::changes() const
{
    return moved_ ? (Change::Scale | Change::Points | Change::Walls | Change::Openings | Change::Items | Change::Stairs | Change::Roofs |
                     Change::Lights)
                  : Change::Scale;
}

}

namespace plynth {

SetCeilingHeightCommand::SetCeilingHeightCommand(Id floorId, double height, int mergeKey)
    : floorId_(std::move(floorId)), height_(height), mergeKey_(mergeKey)
{
}

std::string SetCeilingHeightCommand::name() const
{
    return "Set ceiling height";
}

// Sets the ceiling height unless an opening on a wall that follows it would end up above the wall, or a light
// strip above the ceiling.
Status SetCeilingHeightCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (!detail::isPositive(height_)) {
        return fail(ErrorCode::InvalidValue, "The ceiling height must be a number above zero.");
    }
    for (const Opening& o : floor->openings) {
        const Wall* wall = findWall(*floor, o.wall);
        if (!wall || wall->height) continue;
        if (o.sill + o.height > height_ + kOpeningTouchTolerance) {
            char text[48];
            std::snprintf(text, sizeof text, "%.2f m", height_);
            return fail(ErrorCode::InvalidValue,
                        "The opening " + o.id + " would reach above the wall " + wall->id + ", which would be " + text + " high.");
        }
    }
    for (const LightStrip& l : floor->lightStrips) {
        if (l.z > height_ + 1e-9) {
            return fail(ErrorCode::InvalidValue, "The light strip " + l.id + " would be above the ceiling. Lower it first.");
        }
    }
    previous_ = floor->ceilingHeight;
    floor->ceilingHeight = height_;
    ceilingItems_.clear();
    followCeilings(*floor, ceilingItems_);
    return {};
}

// Puts the old ceiling height back, and the ceiling items where they were.
void SetCeilingHeightCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    floor->ceilingHeight = previous_;
    detail::restoreItems(*floor, ceilingItems_);
}

unsigned SetCeilingHeightCommand::changes() const
{
    return Change::Floors | Change::Items;
}

Id SetCeilingHeightCommand::floorId() const
{
    return floorId_;
}

// Takes over the later height of the same floor in the same series of changes.
bool SetCeilingHeightCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetCeilingHeightCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->floorId_ != floorId_) return false;
    height_ = other->height_;
    detail::mergeSaved(ceilingItems_, other->ceilingItems_);
    return true;
}

}

namespace plynth {

namespace {

// A name without the spaces at its ends.
std::string trimmed(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

}

// Picks the next free "Floor N" name, counting on from the number of floors.
std::string nextFloorName(const Plan& plan)
{
    std::size_t number = plan.floors.size() + 1;
    const auto taken = [&](const std::string& name) {
        return std::any_of(plan.floors.begin(), plan.floors.end(), [&](const Floor& floor) { return floor.name == name; });
    };
    while (taken("Floor " + std::to_string(number))) ++number;
    return "Floor " + std::to_string(number);
}

AddFloorCommand::AddFloorCommand(std::string name, std::optional<std::size_t> position)
    : name_(std::move(name)), position_(position)
{
}

// The id the floor got.
const Id& AddFloorCommand::newFloorId() const
{
    return id_;
}

std::string AddFloorCommand::name() const
{
    return "Add floor";
}

// Adds an empty floor at the wanted place in plan order.
Status AddFloorCommand::apply(Project& project)
{
    const std::string text = trimmed(name_);
    if (text.empty()) return fail(ErrorCode::InvalidValue, "The floor name is empty.");
    std::vector<Floor>& floors = project.plan.floors;
    if (position_ && *position_ > floors.size()) {
        return fail(ErrorCode::InvalidValue, "The floor position is past the top floor.");
    }
    if (id_.empty()) id_ = newId(project.plan, kFloorIdPrefix);
    if (idInUse(project.plan, id_)) return fail(ErrorCode::AlreadyExists, "The id " + id_ + " is already used.");
    Floor floor;
    floor.id = id_;
    floor.name = text;
    floor.ceilingHeight = project.settings.defaults.ceilingHeight;
    floor.slabThickness = kDefaultSlabThickness;
    const std::size_t at = position_ ? *position_ : floors.size();
    floors.insert(floors.begin() + static_cast<std::ptrdiff_t>(at), std::move(floor));
    return {};
}

// Takes the floor out again.
void AddFloorCommand::undo(Project& project)
{
    std::vector<Floor>& floors = project.plan.floors;
    for (auto it = floors.begin(); it != floors.end(); ++it) {
        if (it->id == id_) {
            floors.erase(it);
            return;
        }
    }
}

unsigned AddFloorCommand::changes() const
{
    return Change::Floors;
}

Id AddFloorCommand::floorId() const
{
    return id_;
}

RemoveFloorCommand::RemoveFloorCommand(Id floorId) : floorId_(std::move(floorId)) {}

std::string RemoveFloorCommand::name() const
{
    return "Remove floor";
}

// Removes the floor and the roof entries tied to it, and clears the ground floor when it was this one, keeping
// all of it for undo.
Status RemoveFloorCommand::apply(Project& project)
{
    std::vector<Floor>& floors = project.plan.floors;
    const auto index = floorIndex(project.plan, floorId_);
    if (!index) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (floors.size() == 1) return fail(ErrorCode::InvalidValue, "The only floor cannot be removed.");
    index_ = *index;
    removed_ = floors[index_];
    floors.erase(floors.begin() + static_cast<std::ptrdiff_t>(index_));
    removedSections_.clear();
    std::vector<RoofSection>& sections = project.plan.roofSections;
    for (std::size_t i = 0; i < sections.size();) {
        if (sections[i].floor == floorId_) {
            removedSections_.emplace_back(i + removedSections_.size(), sections[i]);
            sections.erase(sections.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    clearedGround_ = project.plan.groundFloor == floorId_;
    if (clearedGround_) project.plan.groundFloor.reset();
    return {};
}

// Puts the floor, its roof entries and the ground floor back as they were.
void RemoveFloorCommand::undo(Project& project)
{
    if (!removed_) return;
    std::vector<Floor>& floors = project.plan.floors;
    floors.insert(floors.begin() + static_cast<std::ptrdiff_t>(std::min(index_, floors.size())), *removed_);
    if (clearedGround_) project.plan.groundFloor = floorId_;
    std::vector<RoofSection>& sections = project.plan.roofSections;
    for (const auto& [at, section] : removedSections_) {
        sections.insert(sections.begin() + static_cast<std::ptrdiff_t>(std::min(at, sections.size())), section);
    }
}

unsigned RemoveFloorCommand::changes() const
{
    return Change::Floors | Change::Points | Change::Walls | Change::Rooms | Change::Openings | Change::Items | Change::Stairs |
           Change::Roofs | Change::Lights;
}

SetFloorNameCommand::SetFloorNameCommand(Id floorId, std::string name) : floorId_(std::move(floorId)), name_(std::move(name)) {}

std::string SetFloorNameCommand::name() const
{
    return "Rename floor";
}

// Gives the floor its new name.
Status SetFloorNameCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    const std::string text = trimmed(name_);
    if (text.empty()) return fail(ErrorCode::InvalidValue, "The floor name is empty.");
    previous_ = floor->name;
    floor->name = text;
    return {};
}

// Puts the old name back.
void SetFloorNameCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) floor->name = previous_;
}

unsigned SetFloorNameCommand::changes() const
{
    return Change::Floors;
}

Id SetFloorNameCommand::floorId() const
{
    return floorId_;
}

SetSlabThicknessCommand::SetSlabThicknessCommand(Id floorId, double thickness, int mergeKey)
    : floorId_(std::move(floorId)), thickness_(thickness), mergeKey_(mergeKey)
{
}

std::string SetSlabThicknessCommand::name() const
{
    return "Set slab thickness";
}

// Sets the slab thickness of the floor.
Status SetSlabThicknessCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (!std::isfinite(thickness_) || thickness_ < kMinSlabThickness || thickness_ > kMaxSlabThickness) {
        return fail(ErrorCode::InvalidValue, "The slab thickness must be from 0.05 to 1 metre.");
    }
    previous_ = floor->slabThickness;
    floor->slabThickness = thickness_;
    return {};
}

// Puts the old thickness back.
void SetSlabThicknessCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) floor->slabThickness = previous_;
}

unsigned SetSlabThicknessCommand::changes() const
{
    return Change::Floors;
}

Id SetSlabThicknessCommand::floorId() const
{
    return floorId_;
}

// Takes over the later thickness of the same floor in the same series of changes.
bool SetSlabThicknessCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetSlabThicknessCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->floorId_ != floorId_) return false;
    thickness_ = other->thickness_;
    return true;
}

SetFloorImageOffsetCommand::SetFloorImageOffsetCommand(Id floorId, ImageOffset offset, bool moveMarks, int mergeKey)
    : floorId_(std::move(floorId)), offset_(offset), moveMarks_(moveMarks), mergeKey_(mergeKey)
{
}

std::string SetFloorImageOffsetCommand::name() const
{
    return "Move plan image";
}

// Moves the image offset and, when asked, every mark of the floor by the same amount.
Status SetFloorImageOffsetCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (!std::isfinite(offset_.x) || !std::isfinite(offset_.y)) {
        return fail(ErrorCode::InvalidValue, "The image offset must be a finite number.");
    }
    previousFloor_ = *floor;
    previousSections_ = project.plan.roofSections;
    const double dx = offset_.x - floor->imageOffset.x;
    const double dy = offset_.y - floor->imageOffset.y;
    floor->imageOffset = offset_;
    if (moveMarks_) {
        for (Point& p : floor->points) {
            p.x += dx;
            p.y += dy;
        }
        for (Item& i : floor->items) {
            i.x += dx;
            i.y += dy;
        }
        for (Stair& s : floor->stairs) {
            s.x += dx;
            s.y += dy;
        }
        for (LightMarker& l : floor->lights) {
            l.x += dx;
            l.y += dy;
        }
        for (LightStrip& l : floor->lightStrips) {
            for (PlanXY& p : l.points) {
                p.x += dx;
                p.y += dy;
            }
        }
        for (RoofSection& r : project.plan.roofSections) {
            if (r.floor != floorId_) continue;
            r.x += dx;
            r.y += dy;
        }
    }
    return {};
}

// Puts the floor and the roof entries back exactly as they were.
void SetFloorImageOffsetCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) *floor = previousFloor_;
    project.plan.roofSections = previousSections_;
}

unsigned SetFloorImageOffsetCommand::changes() const
{
    unsigned flags = Change::FloorImage;
    if (moveMarks_) {
        flags |= Change::Points | Change::Walls | Change::Openings | Change::Items | Change::Stairs | Change::Roofs | Change::Lights;
    }
    return flags;
}

Id SetFloorImageOffsetCommand::floorId() const
{
    return floorId_;
}

// Takes over the later offset of the same floor in the same series of changes.
bool SetFloorImageOffsetCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetFloorImageOffsetCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->floorId_ != floorId_ || other->moveMarks_ != moveMarks_) {
        return false;
    }
    offset_ = other->offset_;
    return true;
}

}

namespace plynth {

namespace {

using IdMap = std::map<Id, Id>;

// The copy of an id, or the id itself when it was not copied.
Id mapped(const IdMap& map, const Id& id)
{
    const auto it = map.find(id);
    return it == map.end() ? id : it->second;
}

std::optional<Id> mapped(const IdMap& map, const std::optional<Id>& id)
{
    if (!id) return id;
    return mapped(map, *id);
}

// Says whether a floor holds any object.
bool hasContent(const Floor& f)
{
    return !(f.points.empty() && f.walls.empty() && f.rooms.empty() && f.openings.empty() && f.items.empty() &&
             f.stairs.empty() && f.lights.empty() && f.decks.empty() && f.railings.empty() && f.canopies.empty() &&
             f.dormers.empty() && f.lightStrips.empty() && f.slatScreens.empty() && f.flats.empty() &&
             f.voids.empty() && f.fixtures.empty() && f.decals.empty() && f.shells.empty());
}

// Fills the empty floor at index with a copy of src, giving every object a fresh id. Each object goes into the plan
// as soon as it has its id, so the next id never clashes with it.
void copyContent(Plan& plan, std::size_t index, const Floor& src, bool top, std::vector<SkippedStair>& skipped)
{
    const auto fresh = [&](std::string_view prefix) { return newId(plan, prefix); };
    const auto floor = [&]() -> Floor& { return plan.floors[index]; };
    floor().image = src.image;
    floor().ceilingHeight = src.ceilingHeight;
    floor().slabThickness = src.slabThickness;
    floor().imageOffset = src.imageOffset;

    IdMap points, walls, rooms, openings, items, stairs, decks;
    for (const Point& p : src.points) {
        Point c = p;
        c.id = fresh(kPointIdPrefix);
        points[p.id] = c.id;
        floor().points.push_back(std::move(c));
    }
    for (const Wall& w : src.walls) {
        Wall c = w;
        c.id = fresh(kWallIdPrefix);
        walls[w.id] = c.id;
        c.from = mapped(points, w.from);
        c.to = mapped(points, w.to);
        floor().walls.push_back(c);
        for (std::size_t i = 0; i < w.cladding.size(); ++i) {
            floor().walls.back().cladding[i].id = fresh(kCladdingIdPrefix);
        }
    }
    for (const Room& r : src.rooms) {
        Room c = r;
        c.id = fresh(kRoomIdPrefix);
        rooms[r.id] = c.id;
        for (Id& wall : c.walls) wall = mapped(walls, wall);
        floor().rooms.push_back(std::move(c));
    }
    for (const Opening& o : src.openings) {
        Opening c = o;
        c.id = fresh(kOpeningIdPrefix);
        openings[o.id] = c.id;
        c.wall = mapped(walls, o.wall);
        floor().openings.push_back(std::move(c));
    }
    for (const Flat& f : src.flats) {
        Flat c = f;
        c.id = fresh(kFlatIdPrefix);
        for (Id& room : c.rooms) room = mapped(rooms, room);
        c.frontDoor = mapped(openings, f.frontDoor);
        floor().flats.push_back(std::move(c));
    }
    for (const Item& it : src.items) {
        Item c = it;
        c.id = fresh(kItemIdPrefix);
        items[it.id] = c.id;
        c.room = mapped(rooms, it.room);
        c.wall = mapped(walls, it.wall);
        floor().items.push_back(std::move(c));
    }
    for (Item& it : floor().items) it.on = mapped(items, it.on);
    for (const Stair& s : src.stairs) {
        if ((top && !s.rise && !s.down) || (s.down && index == 0)) {
            skipped.push_back({floor().id, s.id});
            continue;
        }
        Stair c = s;
        c.id = fresh(kStairIdPrefix);
        stairs[s.id] = c.id;
        if (c.toFloor) {
            const auto reaches = floorIndex(plan, *c.toFloor);
            if (!reaches || *reaches <= index) {
                c.toFloor.reset();
                skipped.push_back({floor().id, s.id, true});
            }
        }
        floor().stairs.push_back(std::move(c));
    }
    for (const LightMarker& l : src.lights) {
        LightMarker c = l;
        c.id = fresh(kLightIdPrefix);
        c.room = mapped(rooms, l.room);
        floor().lights.push_back(std::move(c));
    }
    for (const Deck& d : src.decks) {
        Deck c = d;
        c.id = fresh(kDeckIdPrefix);
        decks[d.id] = c.id;
        floor().decks.push_back(std::move(c));
    }
    for (const Railing& r : src.railings) {
        Railing c = r;
        c.id = fresh(kRailingIdPrefix);
        c.host = mapped(decks, r.host);
        floor().railings.push_back(std::move(c));
    }
    for (const Canopy& k : src.canopies) {
        Canopy c = k;
        c.id = fresh(kCanopyIdPrefix);
        floor().canopies.push_back(std::move(c));
    }
    for (const Dormer& d : src.dormers) {
        Dormer c = d;
        c.id = fresh(kDormerIdPrefix);
        floor().dormers.push_back(std::move(c));
    }
    for (const LightStrip& l : src.lightStrips) {
        if (l.stair && stairs.find(*l.stair) == stairs.end()) continue; // its stair was left off
        LightStrip c = l;
        c.id = fresh(kLightStripIdPrefix);
        c.stair = mapped(stairs, l.stair);
        floor().lightStrips.push_back(std::move(c));
    }
    for (const SlatScreen& s : src.slatScreens) {
        SlatScreen c = s;
        c.id = fresh(kSlatScreenIdPrefix);
        c.wall = mapped(walls, s.wall);
        floor().slatScreens.push_back(std::move(c));
    }
    for (const Column& k : src.columns) {
        Column c = k;
        c.id = fresh(kColumnIdPrefix);
        floor().columns.push_back(std::move(c));
    }
    for (const Pergola& p : src.pergolas) {
        Pergola c = p;
        c.id = fresh(kPergolaIdPrefix);
        floor().pergolas.push_back(std::move(c));
    }
    for (const Awning& a : src.awnings) {
        Awning c = a;
        c.id = fresh(kAwningIdPrefix);
        c.wall = mapped(walls, a.wall);
        floor().awnings.push_back(std::move(c));
    }
    for (const FacadeBand& b : src.bands) {
        FacadeBand c = b;
        c.id = fresh(kBandIdPrefix);
        for (Id& wall : c.walls) wall = mapped(walls, wall);
        floor().bands.push_back(std::move(c));
    }
    for (const LightWell& w : src.lightWells) {
        LightWell c = w;
        c.id = fresh(kLightWellIdPrefix);
        floor().lightWells.push_back(std::move(c));
    }
    for (const BayWindow& b : src.bayWindows) {
        BayWindow c = b;
        c.id = fresh(kBayWindowIdPrefix);
        c.wall = mapped(walls, b.wall);
        // A range of floors is counted from the floor it was drawn on, so a copy keeps this floor only.
        c.toFloor.reset();
        floor().bayWindows.push_back(std::move(c));
    }
    for (const FloorVoid& v : src.voids) {
        FloorVoid c = v;
        c.id = fresh(kFloorVoidIdPrefix);
        c.toFloor.reset();
        floor().voids.push_back(std::move(c));
    }
    for (const FixtureSet& f : src.fixtures) {
        FixtureSet c = f;
        c.id = fresh(kFixtureSetIdPrefix);
        c.room = mapped(rooms, f.room);
        floor().fixtures.push_back(std::move(c));
    }
    for (const Decal& d : src.decals) {
        Decal c = d;
        c.id = fresh(kDecalIdPrefix);
        if (d.wall) c.wall = mapped(walls, *d.wall);
        floor().decals.push_back(std::move(c));
    }
    for (const Shell& sh : src.shells) {
        Shell c = sh;
        c.id = fresh(kShellIdPrefix);
        floor().shells.push_back(std::move(c));
        for (ShellOpening& o : floor().shells.back().openings) o.id = fresh(kShellOpeningIdPrefix);
    }
    floor().stepsAtDoors = src.stepsAtDoors;
}

}

CopyFloorCommand::CopyFloorCommand(Id source, std::size_t newFloors, std::vector<Id> existingTargets, bool replace)
    : source_(std::move(source)), newFloors_(newFloors), existing_(std::move(existingTargets)), replace_(replace)
{
}

const std::vector<Id>& CopyFloorCommand::targetFloorIds() const
{
    return targets_;
}

const std::vector<SkippedStair>& CopyFloorCommand::skippedStairs() const
{
    return skipped_;
}

std::string CopyFloorCommand::name() const
{
    return "Copy floor";
}

// Checks the source and the targets, then adds the new floors and fills every target with a copy. The result is
// kept, so a redo puts back the same floors with the same ids.
Status CopyFloorCommand::apply(Project& project)
{
    Plan& plan = project.plan;
    if (done_) {
        if (plan.floors != floorsBefore_ || plan.roofSections != sectionsBefore_) {
            return fail(ErrorCode::InvalidValue, "The plan changed since the floor was copied.");
        }
        plan.floors = floorsAfter_;
        plan.roofSections = sectionsAfter_;
        return {};
    }
    const auto sourceIndex = floorIndex(plan, source_);
    if (!sourceIndex) return fail(ErrorCode::NotFound, "There is no floor " + source_ + ".");
    if (newFloors_ > kMaxCopiedFloors) {
        return fail(ErrorCode::InvalidValue, "At most " + std::to_string(kMaxCopiedFloors) + " floors can be added at once.");
    }
    if (newFloors_ == 0 && existing_.empty()) {
        return fail(ErrorCode::InvalidValue, "Say how many new floors to add or which floors to copy onto.");
    }
    std::set<Id> seen;
    for (const Id& id : existing_) {
        const Floor* target = findFloor(plan, id);
        if (!target) return fail(ErrorCode::NotFound, "There is no floor " + id + ".");
        if (id == source_) return fail(ErrorCode::InvalidValue, "A floor cannot be copied onto itself.");
        if (!seen.insert(id).second) return fail(ErrorCode::InvalidValue, "The floor " + id + " is listed twice.");
        if (!replace_ && hasContent(*target)) {
            return fail(ErrorCode::InvalidValue, "The floor " + id + " already has things on it. Copying replaces them.");
        }
    }

    floorsBefore_ = plan.floors;
    sectionsBefore_ = plan.roofSections;
    const Floor source = plan.floors[*sourceIndex];
    const std::vector<RoofSection> sourceSections = [&] {
        std::vector<RoofSection> out;
        for (const RoofSection& s : plan.roofSections) {
            if (s.floor == source_) out.push_back(s);
        }
        return out;
    }();

    targets_.clear();
    skipped_.clear();
    for (std::size_t i = 0; i < newFloors_; ++i) {
        Floor shell;
        shell.id = newId(plan, kFloorIdPrefix);
        shell.name = nextFloorName(plan);
        targets_.push_back(shell.id);
        plan.floors.insert(plan.floors.begin() + static_cast<std::ptrdiff_t>(*sourceIndex + 1 + i), std::move(shell));
    }
    for (const Id& id : existing_) {
        Floor& target = *findFloor(plan, id);
        const Floor kept{.id = target.id, .name = target.name};
        target = kept;
        std::erase_if(plan.roofSections, [&](const RoofSection& s) { return s.floor == id; });
        targets_.push_back(id);
    }
    for (const Id& id : targets_) {
        const std::size_t index = *floorIndex(plan, id);
        copyContent(plan, index, source, index + 1 == plan.floors.size(), skipped_);
        for (const RoofSection& s : sourceSections) {
            RoofSection c = s;
            c.id = newId(plan, kRoofSectionIdPrefix);
            c.floor = id;
            plan.roofSections.push_back(std::move(c));
        }
    }
    if (const Status s = checkPlan(plan); !s.ok()) {
        plan.floors = floorsBefore_;
        plan.roofSections = sectionsBefore_;
        targets_.clear();
        skipped_.clear();
        return s;
    }
    floorsAfter_ = plan.floors;
    sectionsAfter_ = plan.roofSections;
    done_ = true;
    return {};
}

// Puts the floors and roof entries back as they were.
void CopyFloorCommand::undo(Project& project)
{
    project.plan.floors = floorsBefore_;
    project.plan.roofSections = sectionsBefore_;
}

unsigned CopyFloorCommand::changes() const
{
    return Change::Floors | Change::FloorImage | Change::Points | Change::Walls | Change::Rooms | Change::Openings |
           Change::Items | Change::Stairs | Change::Roofs | Change::Lights | Change::Outdoor;
}

}
