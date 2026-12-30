#include "window/OpenGuard.h"

#include "window/TitleBar.h"

#include <QApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>

namespace plynth::app {

OpenGuard::OpenGuard(QObject* parent) : QObject(parent)
{
}

// Closes an open menu, whose entries belong to the old project, and starts looking at every event of the app.
void OpenGuard::start(const QList<QWidget*>& free)
{
    free_.clear();
    for (QWidget* widget : free)
        free_.append(widget);
    if (active_)
        return;
    active_ = true;
    pressHeld_ = false;
    if (QWidget* menu = QApplication::activePopupWidget())
        menu->close();
    qApp->installEventFilter(this);
}

// Stops looking at events.
void OpenGuard::stop()
{
    if (!active_)
        return;
    active_ = false;
    pressHeld_ = false;
    qApp->removeEventFilter(this);
}

// True for the widgets given to start, for the title bar with its window buttons, and for everything while a dialog
// waits for an answer, because the dialog itself keeps the other windows from working.
bool OpenGuard::isFree(QWidget* widget) const
{
    if (QApplication::activeModalWidget() != nullptr)
        return true;
    if (qobject_cast<TitleBar*>(widget) != nullptr || qobject_cast<TitleButton*>(widget) != nullptr)
        return true;
    for (const QPointer<QWidget>& free : free_)
        if (free && (free == widget || free->isAncestorOf(widget)))
            return true;
    return false;
}

// Takes the input that is not for a free widget. The rest, such as drawing, sizes, focus and timers, goes through.
bool OpenGuard::eventFilter(QObject* watched, QEvent* event)
{
    if (!active_)
        return false;
    // A shortcut goes to its action, not to a widget.
    if (event->type() == QEvent::Shortcut) {
        if (QApplication::activeModalWidget() != nullptr)
            return false;
        emit held();
        return true;
    }
    if (!watched->isWidgetType())
        return false;
    auto* widget = static_cast<QWidget*>(watched);
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        if (isFree(widget))
            return false;
        pressHeld_ = true;
        event->accept();
        emit held();
        return true;
    case QEvent::MouseMove:
        if (!pressHeld_ || isFree(widget))
            return false;
        event->accept();
        return true;
    case QEvent::MouseButtonRelease:
        if (!pressHeld_ || isFree(widget))
            return false;
        pressHeld_ = static_cast<QMouseEvent*>(event)->buttons() != Qt::NoButton;
        event->accept();
        return true;
    case QEvent::KeyPress: {
        if (isFree(widget))
            return false;
        const auto* key = static_cast<QKeyEvent*>(event);
        // Windows closes the window for this one.
        if (key->key() == Qt::Key_F4 && (key->modifiers() & Qt::AltModifier))
            return false;
        event->accept();
        if (key->key() == Qt::Key_Escape)
            emit cancelRequested();
        else if (!key->text().isEmpty() || key->key() == Qt::Key_Delete)
            emit held();
        return true;
    }
    case QEvent::Wheel:
    case QEvent::ContextMenu:
    case QEvent::InputMethod:
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease:
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
        if (isFree(widget))
            return false;
        event->accept();
        return true;
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop:
        if (isFree(widget))
            return false;
        event->ignore();
        if (event->type() == QEvent::Drop)
            emit held();
        return true;
    default:
        return false;
    }
}

}
