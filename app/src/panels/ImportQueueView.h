#pragma once

#include <QHash>
#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

class QFrame;
class QVBoxLayout;

namespace plynth::app {

class ImportQueue;
class MaterialImportQueue;
class ProgressLine;

// The progress list under the asset grid: one card per queued import with its name and one progress line (the
// step in words, step N of M, a bar with the percentage, the time it has run and Cancel), and failed ones with
// the reason, Show log and Dismiss. Hidden while the queue is empty. Each view lists only the items of one
// origin: a source card in the Sources window, or the other windows when the origin is empty.
class ImportQueueView : public QWidget {
    Q_OBJECT
public:
    // One row as the view draws it, whichever queue it came from.
    struct Row {
        int id = 0;
        QString title;
        QString stage;
        int percent = 0;
        int stepIndex = 0; // the step that runs now, 1 based; 0 when the job has no numbered steps now
        int stepCount = 0;
        bool waiting = false; // queued behind another import, not started yet
        bool failed = false;
        bool plainTitle = false; // a render, shown in the normal font instead of mono
        QString message;
        QString workFolder;
        bool canPick = false; // a Fab zip with several models failed: offer Pick the model
        bool canImportAnyway = false; // the import stopped for missing images: offer Import anyway
    };

    explicit ImportQueueView(ImportQueue& queue, QWidget* parent = nullptr, const QString& origin = QString());
    explicit ImportQueueView(MaterialImportQueue& queue, QWidget* parent = nullptr, const QString& origin = QString());

signals:
    // The user pressed Pick the model on a failed row of the asset queue.
    void pickModelRequested(int id);

private:
    // A row on screen. It is kept while its item only moves on, so its clock keeps running and nothing jumps.
    struct Shown {
        QFrame* frame = nullptr;
        ProgressLine* line = nullptr; // null on a failed row
        QString shape;                // what the row was built from, apart from its progress
        bool clockRuns = false;
    };

    void start();
    void rebuild();
    QFrame* buildRow(const Row& item, Shown& shown);

    std::function<std::vector<Row>()> rows_fn_;
    std::function<void(int)> cancel_;
    std::function<void(int)> importAnyway_;
    QVBoxLayout* rows_ = nullptr;
    QHash<int, Shown> shown_;
};

}
