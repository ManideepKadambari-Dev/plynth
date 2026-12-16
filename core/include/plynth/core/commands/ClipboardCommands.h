#pragma once

#include "../Command.h"
#include "../Geometry.h"
#include "../PlanClip.h"
#include "../PlanObjects.h"

#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

// Pastes a clip onto a floor, every object moved by offset metres, as one undo step (issue 306). Each pasted object
// gets a new id, drawn on the first apply and kept for redo; references between pasted objects follow the new ids.
// Objects that need an anchor go on the target floor's object with the anchor's id, or are left out and listed in
// skipped. Site objects are pasted only when floor is the ground level floor. Pasted items and lights get the room
// they stand in. checkPlan passes afterwards. NotFound for an unknown floor, InvalidValue when nothing can be pasted.
class PasteObjectsCommand : public Command {
public:
    PasteObjectsCommand(PlanClip clip, Id floor, Vec2 offset, std::string name = "Paste");

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

    // After apply: the new objects in clip order, and one plain sentence for each object left out.
    const std::vector<ObjectRef>& pasted() const { return pasted_; }
    const std::vector<std::string>& skipped() const { return skipped_; }

private:
    PlanClip clip_;
    Id floor_;
    Vec2 offset_;
    std::string name_;
    std::vector<std::pair<Id, Id>> newIds_; // clip id to new id
    std::vector<ObjectRef> pasted_;
    std::vector<std::string> skipped_;
    Floor floorBefore_;
    Site siteBefore_;
    unsigned changes_ = 0;
};

struct DuplicateBuild {
    Status status;                                // as copyObjects
    std::unique_ptr<PasteObjectsCommand> command; // named "Duplicate", null on error
};

// Copies the named objects and builds their paste on their own floor, moved by offset. Build it on the plan it runs on.
DuplicateBuild makeDuplicateCommand(const Plan& plan, std::span<const Id> ids, Vec2 offset = {kPasteOffset, kPasteOffset});

}
