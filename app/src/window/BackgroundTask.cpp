#include "window/BackgroundTask.h"

#include "window/RunningWork.h"

#include <QMetaObject>

#include <exception>

namespace plynth::app {

BackgroundTask::BackgroundTask(RunningWork* runningWork, QString name, QObject* parent)
    : QObject(parent), runningWork_(runningWork), name_(std::move(name))
{
}

// Asks the work to stop, waits for the thread and takes the task off the running list.
BackgroundTask::~BackgroundTask()
{
    stop_.request_stop();
    worker_ = std::jthread();
    if (ticket_ != 0 && runningWork_)
        runningWork_->remove(ticket_);
}

// Starts the worker thread. Progress and the result come back as queued calls on this object.
bool BackgroundTask::start(Work work)
{
    if (running_ || !work)
        return false;
    worker_ = std::jthread();
    stop_ = std::stop_source();
    running_ = true;
    if (runningWork_)
        ticket_ = runningWork_->add(name_, [this]() { cancel(); });
    const std::stop_token token = stop_.get_token();
    worker_ = std::jthread([this, work = std::move(work), token]() {
        const std::function<void(const QString&, int)> report = [this](const QString& message, int percent) {
            QMetaObject::invokeMethod(this, [this, message, percent]() { emit progress(message, percent); },
                                      Qt::QueuedConnection);
        };
        QVariant result;
        try {
            result = work(token, report);
        } catch (const std::exception&) {
            result = QVariant();
        } catch (...) {
            // Anything else thrown on this thread would end the program, so it ends the task with no result.
            result = QVariant();
        }
        const bool cancelled = token.stop_requested();
        QMetaObject::invokeMethod(
            this,
            [this, result, cancelled]() {
                running_ = false;
                if (ticket_ != 0 && runningWork_)
                    runningWork_->remove(ticket_);
                ticket_ = 0;
                emit finished(result, cancelled);
            },
            Qt::QueuedConnection);
    });
    return true;
}

// Asks the running work to stop.
void BackgroundTask::cancel()
{
    const bool first = running_ && !stop_.stop_requested();
    stop_.request_stop();
    if (first)
        emit cancelAsked();
}

}
