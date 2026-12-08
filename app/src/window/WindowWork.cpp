#include "window/WindowWork.h"

#include "window/RunningWork.h"

#include <QCoreApplication>
#include <QPointer>

namespace plynth::app {

// Gives the one list of the app, making it the first time.
RunningWork* windowWork()
{
    static QPointer<RunningWork> work;
    if (!work)
        work = new RunningWork(QCoreApplication::instance());
    return work;
}

}
