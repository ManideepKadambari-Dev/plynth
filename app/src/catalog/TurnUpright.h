#pragma once

#include <plynth/core/Command.h>
#include <plynth/core/Project.h>

#include <QObject>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>

class QWidget;

namespace plynth::app {

class ImportQueue;
class LibraryHost;

// Runs "Front and top" for an asset and, when the job is done, asks whether to give the placed items of that
// asset the new size. The question and the size update are the only places a turn touches the project, and the
// update is one command, so it is one undo step.
class TurnUpright : public QObject {
    Q_OBJECT
public:
    // project returns the open project. run applies a command to it and returns the result. dialogParent is the
    // window the question opens over.
    TurnUpright(LibraryHost& host, ImportQueue& queue, std::function<const plynth::Project*()> project,
                std::function<plynth::Status(std::unique_ptr<plynth::Command>)> run, QWidget* dialogParent);

    // Queues the turn. The quarter turns are in degrees: 0, 90, 180 or 270.
    void turn(const QString& assetId, int turnX, int turnY, int turnZ);

signals:
    // One plain sentence for the status bar.
    void message(const QString& text);

private:
    void onFinished(int kind, bool ok, const QString& assetId, const QString& text);

    LibraryHost& host_;
    ImportQueue& queue_;
    std::function<const plynth::Project*()> project_;
    std::function<plynth::Status(std::unique_ptr<plynth::Command>)> run_;
    QWidget* dialogParent_ = nullptr;
    QSet<QString> pending_;
};

}
