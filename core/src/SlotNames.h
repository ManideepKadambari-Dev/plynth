#pragma once

#include <map>
#include <string>

// The names material slots got in a plan of the whole building. A slot gets its material's name as an ending only when
// it shows two or more materials in the building, so a plan of a few floors alone would name slots otherwise.
namespace plynth {

// The final names by base name and then by material.
using SlotNames = std::map<std::string, std::map<std::string, std::string>>;

// While one is alive, the plans made on this thread either note their slot names or take the ones noted before. A
// material a slot did not show before gets its name as an ending, and a slot that was not there keeps its plain name.
class SlotNameScope {
public:
    explicit SlotNameScope(const SlotNames& known) : known_(&known), previous_(open()) { open() = this; }
    explicit SlotNameScope(SlotNames* note) : note_(note), previous_(open()) { open() = this; }
    ~SlotNameScope() { open() = previous_; }
    SlotNameScope(const SlotNameScope&) = delete;
    SlotNameScope& operator=(const SlotNameScope&) = delete;

    // The names to take on this thread, or null.
    static const SlotNames* known() { return open() ? open()->known_ : nullptr; }

    // Where to note the names made on this thread, or null.
    static SlotNames* note() { return open() ? open()->note_ : nullptr; }

private:
    // The innermost scope of this thread.
    static SlotNameScope*& open();

    const SlotNames* known_ = nullptr;
    SlotNames* note_ = nullptr;
    SlotNameScope* previous_ = nullptr;
};

}
