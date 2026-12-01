#pragma once

#include "plynth/core/BuildParts.h"
#include "plynth/core/Railings.h"

#include <string>
#include <vector>

namespace plynth::railing {

// Places the pieces of a railing style along a line of runs, for drawn railings and the fences and walls of the
// site (Railings.h, Site.h).

// Pieces of a style that something else stands in for: posts, and infill with glass.
struct LeaveOut {
    bool posts = false;
    bool infill = false;
};

// Says whether a line of runs closes on itself: three runs or more, the last ending where the first starts.
bool lineIsClosed(const std::vector<RailingRun>& runs);

// The input of run i of a line: its length, the railing's height, a post at its start, and at its end only on
// the last run of an open line.
RailingRunInput runInputOf(const std::vector<RailingRun>& runs, std::size_t i, double height);

// Adds a style's pieces along every run to a part, mitred where runs meet, glass in glassSlot and the rest in
// railSlot, and one collision box per run, height tall and as wide as the widest piece (also counting the pieces
// left out). A line whose last run ends where its first starts (three runs or more) counts as closed.
void addRuns(BuildPart& part, const std::vector<RailingRun>& runs, const RailingStyle& style, double height,
             const std::string& railSlot, const std::string& glassSlot, LeaveOut leaveOut = {});

// Adds pieces made in the frame of one straight run, with square ends, to a part. No collision.
void addPieces(BuildPart& part, const RailingRun& run, const std::vector<RailingPiece>& pieces,
               const std::string& railSlot, const std::string& glassSlot);

}
