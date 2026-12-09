#include "StateChip.h"

#include "ProgressLine.h"

#include <QPainter>
#include <QPixmap>

#include <algorithm>

namespace plynth::app {

namespace {

// A dot or, while busy, a ring in a colour, drawn sharp at the screen's pixel ratio.
QIcon dot(const QColor& colour, bool busy, int side, qreal ratio)
{
    QPixmap pixmap(qRound(side * ratio), qRound(side * ratio));
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal inset = side / 4.0;
    const QRectF circle(inset, inset, side - 2 * inset, side - 2 * inset);
    if (busy) {
        p.setPen(QPen(colour, 1.5));
        p.setBrush(Qt::NoBrush);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
    }
    p.drawEllipse(circle);
    return QIcon(pixmap);
}

}

// A chip with the Small text role, not focusable until it is made a click target.
StateChip::StateChip(QWidget* parent) : QPushButton(parent)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Chip);
    t.setText(this, TextRole::Small);
    setIconSize(QSize(t.gapTight() + t.unit(), t.gapTight() + t.unit()));
    setFocusPolicy(Qt::TabFocus);
    setState(Tone::Neutral, QString());
}

// Shows a state with its tone.
void StateChip::setState(Tone tone, const QString& text, bool busy)
{
    const Theme& t = Theme::instance();
    tone_ = tone;
    percent_ = -1;
    setText(text);
    setIcon(dot(t.tone(tone), busy, iconSize().width(), devicePixelRatioF()));
    Theme::setTone(this, tone);
}

// Shows a running job's step, count and percent.
void StateChip::setProgress(const QString& step, int index, int count, int percent)
{
    setState(Tone::Working, ProgressLine::summary(step, index, count, percent), true);
    percent_ = percent;
    update();
}

// Draws the chip, then the percent as a thin bar along its bottom.
void StateChip::paintEvent(QPaintEvent* event)
{
    QPushButton::paintEvent(event);
    if (percent_ < 0)
        return;
    const Theme& t = Theme::instance();
    const int inset = t.radiusPill() / 2;
    const int span = std::max(0, width() - 2 * inset);
    QPainter p(this);
    p.fillRect(QRect(inset, height() - 2, span, 1), t.divider());
    p.fillRect(QRect(inset, height() - 2, span * std::clamp(percent_, 0, 100) / 100, 1), t.signalAmber());
}

}
