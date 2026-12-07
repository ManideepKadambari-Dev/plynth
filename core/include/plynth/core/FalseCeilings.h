#pragma once

#include "Plan.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// False ceilings (issue 154, plan 0.4.3; Room::falseCeiling, "false_ceiling" in plan.json, written only when set). A
// ceiling hung drop metres below the room's ceiling, with cutouts round the ceiling fixtures that cut it
// (CeilingFixtures.h). roomCeilingUnderside (Items.h) is the room's ceiling less the drop.
//
// Styles are registry entries (FalseCeilingStyle): one file each in core/src/ceilings/ with a
// FalseCeilingStyleRegistrar at namespace scope. Built in: "flat", "stepped", "cove" (a hidden light strip in the
// cove when coveLight is on, built as a StripLight) and "coffered".
//
// The part maker "false_ceilings" (order 45, kind "false_ceiling", group "surfaces") builds them. The part asset host
// "false_ceiling" has the role false_ceiling (fit Box over the room, rectangular rooms only) on the room id.

// A false ceiling style. The flags say which fields of FalseCeiling it uses, so the app and the CLI offer only those.
class FalseCeilingStyle {
public:
    virtual ~FalseCeilingStyle() = default;

    // Stable lower case id stored in plan.json, for example "cove".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Cove".
    virtual std::string_view name() const = 0;
    // Styles are listed by this key, then by id.
    virtual int sortKey() const = 0;
    virtual bool usesBorder() const { return false; }
    virtual bool usesStep() const { return false; }
    virtual bool usesCoveLight() const { return false; }
    virtual bool usesCofferSize() const { return false; }
};

// Adds a style. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerFalseCeilingStyle(std::unique_ptr<FalseCeilingStyle> style);

// Registers a style while the program starts.
struct FalseCeilingStyleRegistrar {
    explicit FalseCeilingStyleRegistrar(std::unique_ptr<FalseCeilingStyle> style);
};

// The style with this id. Null when there is none.
const FalseCeilingStyle* findFalseCeilingStyle(std::string_view id);

// Every registered style, sorted by sortKey and then id.
std::vector<const FalseCeilingStyle*> allFalseCeilingStyles();

// Checks the values of a false ceiling as plain sentences, with where starting at path (empty: no where). These are
// the rules of plan.json.
Status checkFalseCeilingValues(const FalseCeiling& ceiling, const std::string& path);

}
