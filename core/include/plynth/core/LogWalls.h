#pragma once

#include "Geometry.h"
#include "Plan.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Log walls (issue 140, plan 0.4.3; WallKind::Log, "kind": "log", and Wall::log, "log" in plan.json, written only
// when set). Courses of logs of the log size swept along each log wall, crossing and sticking out overhang metres at
// the corners with the notch, cut at every opening's outline course by course. isSolidWall is false for a log wall
// and wallBuildsOwnOpenings is true (Columns.h); its openings get their fills as on any wall. SetWallKindCommand
// with Log sets the wall's thickness to the log size.
//
// Profiles and notches are registry entries: one file each in core/src/walls/logs/ with a LogProfileRegistrar or
// LogNotchRegistrar at namespace scope. Built in profiles: "round", "square", "d_shaped". Built in notches:
// "saddle", "dovetail", "butt".
//
// The part maker "log_walls" (order 11, kind "log_wall", group "structure", collision boxes per course) builds the
// logs. The part asset host "log_wall" has the role corner (fit Box over each corner crossing) on the wall id.

// The cross section of one log.
class LogProfile {
public:
    virtual ~LogProfile() = default;

    // Stable lower case id stored in plan.json, for example "round".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Round".
    virtual std::string_view name() const = 0;
    // Profiles are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // The outline of the section of a log of this size, x across the wall and y up from the course's bottom,
    // anticlockwise.
    virtual std::vector<Vec2> section(double size) const = 0;
};

// How logs cross at a corner.
class LogNotch {
public:
    virtual ~LogNotch() = default;

    // Stable lower case id stored in plan.json, for example "saddle".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Saddle".
    virtual std::string_view name() const = 0;
    // Notches are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // Whether the logs stick out past the corner (false for a butt joint).
    virtual bool crosses() const { return true; }
};

// Add a profile or a notch. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerLogProfile(std::unique_ptr<LogProfile> profile);
bool registerLogNotch(std::unique_ptr<LogNotch> notch);

// Register a profile or a notch while the program starts.
struct LogProfileRegistrar {
    explicit LogProfileRegistrar(std::unique_ptr<LogProfile> profile);
};
struct LogNotchRegistrar {
    explicit LogNotchRegistrar(std::unique_ptr<LogNotch> notch);
};

// The profile or notch with this id. Null when there is none.
const LogProfile* findLogProfile(std::string_view id);
const LogNotch* findLogNotch(std::string_view id);

// Every registered profile or notch, sorted by sortKey and then id.
std::vector<const LogProfile*> allLogProfiles();
std::vector<const LogNotch*> allLogNotches();

// Checks the values of a log wall as plain sentences, with where starting at path (empty: no where). These are the
// rules of plan.json.
Status checkLogWallValues(const LogWall& log, const std::string& path);

}
