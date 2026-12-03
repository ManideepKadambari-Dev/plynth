#include "plynth/core/commands/BandCommands.h"

#include "plynth/core/FacadeTrim.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// A band and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    FacadeBand* band = nullptr;
};

// Finds a band anywhere in the plan.
Located locate(Project& project, const Id& bandId)
{
    for (Floor& floor : project.plan.floors) {
        if (FacadeBand* band = findBand(floor, bandId)) return {&floor, band};
    }
    return {};
}

}

AddBandCommand::AddBandCommand(Id floorId, FacadeBand band) : floorId_(std::move(floorId)), band_(std::move(band))
{
    band_.id.clear();
}

const Id& AddBandCommand::newBandId() const
{
    return band_.id;
}

std::string AddBandCommand::name() const
{
    return band_.kind == BandKind::Cornice ? "Add cornice" : "Add band";
}

// Checks the band and adds it at the end of the floor's list, with the same id on redo.
Status AddBandCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (Status s = checkBand(band_, *floor); !s.ok()) return s;
    FacadeBand band = band_;
    if (band.id.empty()) band.id = newId(project.plan, kBandIdPrefix);
    band_.id = band.id;
    floor->bands.push_back(std::move(band));
    return {};
}

// Removes the band that apply added.
void AddBandCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->bands, [&](const FacadeBand& b) { return b.id == band_.id; });
}

unsigned AddBandCommand::changes() const
{
    return Change::Outdoor;
}

Id AddBandCommand::floorId() const
{
    return floorId_;
}

SetBandCommand::SetBandCommand(Id bandId, FacadeBand values, int mergeKey)
    : bandId_(std::move(bandId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = bandId_;
}

std::string SetBandCommand::name() const
{
    return "Change band";
}

// Checks the new values and puts them on the band, keeping its id.
Status SetBandCommand::apply(Project& project)
{
    const Located found = locate(project, bandId_);
    if (!found.band) return fail(ErrorCode::NotFound, "There is no band " + bandId_ + ".");
    if (Status s = checkBand(values_, *found.floor); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = *found.band;
    *found.band = values_;
    found.band->id = bandId_;
    return {};
}

// Puts the band back as it was.
void SetBandCommand::undo(Project& project)
{
    const Located found = locate(project, bandId_);
    if (found.band) *found.band = previous_;
}

unsigned SetBandCommand::changes() const
{
    return Change::Outdoor;
}

Id SetBandCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same band in the same drag.
bool SetBandCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetBandCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->bandId_ != bandId_) return false;
    values_ = other->values_;
    return true;
}

SetOpeningSurroundCommand::SetOpeningSurroundCommand(Id openingId, std::optional<OpeningSurround> surround, int mergeKey)
    : openingId_(std::move(openingId)), surround_(std::move(surround)), mergeKey_(mergeKey)
{
}

std::string SetOpeningSurroundCommand::name() const
{
    return "Set opening surround";
}

// Checks the surround and puts it on the opening, or takes it off.
Status SetOpeningSurroundCommand::apply(Project& project)
{
    for (Floor& floor : project.plan.floors) {
        Opening* opening = findOpening(floor, openingId_);
        if (!opening) continue;
        if (surround_) {
            if (Status s = checkSurroundValues(*surround_, ""); !s.ok()) return s;
        }
        floorId_ = floor.id;
        previous_ = opening->surround;
        opening->surround = surround_;
        return {};
    }
    return fail(ErrorCode::NotFound, "There is no opening " + openingId_ + ".");
}

// Puts the old surround back.
void SetOpeningSurroundCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Opening* opening = floor ? findOpening(*floor, openingId_) : nullptr;
    if (opening) opening->surround = previous_;
}

unsigned SetOpeningSurroundCommand::changes() const
{
    return Change::Openings | Change::Outdoor;
}

Id SetOpeningSurroundCommand::floorId() const
{
    return floorId_;
}

// Takes over the later surround of the same opening in the same drag.
bool SetOpeningSurroundCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetOpeningSurroundCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->openingId_ != openingId_) return false;
    surround_ = other->surround_;
    return true;
}

}
