#include "plynth/core/commands/SiteCommands.h"

#include "plynth/core/Site.h"

#include <algorithm>
#include <set>
#include <utility>

namespace plynth {

namespace {

// What a boundary is called in the undo list.
std::string boundaryWord(const SiteBoundary& boundary)
{
    return boundary.kind == BoundaryKind::Wall ? "boundary wall" : "fence";
}

// What a surface is called in the undo list.
std::string surfaceWord(const SiteSurface& surface)
{
    return std::string(siteSurfaceKindName(surface.kind));
}

// The refusal for a boundary that is not there.
Status noBoundary(const Id& id)
{
    return fail(ErrorCode::NotFound, "There is no fence or boundary wall " + id + ".");
}

// The refusal for a site surface that is not there.
Status noSurface(const Id& id)
{
    return fail(ErrorCode::NotFound, "There is no site surface " + id + ".");
}

// Refuses gate ids that are used twice in the list, or used in the plan by something other than the gates the
// boundary has now.
Status checkGateIds(const Plan& plan, const std::vector<Gate>& gates, const SiteBoundary* current)
{
    std::set<Id> seen;
    for (const Gate& gate : gates) {
        if (gate.id.empty()) continue;
        if (!seen.insert(gate.id).second) return fail(ErrorCode::AlreadyExists, "The gate id " + gate.id + " is used twice.");
        const bool own = current && std::any_of(current->gates.begin(), current->gates.end(),
                                                [&](const Gate& g) { return g.id == gate.id; });
        if (!own && idInUse(plan, gate.id)) return fail(ErrorCode::AlreadyExists, "The id " + gate.id + " is already used.");
    }
    return {};
}

// Gives every gate without an id a new one, one at a time, so each sees the ones before it.
void giveGateIds(Plan& plan, SiteBoundary& boundary)
{
    for (Gate& gate : boundary.gates) {
        if (gate.id.empty()) gate.id = newId(plan, kGateIdPrefix);
    }
}

}

AddBoundaryCommand::AddBoundaryCommand(SiteBoundary boundary) : boundary_(std::move(boundary))
{
    boundary_.id.clear();
    for (Gate& gate : boundary_.gates) gate.id.clear();
}

// The id of the new boundary, empty until the first apply.
const Id& AddBoundaryCommand::newBoundaryId() const
{
    return boundary_.id;
}

std::string AddBoundaryCommand::name() const
{
    return "Add " + boundaryWord(boundary_);
}

// Checks the boundary and adds it at the end of the site's list, with new ids the first time.
Status AddBoundaryCommand::apply(Project& project)
{
    Plan& plan = project.plan;
    if (const Status s = checkSiteBoundary(boundary_); !s.ok()) return s;
    if (!boundary_.id.empty() && idInUse(plan, boundary_.id)) {
        return fail(ErrorCode::AlreadyExists, "The id " + boundary_.id + " is already used.");
    }
    if (const Status s = checkGateIds(plan, boundary_.gates, nullptr); !s.ok()) return s;
    SiteBoundary boundary = boundary_;
    if (boundary.id.empty()) boundary.id = newId(plan, kBoundaryIdPrefix);
    plan.site.boundaries.push_back(std::move(boundary));
    giveGateIds(plan, plan.site.boundaries.back());
    boundary_ = plan.site.boundaries.back();
    return {};
}

// Removes the boundary that apply added.
void AddBoundaryCommand::undo(Project& project)
{
    std::erase_if(project.plan.site.boundaries, [&](const SiteBoundary& b) { return b.id == boundary_.id; });
}

unsigned AddBoundaryCommand::changes() const
{
    return Change::Outdoor;
}

SetBoundaryCommand::SetBoundaryCommand(Id boundaryId, SiteBoundary values, int mergeKey)
    : boundaryId_(std::move(boundaryId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = boundaryId_;
}

std::string SetBoundaryCommand::name() const
{
    return "Change " + boundaryWord(values_);
}

// Checks the values and replaces everything but the id, keeping the old boundary for undo.
Status SetBoundaryCommand::apply(Project& project)
{
    SiteBoundary* boundary = findBoundary(project.plan, boundaryId_);
    if (!boundary) return noBoundary(boundaryId_);
    if (const Status s = checkSiteBoundary(values_); !s.ok()) return s;
    if (const Status s = checkGateIds(project.plan, values_.gates, boundary); !s.ok()) return s;
    previous_ = *boundary;
    *boundary = values_;
    giveGateIds(project.plan, *boundary);
    values_ = *boundary;
    return {};
}

// Puts the boundary back as it was.
void SetBoundaryCommand::undo(Project& project)
{
    if (SiteBoundary* boundary = findBoundary(project.plan, boundaryId_)) *boundary = previous_;
}

unsigned SetBoundaryCommand::changes() const
{
    return Change::Outdoor;
}

// Folds the next change of the same boundary and key into this one, so a drag undoes in one step.
bool SetBoundaryCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetBoundaryCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->boundaryId_ != boundaryId_) return false;
    values_ = other->values_;
    return true;
}

RemoveBoundaryCommand::RemoveBoundaryCommand(Id boundaryId) : boundaryId_(std::move(boundaryId)) {}

std::string RemoveBoundaryCommand::name() const
{
    return "Remove " + boundaryWord(removed_);
}

// Takes the boundary and its gates out of the site, remembering where it was.
Status RemoveBoundaryCommand::apply(Project& project)
{
    std::vector<SiteBoundary>& boundaries = project.plan.site.boundaries;
    SiteBoundary* boundary = findBoundary(project.plan, boundaryId_);
    if (!boundary) return noBoundary(boundaryId_);
    removed_ = *boundary;
    index_ = static_cast<std::size_t>(boundary - boundaries.data());
    boundaries.erase(boundaries.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the boundary back in its old place.
void RemoveBoundaryCommand::undo(Project& project)
{
    std::vector<SiteBoundary>& boundaries = project.plan.site.boundaries;
    const std::size_t at = std::min(index_, boundaries.size());
    boundaries.insert(boundaries.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveBoundaryCommand::changes() const
{
    return Change::Outdoor;
}

AddSiteSurfaceCommand::AddSiteSurfaceCommand(SiteSurface surface) : surface_(std::move(surface))
{
    surface_.id.clear();
}

// The id of the new surface, empty until the first apply.
const Id& AddSiteSurfaceCommand::newSurfaceId() const
{
    return surface_.id;
}

std::string AddSiteSurfaceCommand::name() const
{
    return "Add " + surfaceWord(surface_);
}

// Checks the surface and adds it at the end of the site's list, on top of the ones before it.
Status AddSiteSurfaceCommand::apply(Project& project)
{
    Plan& plan = project.plan;
    if (const Status s = checkSiteSurface(surface_); !s.ok()) return s;
    SiteSurface surface = surface_;
    if (surface.id.empty()) {
        surface.id = newId(plan, kSiteSurfaceIdPrefix);
    } else if (idInUse(plan, surface.id)) {
        return fail(ErrorCode::AlreadyExists, "The id " + surface.id + " is already used.");
    }
    surface_.id = surface.id;
    plan.site.surfaces.push_back(std::move(surface));
    return {};
}

// Removes the surface that apply added.
void AddSiteSurfaceCommand::undo(Project& project)
{
    std::erase_if(project.plan.site.surfaces, [&](const SiteSurface& s) { return s.id == surface_.id; });
}

unsigned AddSiteSurfaceCommand::changes() const
{
    return Change::Outdoor;
}

SetSiteSurfaceCommand::SetSiteSurfaceCommand(Id surfaceId, SiteSurface values, int mergeKey)
    : surfaceId_(std::move(surfaceId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = surfaceId_;
}

std::string SetSiteSurfaceCommand::name() const
{
    return "Change " + surfaceWord(values_);
}

// Checks the values and replaces everything but the id, keeping the old surface for undo.
Status SetSiteSurfaceCommand::apply(Project& project)
{
    SiteSurface* surface = findSiteSurface(project.plan, surfaceId_);
    if (!surface) return noSurface(surfaceId_);
    if (const Status s = checkSiteSurface(values_); !s.ok()) return s;
    previous_ = *surface;
    *surface = values_;
    return {};
}

// Puts the surface back as it was.
void SetSiteSurfaceCommand::undo(Project& project)
{
    if (SiteSurface* surface = findSiteSurface(project.plan, surfaceId_)) *surface = previous_;
}

unsigned SetSiteSurfaceCommand::changes() const
{
    return Change::Outdoor;
}

// Folds the next change of the same surface and key into this one, so a drag undoes in one step.
bool SetSiteSurfaceCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetSiteSurfaceCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->surfaceId_ != surfaceId_) return false;
    values_ = other->values_;
    return true;
}

RemoveSiteSurfaceCommand::RemoveSiteSurfaceCommand(Id surfaceId) : surfaceId_(std::move(surfaceId)) {}

std::string RemoveSiteSurfaceCommand::name() const
{
    return "Remove " + surfaceWord(removed_);
}

// Takes the surface out of the site, remembering where it was.
Status RemoveSiteSurfaceCommand::apply(Project& project)
{
    std::vector<SiteSurface>& surfaces = project.plan.site.surfaces;
    SiteSurface* surface = findSiteSurface(project.plan, surfaceId_);
    if (!surface) return noSurface(surfaceId_);
    removed_ = *surface;
    index_ = static_cast<std::size_t>(surface - surfaces.data());
    surfaces.erase(surfaces.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the surface back in its old place, so the overlap order stays.
void RemoveSiteSurfaceCommand::undo(Project& project)
{
    std::vector<SiteSurface>& surfaces = project.plan.site.surfaces;
    const std::size_t at = std::min(index_, surfaces.size());
    surfaces.insert(surfaces.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveSiteSurfaceCommand::changes() const
{
    return Change::Outdoor;
}

SetSiteGroundCommand::SetSiteGroundCommand(SiteGround ground) : ground_(std::move(ground)) {}

std::string SetSiteGroundCommand::name() const
{
    return "Change ground";
}

// Checks the ground values and sets them, keeping the old ones for undo.
Status SetSiteGroundCommand::apply(Project& project)
{
    if (const Status s = checkSiteGround(ground_); !s.ok()) return s;
    previous_ = project.plan.site.ground;
    project.plan.site.ground = ground_;
    return {};
}

// Puts the ground back as it was.
void SetSiteGroundCommand::undo(Project& project)
{
    project.plan.site.ground = previous_;
}

unsigned SetSiteGroundCommand::changes() const
{
    return Change::Outdoor;
}

SetFoundationCommand::SetFoundationCommand(Foundation foundation) : foundation_(std::move(foundation)) {}

std::string SetFoundationCommand::name() const
{
    return "Change foundation band";
}

// Checks the foundation values and sets them, keeping the old ones for undo.
Status SetFoundationCommand::apply(Project& project)
{
    if (const Status s = checkFoundation(foundation_); !s.ok()) return s;
    previous_ = project.plan.foundation;
    project.plan.foundation = foundation_;
    return {};
}

// Puts the foundation band back as it was.
void SetFoundationCommand::undo(Project& project)
{
    project.plan.foundation = previous_;
}

unsigned SetFoundationCommand::changes() const
{
    return Change::Outdoor;
}

}
