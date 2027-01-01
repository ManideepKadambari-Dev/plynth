#include "TaskStrip.h"

#include "window/BackgroundTask.h"
#include "theme/Theme.h"

#include "widgets/ProgressLine.h"

#include <QPainter>
#include <QPointer>
#include <QVBoxLayout>

namespace plynth::app {

// Makes the empty strip, hidden until a task starts.
TaskStrip::TaskStrip(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    t.setText(this, TextRole::Small);
    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(t.gapTight(), t.unit(), t.gapTight(), t.unit());
    column_->setSpacing(t.unit());
    setToolTip(tr("Work that runs in the background. You can go on working, except while a project opens"));
    hide();
}

// Makes the progress line of a task and follows it until the task finishes.
void TaskStrip::add(BackgroundTask* task, const QString& name, bool canCancel)
{
    auto* line = new ProgressLine(this);
    line->start(name);
    if (canCancel)
        line->setCancel([guard = QPointer<BackgroundTask>(task)]() {
            if (guard)
                guard->cancel();
        });
    connect(task, &BackgroundTask::progress, line,
            [line](const QString& text, int percent) { line->setStep(text, 0, 0, percent); });
    connect(task, &BackgroundTask::finished, this, [this, task]() { remove(task); });
    connect(task, &QObject::destroyed, this, [this, task]() { remove(task); });
    rows_.insert(task, line);
    names_.insert(task, name);
    column_->addWidget(line);
    show();
}

// Takes the row of a task away and hides the strip when it was the last.
void TaskStrip::remove(BackgroundTask* task)
{
    QWidget* row = rows_.take(task);
    names_.remove(task);
    if (row != nullptr)
        row->deleteLater();
    if (rows_.isEmpty())
        hide();
}

// Says whether a task of this name has a row.
bool TaskStrip::runs(const QString& name) const
{
    for (auto it = names_.cbegin(); it != names_.cend(); ++it)
        if (it.value() == name)
            return true;
    return false;
}

// Fills the strip with the panel color and a line on top.
void TaskStrip::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.fillRect(rect(), t.panel());
    p.fillRect(QRect(0, 0, width(), 1), t.divider());
}

}
