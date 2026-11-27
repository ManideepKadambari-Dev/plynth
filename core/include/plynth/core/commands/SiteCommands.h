#pragma once

#include "../Command.h"

#include <cstddef>
#include <string>

namespace plynth {

// The site and the foundation band (Site.h). Site objects are not on a floor: floorId() is empty.

// Adds a fence or boundary wall (its id and its gates' ids are ignored; new ones are newId with
// kBoundaryIdPrefix and kGateIdPrefix, the same on redo). checkSiteBoundary.
class AddBoundaryCommand : public Command {
public:
    explicit AddBoundaryCommand(SiteBoundary boundary);

    const Id& newBoundaryId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;

private:
    SiteBoundary boundary_;
};

// Replaces every value of a boundary except its id. Gates without an id get new ones (the same on redo); gates
// keep theirs. Same mergeKey rule as SetDeckCommand. NotFound, checkSiteBoundary.
class SetBoundaryCommand : public Command {
public:
    SetBoundaryCommand(Id boundaryId, SiteBoundary values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    Id boundaryId_;
    SiteBoundary values_;
    int mergeKey_;
    SiteBoundary previous_;
};

// Removes a boundary with its gates. NotFound.
class RemoveBoundaryCommand : public Command {
public:
    explicit RemoveBoundaryCommand(Id boundaryId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;

private:
    Id boundaryId_;
    SiteBoundary removed_;
    std::size_t index_ = 0;
};

// Adds a path, driveway, paving or lawn (id ignored; newId with kSiteSurfaceIdPrefix). checkSiteSurface.
class AddSiteSurfaceCommand : public Command {
public:
    explicit AddSiteSurfaceCommand(SiteSurface surface);

    const Id& newSurfaceId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;

private:
    SiteSurface surface_;
};

// Replaces every value of a site surface except its id. Same mergeKey rule. NotFound, checkSiteSurface.
class SetSiteSurfaceCommand : public Command {
public:
    SetSiteSurfaceCommand(Id surfaceId, SiteSurface values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    Id surfaceId_;
    SiteSurface values_;
    int mergeKey_;
    SiteSurface previous_;
};

// Removes a site surface. NotFound.
class RemoveSiteSurfaceCommand : public Command {
public:
    explicit RemoveSiteSurfaceCommand(Id surfaceId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;

private:
    Id surfaceId_;
    SiteSurface removed_;
    std::size_t index_ = 0;
};

// Sets the ground plane. checkSiteGround.
class SetSiteGroundCommand : public Command {
public:
    explicit SetSiteGroundCommand(SiteGround ground);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;

private:
    SiteGround ground_;
    SiteGround previous_;
};

// Sets the foundation band. checkFoundation.
class SetFoundationCommand : public Command {
public:
    explicit SetFoundationCommand(Foundation foundation);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;

private:
    Foundation foundation_;
    Foundation previous_;
};

}
