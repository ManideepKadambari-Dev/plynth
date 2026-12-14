#include "plynth/core/commands/InteriorStyleCommands.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// Adds the sample styles to the earlier styles of the options that are not there yet.
void addSamples(InteriorApplyOptions& options, const InteriorStyleList& samples)
{
    for (const InteriorStyleEntry& entry : samples.styles) {
        const bool known = std::any_of(options.earlier.begin(), options.earlier.end(),
                                       [&](const InteriorStyle& s) { return s.id == entry.style.id; });
        if (!known) options.earlier.push_back(entry.style);
    }
}

}

// Looks the style up among the samples now, so applying and undoing never read a file.
ApplyInteriorStyleCommand::ApplyInteriorStyleCommand(std::optional<Id> room, std::string styleId)
    : styleId_(std::move(styleId))
{
    options_.room = std::move(room);
    const InteriorStyleList samples = sampleInteriorStyles();
    if (const InteriorStyle* found = findInteriorStyle(samples, styleId_)) style_ = *found;
    addSamples(options_, samples);
}

ApplyInteriorStyleCommand::ApplyInteriorStyleCommand(std::optional<Id> room, InteriorStyle style)
    : styleId_(style.id), style_(std::move(style))
{
    options_.room = std::move(room);
    addSamples(options_, sampleInteriorStyles());
}

ApplyInteriorStyleCommand::ApplyInteriorStyleCommand(InteriorStyle style, InteriorApplyOptions options)
    : styleId_(style.id), options_(std::move(options)), style_(std::move(style))
{
    addSamples(options_, sampleInteriorStyles());
}

std::string ApplyInteriorStyleCommand::name() const
{
    const std::string shown = style_ ? style_->name : styleId_;
    if (options_.room) return "Apply interior style " + shown + " to a room";
    if (options_.floor) return "Apply interior style " + shown + " to a floor";
    return "Apply interior style " + shown;
}

// Puts the style on a copy of the project and keeps the copy. A redo on the same project gives the same result,
// fixture set and item ids included.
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
    InteriorApplyReport report;
    if (const Status s = applyInteriorStyle(next, *style_, options_, &report); !s.ok()) return s;
    before_ = project;
    after_ = next;
    report_ = std::move(report);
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
    if (!options_.room && !options_.floor) return Change::Content;
    unsigned changed = Change::Rooms | Change::Lights | Change::Settings;
    if (options_.furnish) changed |= Change::Items;
    return changed;
}

}
