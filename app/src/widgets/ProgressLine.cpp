#include "ProgressLine.h"

#include "theme/ElideLabel.h"
#include "theme/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>

#include <algorithm>

namespace plynth::app {

namespace {

// A plain text label in a text role.
QLabel* textLabel(QWidget* parent, TextRole role)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    Theme::instance().setText(label, role);
    return label;
}

}

// Builds the row: name, step, count, bar, percent, clock and Cancel.
ProgressLine::ProgressLine(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.gapTight());

    title_ = textLabel(this, TextRole::Label);
    title_->hide();
    row->addWidget(title_);

    auto* step = new ElideLabel(this);
    step->setElideMode(Qt::ElideRight);
    step_ = step;
    t.setText(step_, TextRole::Body);
    Theme::setRole(step_, Role::Hint);
    step_->setToolTip(tr("What the work does now"));
    row->addWidget(step_, 1);

    count_ = textLabel(this, TextRole::Small);
    Theme::setRole(count_, Role::Hint);
    count_->hide();
    row->addWidget(count_);

    bar_ = new QProgressBar(this);
    bar_->setTextVisible(false);
    bar_->setFixedWidth(t.labelColumn());
    bar_->setFixedHeight(t.unit());
    bar_->setToolTip(tr("How far the work has come"));
    row->addWidget(bar_, 0, Qt::AlignVCenter);

    percent_ = textLabel(this, TextRole::Mono);
    row->addWidget(percent_);

    clock_ = textLabel(this, TextRole::Mono);
    Theme::setRole(clock_, Role::Hint);
    clock_->setToolTip(tr("Time since the work started"));
    row->addWidget(clock_);

    cancel_ = new QPushButton(tr("Cancel"), this);
    Theme::setRole(cancel_, Role::Ghost);
    cancel_->setToolTip(tr("Stop this work. What was there before stays as it was"));
    cancel_->hide();
    connect(cancel_, &QPushButton::clicked, this, [this]() {
        cancel_->setEnabled(false);
        step_->setText(tr("Stopping"));
        if (onCancel_) {
            auto call = std::move(onCancel_);
            onCancel_ = {};
            call();
        }
    });
    row->addWidget(cancel_);

    tick_ = new QTimer(this);
    tick_->setInterval(1000);
    connect(tick_, &QTimer::timeout, this, &ProgressLine::updateClock);
    setStep(QString());
}

// Starts the clock from zero.
void ProgressLine::start(const QString& title)
{
    title_->setText(title);
    title_->setVisible(!title.isEmpty());
    elapsed_.start();
    updateClock();
    if (!Theme::instance().screenshotMode())
        tick_->start();
}

// Shows a step with its count and percentage.
void ProgressLine::setStep(const QString& step, int index, int count, int percent)
{
    step_->setText(step);
    step_->setToolTip(summary(step, index, count, percent));
    const bool counted = count > 0 && index > 0;
    count_->setText(counted ? tr("step %1 of %2").arg(index).arg(count) : QString());
    count_->setVisible(counted);
    if (percent >= 0) {
        bar_->setRange(0, 100);
        bar_->setValue(std::clamp(percent, 0, 100));
        percent_->setText(tr("%1%").arg(std::clamp(percent, 0, 100), 3));
    } else {
        // A moving bar, unless a screenshot is taken, where it holds still.
        bar_->setRange(0, Theme::instance().screenshotMode() ? 100 : 0);
        bar_->setValue(0);
        percent_->setText(QString());
    }
}

// Shows or hides Cancel.
void ProgressLine::setCancel(std::function<void()> cancel)
{
    onCancel_ = std::move(cancel);
    cancel_->setEnabled(true);
    cancel_->setVisible(static_cast<bool>(onCancel_));
}

// Stops the clock.
void ProgressLine::finish()
{
    tick_->stop();
    updateClock();
}

// Writes the time since start as minutes and seconds; zero in screenshots.
void ProgressLine::updateClock()
{
    const qint64 seconds =
        elapsed_.isValid() && !Theme::instance().screenshotMode() ? elapsed_.elapsed() / 1000 : 0;
    clock_->setText(QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')));
}

// The step, its count and percentage as one sentence.
QString ProgressLine::summary(const QString& step, int index, int count, int percent)
{
    QString text = step;
    const auto add = [&text](const QString& part) { text += text.isEmpty() ? part : QStringLiteral(", ") + part; };
    if (count > 0 && index > 0)
        add(tr("step %1 of %2").arg(index).arg(count));
    if (percent >= 0)
        add(tr("%1 percent").arg(std::clamp(percent, 0, 100)));
    return text;
}

}
