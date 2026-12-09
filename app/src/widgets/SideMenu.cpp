#include "SideMenu.h"

#include "theme/Icons.h"
#include "theme/Theme.h"

#include <QAction>
#include <QCursor>
#include <QScreen>

#include <algorithm>

namespace plynth::app {

// A menu in the Body text role with room for an icon on each row.
SideMenu::SideMenu(QWidget* parent) : QMenu(parent)
{
    setFont(Theme::instance().font(TextRole::Body));
    setToolTipsVisible(true);
}

// Adds a row with an icon, a name and a key.
QAction* SideMenu::addEntry(std::string_view iconName, const QString& name, const QKeySequence& key)
{
    QAction* action = addAction(plynth::app::icon(iconName), name);
    if (!key.isEmpty()) {
        action->setShortcut(key);
        // The key is shown here; the window's own action keeps owning the shortcut.
        action->setShortcutContext(Qt::WidgetShortcut);
        action->setShortcutVisibleInContextMenu(true);
        action->setToolTip(QStringLiteral("%1 (%2)").arg(name, key.toString(QKeySequence::NativeText)));
    }
    return action;
}

// Opens the menu touching the anchor's edge, moved back inside the screen when it would leave it.
void SideMenu::openBeside(QWidget* anchor, Qt::Edge side)
{
    if (!anchor) {
        popup(QCursor::pos());
        return;
    }
    const QSize size = sizeHint();
    QPoint at;
    switch (side) {
    case Qt::RightEdge: at = anchor->mapToGlobal(QPoint(anchor->width(), 0)); break;
    case Qt::LeftEdge: at = anchor->mapToGlobal(QPoint(-size.width(), 0)); break;
    case Qt::TopEdge: at = anchor->mapToGlobal(QPoint(0, -size.height())); break;
    case Qt::BottomEdge: at = anchor->mapToGlobal(QPoint(0, anchor->height())); break;
    }
    if (const QScreen* screen = anchor->screen()) {
        const QRect area = screen->availableGeometry();
        at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - size.width())));
        at.setY(std::clamp(at.y(), area.top(), std::max(area.top(), area.bottom() - size.height())));
    }
    popup(at);
}

}
