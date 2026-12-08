#include "TaskStrip.h"

#include "window/BackgroundTask.h"
#include "theme/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace plynth::app {

// Makes the empty strip, hidden until a task starts.
TaskStrip::TaskStrip(QWidget* parent) : QWidget(parent)
{
    column_ = new QVBoxLayout(this);
    const int unit = Theme::instance().unit();
    column_->setContentsMargins(unit * 2, unit, unit * 2, unit);
    column_->setSpacing(unit);
    setToolTip(tr("Work that runs in the background. The window stays usable while it runs"));
    hide();
}

// Makes the row of a task and follows its progress until it finishes.
void TaskStrip::add(BackgroundTask* task, const QString& name, bool canCancel)
{
    const Theme& t = Theme::instance();
    auto* row = new QWidget(this);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.unit() * 2);

    auto* title = new QLabel(name, row);
    title->setTextFormat(Qt::PlainText);
    title->setFont(t.uiFont(t.sizeNormal(), QFont::DemiBold));
    title->setStyleSheet(QStringLiteral("color: %1;").arg(t.text().name()));
    title->setToolTip(tr("The work that runs"));
    line->addWidget(title);

    auto* message = new QLabel(row);
    message->setTextFormat(Qt::PlainText);
    message->setFont(t.uiFont(t.sizeNormal()));
    message->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    message->setToolTip(tr("What the work does now"));
    line->addWidget(message, 1);

    auto* bar = new QProgressBar(row);
    bar->setTextVisible(false);
    bar->setRange(0, 0);
    bar->setFixedWidth(t.unit() * 50);
    bar->setFixedHeight(t.unit() * 2);
    bar->setStyleSheet(QStringLiteral("QProgressBar { background: %1; border: none; border-radius: %3px; }"
                                      "QProgressBar::chunk { background: %2; border-radius: %3px; }")
                           .arg(t.line().name(), t.signalBlue().name())
                           .arg(t.unit() / 2));
    bar->setToolTip(tr("How far the work has come. A moving bar means the length is not known"));
    line->addWidget(bar);

    if (canCancel) {
        auto* cancel = new QPushButton(tr("Cancel"), row);
        cancel->setFocusPolicy(Qt::NoFocus);
        cancel->setToolTip(tr("Stop this work. What was there before stays as it was"));
        connect(cancel, &QPushButton::clicked, task, [task, cancel, message]() {
            cancel->setEnabled(false);
            message->setText(tr("Stopping"));
            task->cancel();
        });
        line->addWidget(cancel);
    }

    connect(task, &BackgroundTask::progress, message, [message, bar](const QString& text, int percent) {
        message->setText(text);
        bar->setRange(0, percent < 0 ? 0 : 100);
        bar->setValue(percent < 0 ? 0 : percent);
    });
    connect(task, &BackgroundTask::finished, this, [this, task]() { remove(task); });
    connect(task, &QObject::destroyed, this, [this, task]() { remove(task); });
    rows_.insert(task, row);
    names_.insert(task, name);
    column_->addWidget(row);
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
    p.fillRect(QRect(0, 0, width(), 1), t.line());
}

}
