#pragma once

namespace plynth::app {

struct OverlayData;

// Cuts every opening out of the wall bands and outlines of an overlay, so the plan image shows through the gap. An
// overlay is cut once: a second call does nothing. It uses no widget, so a worker thread may call it.
void cutOpenings(OverlayData& overlay);

}
