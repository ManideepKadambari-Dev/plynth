#pragma once

namespace plynth::app {

class RunningWork;

// The list of long jobs of the app window (builds, exports, engine sends and syncs, background tasks), made on first
// use and owned by the application, so a panel in a separate tool window finds the same list. Window thread only.
RunningWork* windowWork();

}
