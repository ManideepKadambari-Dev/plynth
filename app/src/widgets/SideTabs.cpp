#include "SideTabs.h"

#include "theme/Theme.h"

#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

namespace plynth::app {

// Makes an empty strip of the theme's width that takes the keyboard by Tab.
SideTabs::SideTabs(QWidget* parent) : QWidget(parent)
{
    setFixedWidth(Theme::instance().sideTabWidth());
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
}

// Adds a tab at the end of the strip.
int SideTabs::addTab(const QString& text, const QString& toolTip)
{
    tabs_.push_back({text, toolTip});
    updateGeometry();
    update();
    return static_cast<int>(tabs_.size()) - 1;
}

// Draws one tab as the open one, or none.
void SideTabs::setCurrent(int index)
{
    index = (index >= 0 && index < count()) ? index : -1;
    if (index == current_)
        return;
    current_ = index;
    if (index >= 0)
        focusIndex_ = index;
    update();
}

// The room a tab needs along the strip: its text and a little air at each end.
int SideTabs::tabHeight(const Tab& tab) const
{
    const Theme& t = Theme::instance();
    return QFontMetrics(t.font(TextRole::Label)).horizontalAdvance(tab.text) + 2 * t.panelPadding();
}

// The rectangle of a tab; the tabs sit one under the other from the top.
QRect SideTabs::tabRect(int index) const
{
    int top = Theme::instance().gapTight();
    for (int i = 0; i < index; ++i)
        top += tabHeight(tabs_[static_cast<size_t>(i)]) + Theme::instance().gapTight();
    return QRect(0, top, width(), tabHeight(tabs_[static_cast<size_t>(index)]));
}

// The tab under a point, or -1.
int SideTabs::tabAt(const QPoint& point) const
{
    for (int i = 0; i < count(); ++i) {
        if (tabRect(i).contains(point))
            return i;
    }
    return -1;
}

// The strip is as wide as the theme says and as tall as all its tabs.
QSize SideTabs::sizeHint() const
{
    return QSize(Theme::instance().sideTabWidth(), count() > 0 ? tabRect(count() - 1).bottom() + 1 : 0);
}

QSize SideTabs::minimumSizeHint() const
{
    return sizeHint();
}

// Draws each tab with its name turned to read downwards; the open tab has a raised fill and an accent bar.
void SideTabs::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.fillRect(rect(), t.panel());
    p.fillRect(QRect(0, 0, 1, height()), t.divider());
    const int radius = t.radiusControl();
    for (int i = 0; i < count(); ++i) {
        const QRect r = tabRect(i).adjusted(t.unit(), 0, -t.unit(), 0);
        const bool open = i == current_;
        if (open || i == hover_) {
            p.setPen(Qt::NoPen);
            p.setBrush(open ? t.raised() : t.hover());
            p.drawRoundedRect(r, radius, radius);
        }
        if (open)
            p.fillRect(QRect(width() - 2, r.top() + radius, 2, r.height() - 2 * radius), t.accent());
        p.save();
        p.translate(r.center());
        p.rotate(90);
        p.setFont(t.font(TextRole::Label));
        p.setPen(open ? t.text() : (i == hover_ ? t.text() : t.muted()));
        p.drawText(QRect(-r.height() / 2, -r.width() / 2, r.height(), r.width()), Qt::AlignCenter, tabs_[static_cast<size_t>(i)].text);
        p.restore();
        if (hasFocus() && i == focusIndex_) {
            p.setPen(QPen(t.focus(), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(1, 1, -1, -1), radius, radius);
        }
    }
}

// Remembers which tab the button went down on.
void SideTabs::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        pressed_ = tabAt(event->position().toPoint());
        if (pressed_ >= 0)
            focusIndex_ = pressed_;
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

// A click is a press and a release on the same tab.
void SideTabs::mouseReleaseEvent(QMouseEvent* event)
{
    const int at = tabAt(event->position().toPoint());
    const int was = pressed_;
    pressed_ = -1;
    if (event->button() == Qt::LeftButton && at >= 0 && at == was) {
        emit tabClicked(at);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

// Lights the tab under the mouse.
void SideTabs::mouseMoveEvent(QMouseEvent* event)
{
    const int at = tabAt(event->position().toPoint());
    if (at != hover_) {
        hover_ = at;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void SideTabs::leaveEvent(QEvent* event)
{
    hover_ = -1;
    update();
    QWidget::leaveEvent(event);
}

// Up and Down move between the tabs, Space and Enter press the one in focus.
void SideTabs::keyPressEvent(QKeyEvent* event)
{
    if (count() == 0) {
        QWidget::keyPressEvent(event);
        return;
    }
    switch (event->key()) {
    case Qt::Key_Up:
        focusIndex_ = std::max(0, focusIndex_ - 1);
        update();
        return;
    case Qt::Key_Down:
        focusIndex_ = std::min(count() - 1, focusIndex_ + 1);
        update();
        return;
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_Enter:
        emit tabClicked(focusIndex_);
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(event);
}

// Shows the tooltip of the tab under the mouse.
bool SideTabs::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        const int at = tabAt(help->pos());
        if (at >= 0)
            QToolTip::showText(help->globalPos(), tabs_[static_cast<size_t>(at)].toolTip, this);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}

}
