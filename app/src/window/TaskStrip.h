#pragma once

#include <QHash>
#include <QWidget>

class QVBoxLayout;

namespace plynth::app {

class BackgroundTask;

// A thin strip above the status bar with one row for each long task the window runs in the background: its name,
// what it does now, how far it has come and a Cancel button. It hides itself when no task runs. View only: the
// window starts the tasks and takes their results.
class TaskStrip : public QWidget {
    Q_OBJECT
public:
    explicit TaskStrip(QWidget* parent = nullptr);

    // Shows a row for the task until it finishes. canCancel shows the Cancel button.
    void add(BackgroundTask* task, const QString& name, bool canCancel);
    // Takes the row of a task away before it finishes, for one whose result is no longer wanted.
    void remove(BackgroundTask* task);
    // True while a row is shown.
    bool busy() const { return !rows_.isEmpty(); }
    // True while a task with this name has a row.
    bool runs(const QString& name) const;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVBoxLayout* column_ = nullptr;
    QHash<BackgroundTask*, QWidget*> rows_;
    QHash<BackgroundTask*, QString> names_;
};

}
