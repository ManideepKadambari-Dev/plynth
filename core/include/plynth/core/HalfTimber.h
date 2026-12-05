#pragma once

#include "Geometry.h"
#include "Plan.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Half-timber framing (issue 139, plan 0.4.3; Wall::halfTimber, "half_timber" in plan.json, written only when set).
// Timber members on one face of a wall: posts at the corners, at opening jambs and at most spacing apart, rails at
// the bottom, top, sill and head lines, and the pattern's braces in each bay between them. Members never cross an
// opening. depth 0 is flush: built kHalfTimberFlushDepth proud, so the wall face is never split by material.
//
// Patterns are registry entries (HalfTimberPattern): one file each in core/src/walls/timber/ with a
// HalfTimberPatternRegistrar at namespace scope. Built in: "panels", "braced", "close_studding", "cross".
//
// The part maker "half_timber" (order 13, kind "half_timber", group "structure") builds the members. The part asset
// host "half_timber" has the role bay (fit Panel per bay) on the wall id; when the asset fits every bay it replaces
// every member.

inline constexpr double kHalfTimberFlushDepth = 0.005; // metres

// One bay of a framed face, in the face's own frame: along the wall from left to right, up from bottom to top, in
// metres.
struct TimberBay {
    double left = 0.0;
    double right = 0.0;
    double bottom = 0.0;
    double top = 0.0;

    bool operator==(const TimberBay&) const = default;
};

// One member as a centre line in the same frame as its bay.
struct TimberMember {
    Vec2 start;
    Vec2 end;

    bool operator==(const TimberMember&) const = default;
};

// A half-timber pattern: the members it adds inside one bay, besides the posts and rails every pattern has.
class HalfTimberPattern {
public:
    virtual ~HalfTimberPattern() = default;

    // Stable lower case id stored in plan.json, for example "braced".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Braced".
    virtual std::string_view name() const = 0;
    // Patterns are listed by this key, then by id.
    virtual int sortKey() const = 0;
    virtual std::vector<TimberMember> members(const TimberBay& bay, const HalfTimber& timber) const = 0;
};

// Adds a pattern. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerHalfTimberPattern(std::unique_ptr<HalfTimberPattern> pattern);

// Registers a pattern while the program starts.
struct HalfTimberPatternRegistrar {
    explicit HalfTimberPatternRegistrar(std::unique_ptr<HalfTimberPattern> pattern);
};

// The pattern with this id. Null when there is none.
const HalfTimberPattern* findHalfTimberPattern(std::string_view id);

// Every registered pattern, sorted by sortKey and then id.
std::vector<const HalfTimberPattern*> allHalfTimberPatterns();

// Checks the values of half-timber framing as plain sentences, with where starting at path (empty: no where). These
// are the rules of plan.json.
Status checkHalfTimberValues(const HalfTimber& timber, const std::string& path);

}
