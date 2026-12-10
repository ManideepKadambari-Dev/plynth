#include "plynth/core/JaliPatterns.h"

#include <algorithm>
#include <mutex>

namespace plynth {

namespace {

struct PatternRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<JaliPattern>> patterns;
};

// The one pattern registry, made on first use so registrars in any file can use it while the program starts.
PatternRegistry& patternRegistry()
{
    static PatternRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isLowerName(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

}

// Adds a pattern unless its id is taken, is "image" or is badly formed.
bool registerJaliPattern(std::unique_ptr<JaliPattern> pattern)
{
    if (!pattern) return false;
    const std::string id(pattern->id());
    if (!isLowerName(id) || id == kJaliImagePattern) return false;
    PatternRegistry& r = patternRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.patterns) {
        if (existing->id() == id) return false;
    }
    r.patterns.push_back(std::move(pattern));
    return true;
}

// Adds the pattern to the registry when the program starts.
JaliPatternRegistrar::JaliPatternRegistrar(std::unique_ptr<JaliPattern> pattern)
{
    registerJaliPattern(std::move(pattern));
}

// Finds a pattern by its id.
const JaliPattern* findJaliPattern(std::string_view id)
{
    PatternRegistry& r = patternRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& pattern : r.patterns) {
        if (pattern->id() == id) return pattern.get();
    }
    return nullptr;
}

// Lists every pattern by id.
std::vector<const JaliPattern*> allJaliPatterns()
{
    PatternRegistry& r = patternRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const JaliPattern*> out;
    for (const auto& pattern : r.patterns) out.push_back(pattern.get());
    std::sort(out.begin(), out.end(), [](const JaliPattern* a, const JaliPattern* b) { return a->id() < b->id(); });
    return out;
}

// Checks that a jali names a pattern that exists.
Status checkJaliPattern(const JaliFill& jali)
{
    if (jali.pattern == kJaliImagePattern || findJaliPattern(jali.pattern)) return {};
    std::string known = std::string(kJaliImagePattern);
    for (const JaliPattern* pattern : allJaliPatterns()) known += ", " + std::string(pattern->id());
    Status status;
    status.code = ErrorCode::NotFound;
    status.message = "There is no jali pattern \"" + jali.pattern + "\". The patterns are " + known + ".";
    return status;
}

}
