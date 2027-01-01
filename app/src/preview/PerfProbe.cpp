#include "PerfProbe.h"

#include "GraphicsProbe.h"
#include "ModelView.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QPointer>
#include <QQuickWindow>
#include <QSet>
#include <QTextStream>
#include <QTimer>
#include <QWidget>
#include <QPixmap>
#include <QVector3D>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#endif

#include <algorithm>
#include <atomic>
#include <thread>

namespace plynth::app {

namespace {

// A pause of the window's thread longer than this is a stall.
constexpr qint64 kStallMs = 50;
// How long the window's thread must be free of stalls before the probe may quit.
constexpr qint64 kCalmMs = 3000;

class PerfProbe : public QObject {
public:
    PerfProbe(const QString& logFile, QObject* parent) : QObject(parent), log_(logFile)
    {
        log_.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text);
        clock_.start();
        write(QStringLiteral("graphics card: %1").arg(QString::fromStdString(chosenAdapterName())));
        last_ = 0;
        const QStringList orbit = qEnvironmentVariable("PLYNTH_ORBIT").split(QLatin1Char(','));
        if (orbit.size() == 2) {
            orbitStart_ = orbit[0].toDouble();
            orbitSeconds_ = orbit[1].toDouble();
        }
        quitAfterMs_ = static_cast<qint64>(qEnvironmentVariable("PLYNTH_PERF_QUIT").toDouble() * 1000.0);
#ifdef Q_OS_WIN
        mainThread_ = OpenThread(THREAD_ALL_ACCESS, FALSE, GetCurrentThreadId());
        watchdog_ = std::thread([this]() { watch(); });
#endif
        const QStringList shot = qEnvironmentVariable("PLYNTH_SHOT").split(QLatin1Char('@'));
        if (shot.size() == 2)
            QTimer::singleShot(static_cast<int>(shot[1].toDouble() * 1000.0), qApp, [file = shot[0]]() {
                for (QWidget* window : QApplication::topLevelWidgets())
                    if (window->isVisible() && window->findChild<ModelView*>() != nullptr)
                        window->grab().save(file);
            });
        const QStringList camera = qEnvironmentVariable("PLYNTH_CAMERA").split(QLatin1Char(','));
        if (camera.size() == 6)
            for (const QString& value : camera)
                camera_.append(value.toDouble());
        tick_ = new QTimer(this);
        tick_->setInterval(8);
        tick_->setTimerType(Qt::PreciseTimer);
        connect(tick_, &QTimer::timeout, this, &PerfProbe::onTick);
        tick_->start();
    }

    // Writes a named line with the worst pause since the last one and starts counting anew.
    void mark(const QString& text)
    {
        const qint64 now = clock_.elapsed();
        noteStall(now);
        write(QStringLiteral("%1 (worst stall before this: %2 ms)").arg(text).arg(worstStall_));
        worstStall_ = 0;
    }

    // Counts what is still being measured.
    void setBusy(bool on) { busy_ = std::max(0, busy_ + (on ? 1 : -1)); }

    ~PerfProbe() override
    {
        done_ = true;
        if (watchdog_.joinable())
            watchdog_.join();
    }

private:
#ifdef Q_OS_WIN
    // Samples the window thread's stack while it is stuck, so the log says what it is doing.
    static QString frameName(HANDLE process, DWORD64 address)
    {
        alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 512 * sizeof(wchar_t)];
        auto* symbol = reinterpret_cast<SYMBOL_INFOW*>(buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
        symbol->MaxNameLen = 511;
        DWORD64 displacement = 0;
        if (SymFromAddrW(process, address, &displacement, symbol))
            return QString::fromWCharArray(symbol->Name).left(80);
        IMAGEHLP_MODULEW64 module{};
        module.SizeOfStruct = sizeof(module);
        if (SymGetModuleInfoW64(process, address, &module))
            return QString::fromWCharArray(module.ModuleName);
        return QStringLiteral("?");
    }

    void watch()
    {
        HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
        SymInitialize(process, nullptr, TRUE);
        qint64 lastSample = 0;
        while (!done_) {
            Sleep(15);
            const qint64 now = clock_.elapsed();
            const qint64 since = now - tickAt_.load();
            if (since < sampleAfterMs_ || now - lastSample < sampleAfterMs_ || !sampleStacks_)
                continue;
            lastSample = now;
            DWORD64 addresses[28] = {};
            int found = 0;
            SuspendThread(mainThread_);
            CONTEXT context{};
            context.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(mainThread_, &context)) {
                STACKFRAME64 frame{};
                frame.AddrPC.Offset = context.Rip;
                frame.AddrFrame.Offset = context.Rbp;
                frame.AddrStack.Offset = context.Rsp;
                frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
                for (int depth = 0; depth < 28; ++depth) {
                    if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, mainThread_, &frame, &context, nullptr,
                                     SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || frame.AddrPC.Offset == 0)
                        break;
                    addresses[found++] = frame.AddrPC.Offset;
                }
            }
            ResumeThread(mainThread_);
            QString text;
            for (int i = 0; i < found; ++i)
                text += frameName(process, addresses[i]) + QStringLiteral(" < ");
            write(QStringLiteral("  stuck in ") + text);
        }
    }
#endif

    void write(const QString& text)
    {
        QMutexLocker lock(&mutex_);
        QTextStream out(&log_);
        out << QString::number(clock_.elapsed() / 1000.0, 'f', 3) << "s " << text << "\n";
        out.flush();
    }

    // Logs the pause since the last look when it was a stall.
    void noteStall(qint64 now)
    {
        const qint64 gap = now - last_;
        last_ = now;
        if (gap <= kStallMs)
            return;
        write(QStringLiteral("stall %1 ms").arg(gap));
        lastStall_ = now;
        worstStall_ = std::max(worstStall_, gap);
    }

    ModelView* nativeView()
    {
        // Every open window counts, since a check is often started without coming to the front.
        for (QWidget* window : QApplication::topLevelWidgets())
            for (ModelView* view : window->findChildren<ModelView*>())
                if (view->nativeActive() && view->isVisible())
                    return view;
        return nullptr;
    }

    void onTick()
    {
        const qint64 now = clock_.elapsed();
        tickAt_ = now;
        noteStall(now);
        // The time to quit can pass inside one long stall. The window thread has to be calm for a while first, so the
        // stall and what follows it are always in the log.
        if (quitAfterMs_ > 0 && busy_ == 0 && now >= quitAfterMs_ && now - lastStall_ >= kCalmMs) {
            quitAfterMs_ = 0;
            write(QStringLiteral("done, worst stall since the last mark %1 ms").arg(worstStall_));
            QApplication::exit(0);
            return;
        }
        if (now - lastSecond_ >= 1000) {
            lastSecond_ = now;
            ModelView* view = nativeView();
            if (view != nullptr && !hooked_.contains(view)) {
                hooked_.insert(view);
                write(QStringLiteral("native view is up"));
                connect(view->quickWindow(), &QQuickWindow::afterRendering, this, [this]() {
                    if (!firstFrame_) {
                        firstFrame_ = true;
                        write(QStringLiteral("first frame after the view is up"));
                    }
                    ++frames_;
                });
            }
            qint64 working = 0;
            qint64 peak = 0;
#ifdef Q_OS_WIN
            PROCESS_MEMORY_COUNTERS_EX counters{};
            counters.cb = sizeof(counters);
            if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) {
                working = static_cast<qint64>(counters.WorkingSetSize) / (1024 * 1024);
                peak = static_cast<qint64>(counters.PeakWorkingSetSize) / (1024 * 1024);
            }
#endif
            write(QStringLiteral("frames %1, memory %2 MB, peak %3 MB%4").arg(frames_).arg(working).arg(peak).arg(
                orbiting_ ? QStringLiteral(", orbiting") : QString()));
            frames_ = 0;
        }
        if (camera_.size() == 6 && now > 4000 && now - lastCamera_ > 500) {
            lastCamera_ = now;
            if (ModelView* view = nativeView())
                view->setCamera(QVector3D(camera_[0], camera_[1], camera_[2]), QVector3D(camera_[3], camera_[4], camera_[5]), 70.0);
        }
        if (orbitSeconds_ > 0.0) {
            const double t = now / 1000.0 - orbitStart_;
            ModelView* view = t >= 0.0 && t < orbitSeconds_ ? nativeView() : nullptr;
            orbiting_ = view != nullptr;
            if (view != nullptr)
                view->setAngle(30.0 + 360.0 * t / orbitSeconds_, 20.0);
        }
    }

    QFile log_;
    QElapsedTimer clock_;
    QTimer* tick_ = nullptr;
    qint64 last_ = 0;
    qint64 lastStall_ = 0;
    qint64 worstStall_ = 0;
    qint64 quitAfterMs_ = 0;
    int busy_ = 0;
    qint64 lastSecond_ = 0;
    int frames_ = 0;
    bool firstFrame_ = false;
    bool orbiting_ = false;
    double orbitStart_ = 0.0;
    double orbitSeconds_ = 0.0;
    QSet<ModelView*> hooked_;
    QList<double> camera_;
    qint64 lastCamera_ = 0;
    QMutex mutex_;
    bool sampleStacks_ = qEnvironmentVariable("PLYNTH_PERF_STACKS") != QLatin1String("0");
    // PLYNTH_PERF_STACKS above 1 is the pause in milliseconds after which the thread is sampled.
    qint64 sampleAfterMs_ = qEnvironmentVariableIntValue("PLYNTH_PERF_STACKS") > 1 ? qEnvironmentVariableIntValue("PLYNTH_PERF_STACKS") : 200;
    std::atomic<qint64> tickAt_{0};
    std::atomic<bool> done_{false};
    std::thread watchdog_;
#ifdef Q_OS_WIN
    HANDLE mainThread_ = nullptr;
#endif
};

QPointer<PerfProbe> currentProbe;

}

void installPerfProbe(QObject* parent)
{
    const QString file = qEnvironmentVariable("PLYNTH_PERF");
    if (!file.isEmpty())
        currentProbe = new PerfProbe(file, parent);
}

// Passes the line to the probe that runs, if one does.
void markPerf(const QString& text)
{
    if (currentProbe)
        currentProbe->mark(text);
}

// Passes it to the probe that runs, if one does.
void setPerfBusy(bool on)
{
    if (currentProbe)
        currentProbe->setBusy(on);
}

}
