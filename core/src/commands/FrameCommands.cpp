#include "plynth/core/commands/FrameCommands.h"

#include "plynth/core/FacadeTrim.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

unsigned frameChanges()
{
    return Change::Outdoor | Change::Walls;
}

}

AddFrameCommand::AddFrameCommand(FacadeFrame frame) : frame_(std::move(frame))
{
    frame_.id.clear();
}

const Id& AddFrameCommand::newFrameId() const
{
    return frame_.id;
}

std::string AddFrameCommand::name() const
{
    return "Add frame";
}

// Checks the frame and adds it at the end of the plan's list, with the same id on redo.
Status AddFrameCommand::apply(Project& project)
{
    if (Status s = checkFrame(project.plan, frame_); !s.ok()) return s;
    FacadeFrame frame = frame_;
    if (frame.id.empty()) frame.id = newId(project.plan, kFrameIdPrefix);
    frame_.id = frame.id;
    project.plan.frames.push_back(std::move(frame));
    return {};
}

// Removes the frame that apply added.
void AddFrameCommand::undo(Project& project)
{
    std::erase_if(project.plan.frames, [&](const FacadeFrame& f) { return f.id == frame_.id; });
}

unsigned AddFrameCommand::changes() const
{
    return frameChanges();
}

SetFrameCommand::SetFrameCommand(Id frameId, FacadeFrame values, int mergeKey)
    : frameId_(std::move(frameId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = frameId_;
}

std::string SetFrameCommand::name() const
{
    return "Change frame";
}

// Checks the new values and puts them on the frame, keeping its id.
Status SetFrameCommand::apply(Project& project)
{
    FacadeFrame* found = findFrame(project.plan, frameId_);
    if (!found) return fail(ErrorCode::NotFound, "There is no frame " + frameId_ + ".");
    if (Status s = checkFrame(project.plan, values_); !s.ok()) return s;
    previous_ = *found;
    *found = values_;
    return {};
}

// Puts the frame back as it was.
void SetFrameCommand::undo(Project& project)
{
    if (FacadeFrame* found = findFrame(project.plan, frameId_)) *found = previous_;
}

unsigned SetFrameCommand::changes() const
{
    return frameChanges();
}

// Takes over a later change of the same frame in the same drag.
bool SetFrameCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetFrameCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->frameId_ != frameId_) return false;
    values_ = other->values_;
    return true;
}

RemoveFrameCommand::RemoveFrameCommand(Id frameId) : frameId_(std::move(frameId)) {}

std::string RemoveFrameCommand::name() const
{
    return "Remove frame";
}

// Removes the frame, remembering its place in the list.
Status RemoveFrameCommand::apply(Project& project)
{
    FacadeFrame* found = findFrame(project.plan, frameId_);
    if (!found) return fail(ErrorCode::NotFound, "There is no frame " + frameId_ + ".");
    index_ = static_cast<std::size_t>(found - project.plan.frames.data());
    removed_ = *found;
    project.plan.frames.erase(project.plan.frames.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the frame back at its old place.
void RemoveFrameCommand::undo(Project& project)
{
    const std::size_t at = std::min(index_, project.plan.frames.size());
    project.plan.frames.insert(project.plan.frames.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveFrameCommand::changes() const
{
    return frameChanges();
}

}
