#include "plynth/core/commands/InteriorStyleCommands.h"

#include <utility>

namespace plynth {

// Looks the style up among the samples now, so applying and undoing never read a file.
ApplyInteriorStyleCommand::ApplyInteriorStyleCommand(std::optional<Id> room, std::string styleId)
    : room_(std::move(room)), styleId_(std::move(styleId))
{
    const InteriorStyleList samples = sampleInteriorStyles();
    if (const InteriorStyle* found = findInteriorStyle(samples, styleId_)) style_ = *found;
}

ApplyInteriorStyleCommand::ApplyInteriorStyleCommand(std::optional<Id> room, InteriorStyle style)
    : room_(std::move(room)), styleId_(style.id), style_(std::move(style))
{
}

std::string ApplyInteriorStyleCommand::name() const
{
    const std::string shown = style_ ? style_->name : styleId_;
    return room_ ? "Apply interior style " + shown + " to a room" : "Apply interior style " + shown;
}

// Puts the style on a copy of the project and keeps the copy. A redo on the same project gives the same result,
// fixture set ids included.
Status ApplyInteriorStyleCommand::apply(Project& project)
{
    if (done_ && project == before_) {
        project = after_;
        return {};
    }
    if (!style_) {
        return fail(ErrorCode::NotFound, "There is no interior style " + styleId_ + ". Run 'plynth interior styles' to list them.");
    }
    Project next = project;
    if (const Status s = applyInteriorStyle(next, *style_, room_); !s.ok()) return s;
    before_ = project;
    after_ = next;
    done_ = true;
    project = std::move(next);
    return {};
}

// Puts the project back as it was before the style.
void ApplyInteriorStyleCommand::undo(Project& project)
{
    project = before_;
}

unsigned ApplyInteriorStyleCommand::changes() const
{
    if (room_) return Change::Rooms | Change::Lights | Change::Settings;
    return Change::Content;
}

}
