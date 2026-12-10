#pragma once

#include "Plan.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Jali patterns (issue 135) are registry entries. A built-in pattern is one file in core/src/jali/patterns/ with a
// JaliPatternRegistrar at namespace scope, so adding one never means editing existing code. The registry holds
// what the plan, the CLI and the app need to know: the id stored in a JaliFill, its name and one sentence about it.
// The holes themselves are cut by the Blender worker, which has an entry with the same id in its own registry
// (blender/plynth/jali). A pattern the worker does not know is built as the default pattern with a warning.
//
// The pattern "image" (kJaliImagePattern) is not a registry entry: it is the user's picture as the mask.

inline constexpr std::string_view kJaliImagePattern = "image";
inline constexpr std::string_view kDefaultJaliPattern = "lattice";

class JaliPattern {
public:
    virtual ~JaliPattern() = default;

    // Stable lower case id stored in plan.json, for example "hexagonal".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Hexagonal".
    virtual std::string_view name() const = 0;
    // One plain sentence on how it looks.
    virtual std::string_view description() const = 0;
};

// Adds a pattern. False, and it is dropped, when its id is taken, is "image" or is not a well formed lower case name.
bool registerJaliPattern(std::unique_ptr<JaliPattern> pattern);

struct JaliPatternRegistrar {
    explicit JaliPatternRegistrar(std::unique_ptr<JaliPattern> pattern);
};

// The pattern with this id. Null when there is none (and for "image").
const JaliPattern* findJaliPattern(std::string_view id);

// Every pattern, sorted by id.
std::vector<const JaliPattern*> allJaliPatterns();

// Checks that the pattern of a jali is "image" or registered (NotFound otherwise, naming the ids there are).
Status checkJaliPattern(const JaliFill& jali);

}
