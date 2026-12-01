#pragma once

#include "../Command.h"
#include "../Styles.h"

#include <string>

namespace plynth {

// Puts a style (Styles.h) on the whole project as one undo step: the project's default materials, trim, roof type
// and shape, railing style and window frames, and with options.clearOverrides the materials set on single objects
// for the surfaces the style sets. InvalidValue or NotFound from checkStyle, checkStyleReferences and the checks
// of the result; the project is then unchanged. Changes Settings, Walls, Rooms, Openings, Roofs, Stairs and Outdoor.
class ApplyStyleCommand : public Command {
public:
    explicit ApplyStyleCommand(Style style, StyleApplyOptions options = {});

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    Style style_;
    StyleApplyOptions options_;
    Project previous_;
};

}
