#pragma once

#include <QObject>

class QApplication;

namespace plynth::app {

// A speed check for the 3D view, on only when PLYNTH_PERF names a log file. It logs every pause of the window's
// thread over 50 ms, the frames drawn and the memory used each second, and can turn the camera for a while.
// PLYNTH_ORBIT is "start,seconds": the camera turns once around after that many seconds from the start.
// PLYNTH_PERF_QUIT is the seconds after which the app closes, once no pause was seen for three seconds. The last line
// then gives the worst pause. PLYNTH_PERF_STACKS=0 leaves out what the thread was doing, which slows a long pause down.
void installPerfProbe(QObject* parent);

// Writes a line into the speed log and starts counting the worst pause anew, so each part of a run (the open, a page, an
// edit) shows its own. Does nothing without a log.
void markPerf(const QString& text);

// While on, the app does not close at PLYNTH_PERF_QUIT, because something that is measured still runs.
void setPerfBusy(bool on);

}
