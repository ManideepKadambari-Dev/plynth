#include "FocusRing.h"

#include "theme/Theme.h"

#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QFocusEvent>
#include <QLineEdit>
#include <QPainter>

namespace plynth::app {

namespace {

// The control a ring goes round when a widget takes focus: the spin box or combo box that holds a text field,
// else the widget itself. Null when the widget should have no ring.
QWidget* ringTarget(QWidget* widget)
{
    if (widget == nullptr)
        return nullptr;
    if (qobject_cast<QLineEdit*>(widget) != nullptr) {
        QWidget* holder = widget->parentWidget();
        if (qobject_cast<QAbstractSpinBox*>(holder) != nullptr || qobject_cast<QComboBox*>(holder) != nullptr)
            widget = holder;
    }
    if (widget->isWindow() || widget->parentWidget() == nullptr)
        return nullptr;
    if (qobject_cast<QAbstractScrollArea*>(widget) != nullptr || widget->inherits("QQuickWidget"))
        return nullptr;
    const QVariant wanted = widget->property("plynthFocusRing");
    if (wanted.isValid() && !wanted.toBool())
        return nullptr;
    return widget;
}

// Watches focus for the whole app and keeps one ring round the control that has keyboard focus.
class FocusWatcher : public QObject {
public:
    explicit FocusWatcher(QObject* parent) : QObject(parent) {}

    // Moves the ring on focus changes: Tab, Shift+Tab and shortcuts show it, a click hides it, and a return to
    // the window or from a menu shows it again on the control that had it.
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        const QEvent::Type type = event->type();
        if (type != QEvent::FocusIn && type != QEvent::FocusOut)
            return false;
        auto* widget = qobject_cast<QWidget*>(watched);
        if (widget == nullptr || qobject_cast<FocusRing*>(widget) != nullptr)
            return false;
        const Qt::FocusReason reason = static_cast<QFocusEvent*>(event)->reason();
        QWidget* target = ringTarget(widget);
        if (type == QEvent::FocusOut) {
            if (ring_ != nullptr && target != nullptr && target == shown_)
                hide();
            return false;
        }
        const bool keyboard = reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
                               reason == Qt::ShortcutFocusReason;
        if (keyboard) {
            keyboardTarget_ = target;
        } else if (reason == Qt::MouseFocusReason) {
            keyboardTarget_ = nullptr;
        }
        if (target != nullptr && target == keyboardTarget_)
            showFor(target);
        else
            hide();
        return false;
    }

private:
    // Puts the ring round a control.
    void showFor(QWidget* target)
    {
        shown_ = target;
        if (ring_ == nullptr)
            ring_ = FocusRing::pin(target);
        else
            ring_->setTarget(target);
    }

    // Takes the ring away.
    void hide()
    {
        shown_ = nullptr;
        if (ring_ != nullptr)
            ring_->setTarget(nullptr);
    }

    QPointer<FocusRing> ring_;
    QPointer<QWidget> shown_;
    QPointer<QWidget> keyboardTarget_;
};

}

// Installs the one focus watcher on the application.
void FocusRing::install()
{
    if (qApp == nullptr || qApp->findChild<QObject*>(QStringLiteral("plynthFocusWatcher"), Qt::FindDirectChildrenOnly))
        return;
    auto* watcher = new FocusWatcher(qApp);
    watcher->setObjectName(QStringLiteral("plynthFocusWatcher"));
    qApp->installEventFilter(watcher);
}

// Makes a ring round a control that shows until the control goes away.
FocusRing* FocusRing::pin(QWidget* target)
{
    if (target == nullptr || target->parentWidget() == nullptr)
        return nullptr;
    return new FocusRing(target);
}

// A ring that ignores the mouse and never takes focus. It lives beside its control and follows it.
FocusRing::FocusRing(QWidget* target) : QWidget(target->parentWidget())
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    setTarget(target);
}

// Moves the ring to another control, or hides it for none.
void FocusRing::setTarget(QWidget* target)
{
    if (target_ == target && (target == nullptr || isVisible()))
        return;
    if (target_ != nullptr)
        target_->removeEventFilter(this);
    target_ = target;
    if (target_ == nullptr) {
        hide();
        return;
    }
    if (parentWidget() != target_->parentWidget())
        setParent(target_->parentWidget());
    target_->installEventFilter(this);
    follow();
}

// Sits just outside the control, above its neighbours, and shows only while the control shows.
void FocusRing::follow()
{
    if (target_ == nullptr || target_->isHidden()) {
        hide();
        return;
    }
    const int ring = Theme::instance().focusRing();
    setGeometry(target_->geometry().adjusted(-ring, -ring, ring, ring));
    raise();
    show();
    update();
}

// Follows the control when it moves, changes size, hides or shows.
bool FocusRing::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == target_) {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::ParentChange:
            follow();
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// Draws the ring with the corner of the control plus the ring's width, in focus or, on the sheet, plan selection.
void FocusRing::paintEvent(QPaintEvent*)
{
    if (target_ == nullptr)
        return;
    const Theme& t = Theme::instance();
    bool onSheet = false;
    for (const QWidget* w = target_; w != nullptr && !onSheet; w = w->parentWidget())
        onSheet = w->property("plynthOnSheet").toBool();
    const QString role = target_->property("plynthRole").toString();
    const bool pill = role == QLatin1String("chip") || role == QLatin1String("pillTab") ||
                      role == QLatin1String("pillTabBelow") ||
                      role == QLatin1String("floating");
    const int ring = t.focusRing();
    const qreal radius = (pill ? t.radiusPill() : t.radiusControl()) + ring;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(onSheet ? t.planSelection() : t.focus(), ring));
    p.setBrush(Qt::NoBrush);
    const qreal half = ring / 2.0;
    p.drawRoundedRect(QRectF(rect()).adjusted(half, half, -half, -half), radius - half, radius - half);
}

}
