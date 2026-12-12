#include "LinkRunner.h"

#include <plynth/core/Blender.h>
#include <plynth/core/JobProgress.h>

#include <QCoreApplication>
#include <QMetaObject>

#include "window/RunningWork.h"
#include "window/WindowWork.h"

#include <chrono>
#include <utility>

namespace plynth::app {

namespace {

// How long the window's search waits for editors to answer. Shorter than a send, as it runs every few seconds.
constexpr std::chrono::milliseconds kSearchWait{800};

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The sentence for one step of a link run.
QString progressText(const plynth::EngineLinkProgress& step)
{
    if (step.stage == plynth::EngineLinkStage::Preparing && !step.blender.message.empty())
        return fromCore(step.message) + QStringLiteral(" ") + fromCore(step.blender.message);
    return fromCore(step.message);
}

// The Blender step of a link run, 1 based, while the export with the link's profile runs; 0 otherwise.
int stepIndex(const plynth::EngineLinkProgress& step)
{
    return step.stage == plynth::EngineLinkStage::Preparing && step.blender.count > 0 ? step.blender.index : 0;
}

// The number of Blender steps while the export with the link's profile runs; 0 otherwise.
int stepCount(const plynth::EngineLinkProgress& step)
{
    return step.stage == plynth::EngineLinkStage::Preparing && step.blender.count > 0 ? step.blender.count : 0;
}

// The percent of a link run: the export's share as builds and exports count it, then the delivery near the end.
// Finding the editor and a delivery the editor reports no steps for are not known.
int stepPercent(const plynth::EngineLinkProgress& step)
{
    switch (step.stage) {
    case plynth::EngineLinkStage::Preparing:
        return step.blender.count > 0 ? plynth::jobPercent("blender", step.blender) : -1;
    case plynth::EngineLinkStage::Done:
        return 100;
    case plynth::EngineLinkStage::Finding:
    case plynth::EngineLinkStage::Delivering:
        break;
    }
    return -1;
}

}

// Makes a runner with nothing running.
LinkRunner::LinkRunner(QObject* parent) : QObject(parent) {}

// Stops a running send or sync and waits for both workers before the runner goes away.
LinkRunner::~LinkRunner()
{
    runStop_.request_stop();
    runWorker_ = std::jthread();
    searchWorker_ = std::jthread();
    leaveWorkList();
}

// Takes the send or sync off the window's list of running work.
void LinkRunner::leaveWorkList()
{
    if (workTicket_ != 0)
        windowWork()->remove(workTicket_);
    workTicket_ = 0;
}

// Starts a search on its own thread and hands the editors back when it ends.
bool LinkRunner::search(const std::string& linkId)
{
    const plynth::EngineLink* link = plynth::findEngineLink(linkId);
    if (searching_ || link == nullptr)
        return false;
    searchWorker_ = std::jthread();
    searching_ = true;
    searchWorker_ = std::jthread([this, link](std::stop_token stop) {
        const plynth::EngineEditorSearch found = link->findEditors(kSearchWait, stop);
        QMetaObject::invokeMethod(
            this,
            [this, found]() {
                searching_ = false;
                emit searched(found);
            },
            Qt::QueuedConnection);
    });
    return true;
}

// Starts a send on its own thread. Its steps and its report come back as queued calls.
bool LinkRunner::send(plynth::EngineLinkRequest request, plynth::MachineSettings settings)
{
    if (running_)
        return false;
    runWorker_ = std::jthread();
    runStop_ = std::stop_source();
    running_ = true;
    const plynth::EngineLink* link = plynth::findEngineLink(request.link);
    const QString linkName = link != nullptr ? fromCore(std::string(link->name())) : tr("the game engine");
    const bool removing = request.action == plynth::EngineAction::Remove;
    const bool cleaning = request.action == plynth::EngineAction::CleanShared;
    workTicket_ = windowWork()->add(cleaning   ? tr("Clean shared materials in %1").arg(linkName)
                                    : removing ? tr("Remove from %1").arg(linkName)
                                               : tr("Send to %1").arg(linkName),
                                    [this]() { cancel(); });
    const std::stop_token token = runStop_.get_token();
    runWorker_ = std::jthread([this, request = std::move(request), settings = std::move(settings), token]() mutable {
        const auto onStep = [this](const plynth::EngineLinkProgress& step) {
            const QString text = progressText(step);
            const int index = stepIndex(step);
            const int count = stepCount(step);
            const int percent = stepPercent(step);
            QMetaObject::invokeMethod(
                this, [this, text, index, count, percent]() { emit progress(text, index, count, percent); },
                Qt::QueuedConnection);
        };
        plynth::EngineLinkReport report;
        // A remove or a shared clean exports nothing, so it needs no Blender.
        const plynth::BlenderChoice choice = (request.action == plynth::EngineAction::Remove ||
                                              request.action == plynth::EngineAction::CleanShared)
                                                 ? plynth::BlenderChoice{}
                                                 : plynth::chooseBlender(std::nullopt, settings, token);
        if (!choice.status.ok()) {
            report.link = request.link;
            report.status = choice.status;
        } else {
            request.blender = choice.install;
            report = plynth::runEngineLink(request, onStep, token);
        }
        QMetaObject::invokeMethod(
            this,
            [this, report]() {
                running_ = false;
                leaveWorkList();
                emit sent(report);
            },
            Qt::QueuedConnection);
    });
    return true;
}

// Starts the sync after a build on its own thread. Without a usable Blender there is nothing to update, so it
// ends with no reports.
bool LinkRunner::sync(plynth::EngineLinkRequest base, plynth::MachineSettings settings)
{
    if (running_)
        return false;
    runWorker_ = std::jthread();
    runStop_ = std::stop_source();
    running_ = true;
    workTicket_ = windowWork()->add(tr("Update of the linked game engine editors"), [this]() { cancel(); });
    const std::stop_token token = runStop_.get_token();
    runWorker_ = std::jthread([this, base = std::move(base), settings = std::move(settings), token]() mutable {
        const auto onStep = [this](const plynth::EngineLinkProgress& step) {
            const QString text = progressText(step);
            const int index = stepIndex(step);
            const int count = stepCount(step);
            const int percent = stepPercent(step);
            QMetaObject::invokeMethod(
                this, [this, text, index, count, percent]() { emit progress(text, index, count, percent); },
                Qt::QueuedConnection);
        };
        std::vector<plynth::EngineLinkReport> reports;
        const plynth::BlenderChoice choice = plynth::chooseBlender(std::nullopt, settings, token);
        if (choice.status.ok()) {
            base.blender = choice.install;
            reports = plynth::syncEngineLinks(base, onStep, token);
        }
        QMetaObject::invokeMethod(
            this,
            [this, reports]() {
                running_ = false;
                leaveWorkList();
                emit synced(reports);
            },
            Qt::QueuedConnection);
    });
    return true;
}

// Asks the worker to stop. Core ends Blender or the editor command and reports Cancelled.
void LinkRunner::cancel()
{
    runStop_.request_stop();
}

}
