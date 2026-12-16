#include "NumberDrag.h"

#include "Theme.h"

#include <plynth/core/Status.h>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScreen>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

constexpr const char* kNoDrag = "plynthNoDrag";
constexpr double kFineFactor = 0.1;
constexpr double kCoarseFactor = 10.0;
constexpr int kEdgeMargin = 2;

NumberDrag* g_instance = nullptr;
bool g_dragging = false;
int g_session = 0;
bool g_stepMade = false;
std::function<void()> g_dropStep;

// The text box inside a number field. Qt keeps its own accessor protected, so it is found as a child.
QLineEdit* editOf(const QAbstractSpinBox* spin)
{
    return spin->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
}

// The number field that owns this widget, or null when the widget is neither a number field nor its text box.
QAbstractSpinBox* spinOf(QObject* object)
{
    if (auto* spin = qobject_cast<QAbstractSpinBox*>(object))
        return qobject_cast<QSpinBox*>(spin) != nullptr || qobject_cast<QDoubleSpinBox*>(spin) != nullptr ? spin : nullptr;
    if (auto* edit = qobject_cast<QLineEdit*>(object)) {
        auto* spin = qobject_cast<QAbstractSpinBox*>(edit->parent());
        if (spin != nullptr && editOf(spin) == edit)
            return qobject_cast<QSpinBox*>(spin) != nullptr || qobject_cast<QDoubleSpinBox*>(spin) != nullptr ? spin : nullptr;
    }
    return nullptr;
}

// True when the field is being typed in, so a drag on it would select text instead.
bool hasFocus(const QAbstractSpinBox* spin)
{
    return spin->hasFocus() || (editOf(spin) != nullptr && editOf(spin)->hasFocus());
}

// True when dragging may start on this field.
bool canDrag(const QAbstractSpinBox* spin)
{
    return spin->isEnabled() && !spin->isReadOnly() && !spin->property(kNoDrag).toBool();
}

// Shows the drag cursor on a field that has no focus and the usual text cursor on one that has.
void updateCursor(QAbstractSpinBox* spin)
{
    const bool drag = canDrag(spin) && !hasFocus(spin);
    if (drag) {
        spin->setCursor(Theme::instance().numberDragCursor());
        if (editOf(spin) != nullptr)
            editOf(spin)->setCursor(Theme::instance().numberDragCursor());
    } else {
        spin->unsetCursor();
        if (editOf(spin) != nullptr)
            editOf(spin)->setCursor(Qt::IBeamCursor);
    }
}

double stepOf(const QAbstractSpinBox* spin)
{
    if (const auto* d = qobject_cast<const QDoubleSpinBox*>(spin))
        return d->singleStep();
    if (const auto* i = qobject_cast<const QSpinBox*>(spin))
        return static_cast<double>(i->singleStep());
    return 1.0;
}

double valueOf(const QAbstractSpinBox* spin)
{
    if (const auto* d = qobject_cast<const QDoubleSpinBox*>(spin))
        return d->value();
    if (const auto* i = qobject_cast<const QSpinBox*>(spin))
        return static_cast<double>(i->value());
    return 0.0;
}

double minOf(const QAbstractSpinBox* spin)
{
    if (const auto* d = qobject_cast<const QDoubleSpinBox*>(spin))
        return d->minimum();
    if (const auto* i = qobject_cast<const QSpinBox*>(spin))
        return static_cast<double>(i->minimum());
    return 0.0;
}

double maxOf(const QAbstractSpinBox* spin)
{
    if (const auto* d = qobject_cast<const QDoubleSpinBox*>(spin))
        return d->maximum();
    if (const auto* i = qobject_cast<const QSpinBox*>(spin))
        return static_cast<double>(i->maximum());
    return 0.0;
}

void setValueOf(QAbstractSpinBox* spin, double value)
{
    if (auto* d = qobject_cast<QDoubleSpinBox*>(spin))
        d->setValue(value);
    else if (auto* i = qobject_cast<QSpinBox*>(spin))
        i->setValue(static_cast<int>(std::lround(value)));
}

// Several commands of one drag that undo and redo as one step. A command added to it is first offered to the last
// one, so commands that merge on their own stay small.
class DragStep : public plynth::Command {
public:
    DragStep(int session, std::unique_ptr<plynth::Command> first) : session_(session)
    {
        steps_.push_back(std::move(first));
    }

    std::string name() const override { return steps_.front()->name(); }

    Status apply(Project& project) override
    {
        for (std::size_t i = 0; i < steps_.size(); ++i) {
            const Status s = steps_[i]->apply(project);
            if (!s.ok()) {
                for (std::size_t j = i; j > 0; --j)
                    steps_[j - 1]->undo(project);
                return s;
            }
        }
        return {};
    }

    void undo(Project& project) override
    {
        for (std::size_t i = steps_.size(); i > 0; --i)
            steps_[i - 1]->undo(project);
    }

    unsigned changes() const override
    {
        unsigned flags = 0;
        for (const auto& step : steps_)
            flags |= step->changes();
        return flags;
    }

    Id floorId() const override
    {
        Id common = steps_.front()->floorId();
        for (const auto& step : steps_)
            if (step->floorId() != common)
                return {};
        return common;
    }

    bool mergeWith(const Command& next) override
    {
        const auto* other = dynamic_cast<const DragStep*>(&next);
        if (other == nullptr || other->session_ != session_)
            return false;
        for (const auto& step : other->steps_) {
            if (!steps_.back()->mergeWith(*step))
                steps_.push_back(step);
        }
        return true;
    }

private:
    int session_;
    std::vector<std::shared_ptr<plynth::Command>> steps_;
};

}

NumberDrag::NumberDrag(QObject* parent) : QObject(parent) {}

// Puts the filter on the application so every number field gets the drag.
void NumberDrag::install()
{
    if (g_instance != nullptr || qApp == nullptr)
        return;
    g_instance = new NumberDrag(qApp);
    qApp->installEventFilter(g_instance);
}

bool NumberDrag::isDragging()
{
    return g_dragging;
}

// Joins a command into the step of the drag that is on, or returns it unchanged when none is.
std::unique_ptr<plynth::Command> NumberDrag::joinDrag(std::unique_ptr<plynth::Command> command)
{
    if (!g_dragging || command == nullptr)
        return command;
    g_stepMade = true;
    return std::make_unique<DragStep>(g_session, std::move(command));
}

// Sets what removes the last undo step, which a cancelled drag calls once its commands have taken each other back.
void NumberDrag::setDropStepHandler(std::function<void()> handler)
{
    g_dropStep = std::move(handler);
}

bool NumberDrag::eventFilter(QObject* watched, QEvent* event)
{
    if (replaying_)
        return false;
    switch (event->type()) {
    case QEvent::Enter:
    case QEvent::FocusIn:
    case QEvent::FocusOut:
    case QEvent::EnabledChange:
        if (QAbstractSpinBox* spin = spinOf(watched))
            updateCursor(spin);
        return false;
    case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton || pressed_)
            return false;
        QAbstractSpinBox* spin = spinOf(watched);
        return spin != nullptr && handlePress(spin, mouse);
    }
    case QEvent::MouseMove:
        return pressed_ && handleMove(static_cast<QMouseEvent*>(event));
    case QEvent::MouseButtonRelease:
        return pressed_ && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton &&
               handleRelease(static_cast<QMouseEvent*>(event));
    case QEvent::ShortcutOverride:
        if (dragging_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape)
            event->accept();
        return false;
    case QEvent::KeyPress:
        if (dragging_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            endDrag(true);
            return true;
        }
        return false;
    default:
        return false;
    }
}

// Takes the press on a field with no focus. The press is kept back until it is clear whether it is a click or the
// start of a drag.
bool NumberDrag::handlePress(QAbstractSpinBox* spin, QMouseEvent* event)
{
    if (!canDrag(spin) || hasFocus(spin))
        return false;
    spin_ = spin;
    pressed_ = true;
    dragging_ = false;
    startGlobal_ = event->globalPosition().toPoint();
    lastGlobal_ = startGlobal_;
    startValue_ = valueOf(spin);
    raw_ = startValue_;
    step_ = stepOf(spin);
    spin->grabMouse();
    return true;
}

// Starts the drag once the pointer has moved past the drag distance, then follows it.
bool NumberDrag::handleMove(QMouseEvent* event)
{
    if (spin_ == nullptr && !dragging_) {
        pressed_ = false;
        return false;
    }
    const QPoint position = event->globalPosition().toPoint();
    if (!dragging_) {
        if ((position - startGlobal_).manhattanLength() < QApplication::startDragDistance())
            return true;
        beginDrag();
        lastGlobal_ = position;
        return true;
    }
    QPoint now = position;
    const int delta = now.x() - lastGlobal_.x();
    lastGlobal_ = now;
    wrapAtEdge(now);
    if (spin_ == nullptr) {
        endDrag(true);
        return true;
    }
    if (delta != 0)
        applyDelta(delta, event->modifiers());
    return true;
}

void NumberDrag::beginDrag()
{
    dragging_ = true;
    g_dragging = true;
    ++g_session;
    g_stepMade = false;
    QGuiApplication::setOverrideCursor(QCursor(Qt::BlankCursor));
}

// Moves the value by the pixels the pointer moved and sets it on the field, which runs the field's own edit at once.
void NumberDrag::applyDelta(int pixels, Qt::KeyboardModifiers modifiers)
{
    double factor = 1.0;
    if (modifiers.testFlag(Qt::ShiftModifier))
        factor = kFineFactor;
    else if (modifiers.testFlag(Qt::ControlModifier))
        factor = kCoarseFactor;
    const int perStep = std::max(1, Theme::instance().dragPixelsPerStep());
    raw_ += static_cast<double>(pixels) / perStep * step_ * factor;
    raw_ = std::clamp(raw_, minOf(spin_), maxOf(spin_));
    setValueOf(spin_, raw_);
}

// When the pointer reaches a screen edge, puts it on the other edge so the drag never runs out of room.
void NumberDrag::wrapAtEdge(QPoint& position)
{
    const QScreen* screen = QGuiApplication::screenAt(position);
    if (screen == nullptr)
        return;
    const QRect area = screen->geometry();
    int x = position.x();
    if (x <= area.left() + kEdgeMargin)
        x = area.right() - kEdgeMargin - 1;
    else if (x >= area.right() - kEdgeMargin)
        x = area.left() + kEdgeMargin + 1;
    else
        return;
    position.setX(x);
    QCursor::setPos(position);
    lastGlobal_ = position;
}

bool NumberDrag::handleRelease(QMouseEvent* event)
{
    if (dragging_) {
        endDrag(false);
        return true;
    }
    clickInstead(event);
    return true;
}

// Ends a drag. A finished drag sends editingFinished once, inside the step, so a field that saves when editing
// finishes is saved as part of it. A cancelled one puts the first value back and then drops its undo step, which
// has nothing left in it.
void NumberDrag::endDrag(bool cancelled)
{
    QAbstractSpinBox* spin = spin_.data();
    if (spin != nullptr) {
        if (cancelled) {
            setValueOf(spin, startValue_);
            if (g_stepMade && g_dropStep)
                g_dropStep();
        } else {
            QMetaObject::invokeMethod(spin, "editingFinished", Qt::DirectConnection);
        }
        spin->releaseMouse();
    }
    g_dragging = false;
    dragging_ = false;
    pressed_ = false;
    spin_.clear();
    QGuiApplication::restoreOverrideCursor();
    QCursor::setPos(startGlobal_);
}

// A press and release without a drag is a click: the field takes the focus and the click goes on to its text box so
// the caret lands where the user pressed.
void NumberDrag::clickInstead(QMouseEvent* event)
{
    QAbstractSpinBox* spin = spin_.data();
    pressed_ = false;
    spin_.clear();
    if (spin == nullptr)
        return;
    spin->releaseMouse();
    spin->setFocus(Qt::MouseFocusReason);
    QWidget* target = editOf(spin) != nullptr ? static_cast<QWidget*>(editOf(spin)) : spin;
    const QPointF local = target->mapFromGlobal(event->globalPosition());
    replaying_ = true;
    QMouseEvent press(QEvent::MouseButtonPress, local, event->globalPosition(), Qt::LeftButton, Qt::LeftButton,
                      event->modifiers());
    QApplication::sendEvent(target, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, local, event->globalPosition(), Qt::LeftButton, Qt::NoButton,
                        event->modifiers());
    QApplication::sendEvent(target, &release);
    replaying_ = false;
}

}
