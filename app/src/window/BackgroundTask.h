#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariant>

#include <functional>
#include <stop_token>
#include <thread>

namespace plynth::app {

class RunningWork;

// Runs one function on a worker thread with progress and cancel, and gives the result back on the window's thread.
// It is on the window's RunningWork list while it runs. The function must never touch the document; the window
// changes the document in its finished slot.
class BackgroundTask : public QObject {
    Q_OBJECT
public:
    // The work: it gets a stop token to check and a progress call (message, percent from 0 to 100 or -1), and returns
    // its result. Called on the worker thread.
    using Work = std::function<QVariant(std::stop_token, const std::function<void(const QString&, int)>& progress)>;

    BackgroundTask(RunningWork* runningWork, QString name, QObject* parent = nullptr);
    ~BackgroundTask() override;

    // Starts the work. False when this task already runs.
    bool start(Work work);
    // Asks the work to stop; finished still comes, with cancelled true.
    void cancel();
    bool running() const { return running_; }

signals:
    void progress(const QString& message, int percent);
    // The running work was asked to stop. finished follows once it has.
    void cancelAsked();
    // The work ended. result is what it returned, empty when it threw; cancelled is true when it was asked to stop.
    void finished(const QVariant& result, bool cancelled);

private:
    QPointer<RunningWork> runningWork_;
    QString name_;
    std::jthread worker_;
    std::stop_source stop_;
    bool running_ = false;
    int ticket_ = 0;
};

}
