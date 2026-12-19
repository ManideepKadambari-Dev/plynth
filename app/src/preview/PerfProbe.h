#pragma once

#include <QObject>

class QApplication;

namespace plynth::app {

// A speed check for the 3D view, on only when PLYNTH_PERF names a log file. It logs every pause of the window's
// thread over 50 ms, the frames drawn and the memory used each second, and can turn the camera for a while.
// PLYNTH_ORBIT is "start,seconds": the camera turns once around after that many seconds from the start.
void installPerfProbe(QObject* parent);

}
