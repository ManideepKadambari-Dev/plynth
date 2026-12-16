#include "ToolRail.h"

#include "catalog/LibraryHost.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"
#include "widgets/Motion.h"
#include "widgets/SideMenu.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QEnterEvent>
#include <QEvent>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMetaObject>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QRegion>
#include <QScrollArea>
#include <QShowEvent>
#include <QHideEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <string>

namespace plynth::app {

// One row of the rail: an icon in a square, a label when the rail is open, an amber bar when it holds the tool in
// use and a small mark when a click opens a menu of tools.
class RailButton : public QAbstractButton {
public:
    RailButton(ToolRail* rail, std::string_view icon, QWidget* parent)
        : QAbstractButton(parent), rail_(rail), icon_(icon)
    {
        const Theme& t = Theme::instance();
        setFocusPolicy(Qt::TabFocus);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(t.railWidth() - 2 * t.gapTight() + 2 * t.focusRing());
    }

    // Shows another icon, such as the last used tool of a group.
    void setIconName(std::string_view name)
    {
        if (icon_ == name)
            return;
        icon_ = std::string(name);
        update();
    }

    // Marks the row as holding the tool in use.
    void setMarked(bool marked)
    {
        if (marked_ == marked)
            return;
        marked_ = marked;
        update();
    }

    // Draws the row dimmed like a disabled one while it stays clickable.
    void setDimmed(bool dimmed)
    {
        dimmed_ = dimmed;
        update();
    }

    // Says whether a click opens a menu of tools.
    void setHasMenu(bool hasMenu)
    {
        hasMenu_ = hasMenu;
        update();
    }

    // The rail's narrow width and the row height.
    QSize sizeHint() const override { return QSize(Theme::instance().railWidth(), height()); }

protected:
    // Draws the fill of the row's state, the amber bar, the icon, the label and the focus ring.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const int ring = t.focusRing();
        const QRectF face = QRectF(rect()).adjusted(t.gapTight(), ring, -t.gapTight(), -ring);
        const qreal radius = t.radiusControl();
        const bool hovered = underMouse() && isEnabled() && !dimmed_;

        QColor fill;
        if (isDown())
            fill = t.overlay();
        else if (hovered)
            fill = t.hover();
        else if (marked_ || isChecked())
            fill = t.raised();
        if (fill.isValid()) {
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(face, radius, radius);
        }

        if (marked_) {
            const qreal bar = t.unit() - 1;
            p.setPen(Qt::NoPen);
            p.setBrush(t.signalAmber());
            p.drawRoundedRect(QRectF(0, face.top() + t.gapTight(), bar, face.height() - 2 * t.gapTight()), bar / 2,
                              bar / 2);
        }

        QColor ink = t.muted();
        if (!isEnabled() || dimmed_)
            ink = t.disabled();
        else if (marked_ || isChecked() || hovered || hasFocus())
            ink = t.text();

        const int side = t.iconSize();
        const qreal inset = (face.height() - side) / 2.0;
        p.drawPixmap(QPointF(face.left() + inset, face.top() + inset),
                     iconPixmap(icon_, side, ink, devicePixelRatioF()));

        const int markRoom = hasMenu_ ? t.iconSizeSmall() + t.unit() : 0;
        const qreal textLeft = face.left() + face.height();
        const qreal room = face.right() - t.gapTight() - markRoom - textLeft;
        const bool labelled = room >= 2 * t.gap();
        if (labelled) {
            const QFont font = t.font(TextRole::Label);
            p.setFont(font);
            p.setPen(ink);
            const QString shown = QFontMetrics(font).elidedText(text(), Qt::ElideRight, static_cast<int>(room));
            p.drawText(QRectF(textLeft, face.top(), room, face.height()), Qt::AlignVCenter | Qt::AlignLeft, shown);
        }

        if (hasMenu_) {
            if (labelled) {
                const int small = t.iconSizeSmall();
                p.drawPixmap(QPointF(face.right() - t.gapTight() - small, face.center().y() - small / 2.0),
                             iconPixmap("chevron-right", small, t.muted(), devicePixelRatioF()));
            } else {
                const qreal s = t.unit();
                const QPointF corner = face.bottomRight() - QPointF(s / 2 + 1, s / 2 + 1);
                p.setPen(Qt::NoPen);
                p.setBrush(isEnabled() ? t.muted() : t.disabled());
                p.drawPolygon(QPolygonF({corner, corner - QPointF(s, 0), corner - QPointF(0, s)}));
            }
        }

        if (hasFocus()) {
            QPen pen(t.focus(), ring);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            const qreal out = ring / 2.0;
            p.drawRoundedRect(face.adjusted(-out, -out, out, out), radius + out, radius + out);
        }
    }

    // Shows the hover fill.
    void enterEvent(QEnterEvent* event) override
    {
        QAbstractButton::enterEvent(event);
        update();
    }

    // Takes the hover fill away.
    void leaveEvent(QEvent* event) override
    {
        QAbstractButton::leaveEvent(event);
        update();
    }

    // Draws the focus ring and lets the rail open and scroll the row into view.
    void focusInEvent(QFocusEvent* event) override
    {
        QAbstractButton::focusInEvent(event);
        update();
        rail_->buttonFocused(this, event->reason());
    }

    // Takes the focus ring away.
    void focusOutEvent(QFocusEvent* event) override
    {
        QAbstractButton::focusOutEvent(event);
        update();
    }

    // Enter and Right run the row, Up and Down move along the rail, Esc closes it.
    void keyPressEvent(QKeyEvent* event) override
    {
        switch (event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (isEnabled())
                click();
            event->accept();
            return;
        case Qt::Key_Right:
            if (hasMenu_ && isEnabled()) {
                click();
                event->accept();
                return;
            }
            break;
        case Qt::Key_Up:
            focusNextPrevChild(false);
            event->accept();
            return;
        case Qt::Key_Down:
            focusNextPrevChild(true);
            event->accept();
            return;
        case Qt::Key_Escape:
            rail_->escapePressed();
            event->accept();
            return;
        default:
            break;
        }
        QAbstractButton::keyPressEvent(event);
    }

private:
    ToolRail* rail_;
    std::string icon_;
    bool marked_ = false;
    bool hasMenu_ = false;
    bool dimmed_ = false;
};

// The visible rail. It lies over the plan when open and tells the rail when the pointer comes and goes.
class RailSurface : public QWidget {
public:
    RailSurface(ToolRail* rail, QWidget* parent) : QWidget(parent), rail_(rail) {}

protected:
    // Draws the panel fill and the hairline on the right edge.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.fillRect(rect(), t.panel());
        p.fillRect(QRect(width() - 1, 0, 1, height()), t.divider());
    }

    // The open width changes while it slides, so the part cut away below the top bar follows.
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        rail_->updateMask();
    }

    // The pointer came in: the rail opens after the hover delay.
    void enterEvent(QEnterEvent* event) override
    {
        QWidget::enterEvent(event);
        rail_->pointerEntered();
    }

    // The pointer left: the rail closes unless pinned, focused or showing a menu.
    void leaveEvent(QEvent* event) override
    {
        QWidget::leaveEvent(event);
        rail_->pointerLeft();
    }

private:
    ToolRail* rail_;
};

namespace {

// A hairline between parts of the rail, lined up with the rows.
class RailRule : public QWidget {
public:
    explicit RailRule(QWidget* parent) : QWidget(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(Theme::instance().gap());
    }

protected:
    // Draws the line across the middle.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.fillRect(QRect(t.gapTight(), height() / 2, std::max(0, width() - 2 * t.gapTight()), 1), t.divider());
    }
};

}

// Builds the rail and follows the tool in use and which tools can be used.
ToolRail::ToolRail(ToolController* tools, QWidget* parent) : QWidget(parent), tools_(tools)
{
    const Theme& t = Theme::instance();
    setFixedWidth(t.railWidth());
    hoverTimer_ = new QTimer(this);
    hoverTimer_->setSingleShot(true);
    hoverTimer_->setInterval(t.railDelayMs());
    connect(hoverTimer_, &QTimer::timeout, this, [this]() {
        if (pointerInside())
            setOpen(true);
    });
    build();
    connect(tools_, &ToolController::activeChanged, this, [this](ToolId) { refresh(); });
    connect(tools_, &ToolController::availabilityChanged, this, &ToolRail::refresh);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (!surface_ || !open_ || (now && surface_->isAncestorOf(now)))
            return;
        maybeClose();
    });
    attach();
    refresh();
}

// Takes the visible rail away with the rail, since it may live in the window rather than in the rail.
ToolRail::~ToolRail()
{
    disconnect(qApp, nullptr, this, nullptr);
    for (const QPointer<QWidget>& w : watched_) {
        if (w)
            w->removeEventFilter(this);
    }
    RailSurface* surface = surface_.data();
    surface_ = nullptr;
    delete surface;
}

// Makes the visible rail: the six tool groups, the three catalog windows, then Terminal, Help, Settings and the pin
// at the bottom, all in one column that scrolls with hidden bars when the window is short.
void ToolRail::build()
{
    const Theme& t = Theme::instance();
    surface_ = new RailSurface(this, this);
    surface_->setFixedWidth(t.railWidth());
    auto* outer = new QVBoxLayout(surface_);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    scroll_ = new QScrollArea(surface_);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setWidgetResizable(true);
    scroll_->setFocusPolicy(Qt::NoFocus);
    scroll_->setAutoFillBackground(false);
    scroll_->viewport()->setAutoFillBackground(false);
    auto* host = new QWidget(scroll_);
    host->setAutoFillBackground(false);
    scroll_->setWidget(host);
    outer->addWidget(scroll_);

    auto* column = new QVBoxLayout(host);
    column->setContentsMargins(0, t.gapTight(), 0, t.gapTight());
    column->setSpacing(0);

    groups_ = {
        {QStringLiteral("select"), tr("Select"), "select", {ToolId::Select}},
        {QStringLiteral("walls"), tr("Walls and rooms"), "group-walls",
         {ToolId::Wall, ToolId::Opening, ToolId::CornerWindow, ToolId::BayWindow, ToolId::Room, ToolId::Scale,
          ToolId::Detect}},
        {QStringLiteral("stairs"), tr("Stairs and levels"), "group-stairs",
         {ToolId::Stair, ToolId::FloorVoid, ToolId::Tower, ToolId::Shell, ToolId::Column}},
        {QStringLiteral("outside"), tr("Outside"), "group-outside",
         {ToolId::Canopy, ToolId::Deck, ToolId::Railing, ToolId::Awning, ToolId::SlatScreen, ToolId::Dormer,
          ToolId::Site}},
        {QStringLiteral("lights"), tr("Lights"), "group-lights", {ToolId::Light, ToolId::LightStrip}},
        {QStringLiteral("furniture"), tr("Furniture"), "furniture", {ToolId::Furniture}},
    };
    for (size_t i = 0; i < groups_.size(); ++i) {
        Group& group = groups_[i];
        group.last = group.tools.front();
        group.button = addButton(host, group.icon, group.name, {});
        group.button->setHasMenu(group.tools.size() > 1);
        connect(group.button, &QAbstractButton::clicked, this, [this, i]() { groupClicked(i); });
        column->addWidget(group.button);
    }

    column->addWidget(new RailRule(host));
    const auto addWindow = [&](const QString& name, std::string_view icon, const QString& label, const QString& tip) {
        RailButton* button = addButton(host, icon, label, tip);
        connect(button, &QAbstractButton::clicked, this, [this, name]() { emit windowRequested(name); });
        column->addWidget(button);
    };
    addWindow(QStringLiteral("assets"), "assets", tr("Assets"), tr("Open the Assets window (Ctrl+Shift+A)"));
    addWindow(QStringLiteral("materials"), "materials", tr("Materials"), tr("Open the Materials window (Ctrl+Shift+M)"));
    addWindow(QStringLiteral("sources"), "sources", tr("Sources"), tr("Open the Sources window (Ctrl+Shift+I)"));
    column->addStretch(1);

    RailButton* terminal = addButton(host, "terminal", tr("Terminal"), tr("Show or hide the terminal on the right side (Ctrl+`)"));
    connect(terminal, &QAbstractButton::clicked, this, &ToolRail::terminalRequested);
    column->addWidget(terminal);
    RailButton* help = addButton(host, "help", tr("Help"), tr("Open the help pages (F1)"));
    connect(help, &QAbstractButton::clicked, this, &ToolRail::helpRequested);
    column->addWidget(help);
    RailButton* settings = addButton(host, "settings", tr("Settings"), tr("Open the settings"));
    connect(settings, &QAbstractButton::clicked, this, &ToolRail::settingsRequested);
    column->addWidget(settings);
    column->addWidget(new RailRule(host));
    pin_ = addButton(host, "pin", tr("Keep open"), tr("Keep the rail open with its labels"));
    pin_->setCheckable(true);
    connect(pin_, &QAbstractButton::clicked, this, [this](bool checked) { setPinned(checked); });
    column->addWidget(pin_);
}

// Makes one row with its icon, label and tooltip.
RailButton* ToolRail::addButton(QWidget* host, std::string_view icon, const QString& label, const QString& tip)
{
    auto* button = new RailButton(this, icon, host);
    button->setText(label);
    button->setAccessibleName(label);
    if (!tip.isEmpty())
        button->setToolTip(tip);
    return button;
}

// Marks the group of the tool in use, shows each group's last used tool and disables tools that cannot be used.
void ToolRail::refresh()
{
    const ToolId active = tools_->active();
    for (Group& group : groups_) {
        const bool holds = std::find(group.tools.begin(), group.tools.end(), active) != group.tools.end();
        if (holds) {
            group.last = active;
            group.used = true;
        }
        group.button->setMarked(holds);
        if (group.tools.size() == 1) {
            const ToolId id = group.tools.front();
            group.button->setIconName(toolIcon(id));
            const bool needsLibrary = id == ToolId::Furniture && library_ && !library_->hasLibrary();
            group.button->setDimmed(needsLibrary);
            if (needsLibrary) {
                group.button->setEnabled(true);
                group.button->setToolTip(QStringLiteral("%1 (%2)<br>%3")
                                             .arg(toolName(id).toHtmlEscaped(), toolKey(id),
                                                  LibraryHost::noLibraryReason().toHtmlEscaped()));
                continue;
            }
            group.button->setEnabled(tools_->isAvailable(id));
            group.button->setToolTip(toolTip(id));
            continue;
        }
        group.button->setIconName(group.used ? toolIcon(group.last) : group.icon);
        QString tip = tr("%1: pick a tool").arg(group.name);
        if (group.used)
            tip += QStringLiteral("\n") + tr("Last used: %1 (%2)").arg(toolName(group.last), toolKey(group.last));
        group.button->setToolTip(tip);
    }
}

// A group of one tool picks it; a larger group opens its menu.
void ToolRail::groupClicked(size_t index)
{
    const Group& group = groups_[index];
    if (group.tools.size() == 1) {
        if (group.tools.front() == ToolId::Furniture && library_ && !library_->hasLibrary()) {
            library_->requestChooseLibrary();
            return;
        }
        tools_->setActive(group.tools.front());
        return;
    }
    openMenu(index);
}

// Opens the menu beside a group with each tool's icon, name and key. A tool that cannot be used now stays in the
// menu, disabled, with the reason in its tooltip.
void ToolRail::openMenu(size_t index)
{
    if (menu_)
        menu_->close();
    const Group& group = groups_[index];
    auto* menu = new SideMenu(surface_);
    menu_ = menu;
    for (ToolId id : group.tools) {
        QAction* action = menu->addEntry(toolIcon(id), toolName(id), QKeySequence(toolKey(id)));
        action->setCheckable(true);
        action->setChecked(tools_->active() == id);
        action->setEnabled(tools_->isAvailable(id));
        action->setToolTip(toolTip(id));
        connect(action, &QAction::triggered, this, [this, id]() { tools_->setActive(id); });
    }
    connect(menu, &QMenu::aboutToHide, this, [this, menu]() {
        menu->deleteLater();
        QTimer::singleShot(0, this, [this]() { maybeClose(); });
    });
    menu->openBeside(group.button, Qt::RightEdge);
}

// The tooltip of a tool: its name and key, the longer help, and why it cannot be used now when it cannot.
QString ToolRail::toolTip(ToolId id) const
{
    QString tip = QStringLiteral("%1 (%2)").arg(toolName(id).toHtmlEscaped(), toolKey(id));
    const QString more = tools_->tooltip(id);
    if (!more.isEmpty())
        tip += QStringLiteral("<br>") + more.toHtmlEscaped();
    if (!tools_->isAvailable(id))
        tip += QStringLiteral("<br>") + tools_->unavailableReason(id).toHtmlEscaped();
    return tip;
}

// Slides the visible rail open with labels or back to icons. Open and not pinned, it floats over the plan with
// the overlay shadow.
void ToolRail::setOpen(bool open)
{
    if (pinned_ && !open)
        return;
    if (open == open_ || !surface_)
        return;
    open_ = open;
    updateMask();
    const Theme& t = Theme::instance();
    const int to = open ? t.railOpenWidth() : t.railWidth();
    if (open) {
        surface_->raise();
        if (!pinned_)
            t.applyShadow(surface_, Elevation::Overlay);
    }
    QPointer<RailSurface> surface = surface_;
    const auto done = [surface, open]() {
        if (surface && !open)
            surface->setGraphicsEffect(nullptr);
    };
    if (!isVisible()) {
        surface_->setFixedWidth(to);
        done();
        return;
    }
    motion::slideWidth(surface_, to, done);
}

// Keeps the rail open, taking its room from the plan, or lets it close again.
void ToolRail::setPinned(bool pinned)
{
    if (pinned == pinned_)
        return;
    pinned_ = pinned;
    updateMask();
    const Theme& t = Theme::instance();
    if (pin_) {
        pin_->setChecked(pinned);
        pin_->setToolTip(pinned ? tr("Let the rail close when the pointer leaves")
                                : tr("Keep the rail open with its labels"));
    }
    const int to = pinned ? t.railOpenWidth() : t.railWidth();
    if (isVisible())
        motion::slideWidth(this, to);
    else
        setFixedWidth(to);
    if (pinned) {
        setOpen(true);
        if (surface_)
            surface_->setGraphicsEffect(nullptr);
    } else {
        if (open_ && surface_)
            t.applyShadow(surface_, Elevation::Overlay);
        maybeClose();
    }
    emit pinnedChanged(pinned);
}

// For checks: opens the rail with labels at once.
void ToolRail::openForCheck()
{
    setOpen(true);
}

// For checks: opens the rail and the menu of one group.
void ToolRail::openGroupForCheck(const QString& group)
{
    openForCheck();
    const QString id = group.trimmed().toLower();
    for (size_t i = 0; i < groups_.size(); ++i) {
        if (groups_[i].id == id && groups_[i].tools.size() > 1) {
            openMenu(i);
            return;
        }
    }
}

// Puts the visible rail in the window, so it can lie over the plan, and follows every parent that can move it.
void ToolRail::attach()
{
    if (!surface_)
        return;
    QWidget* host = window();
    if (surface_->parentWidget() != host)
        surface_->setParent(host);
    for (const QPointer<QWidget>& w : watched_) {
        if (w)
            w->removeEventFilter(this);
    }
    watched_.clear();
    if (host != this) {
        for (QWidget* w = parentWidget(); w; w = w->parentWidget()) {
            w->installEventFilter(this);
            watched_.emplace_back(w);
            if (w->isWindow())
                break;
        }
    }
    place();
    // Hidden on purpose while the rail is hidden, so showing the window does not show it over another page.
    if (isVisible()) {
        surface_->show();
        surface_->raise();
    } else {
        surface_->hide();
    }
}

// Lines the visible rail up with the rail's place in the window, at the rail's full height.
void ToolRail::place()
{
    if (!surface_)
        return;
    QWidget* host = surface_->parentWidget();
    if (host == nullptr)
        return;
    QPoint at;
    if (host != this) {
        if (!host->isAncestorOf(this))
            return;
        at = mapTo(host, QPoint(0, 0));
    }
    surface_->move(at);
    surface_->setFixedHeight(height());
    updateMask();
}

// Follows the library so the Furniture group shows whether a folder is set.
void ToolRail::watchLibrary(LibraryHost* library)
{
    if (library_)
        disconnect(library_, nullptr, this, nullptr);
    library_ = library;
    if (library_)
        connect(library_, &LibraryHost::libraryChanged, this, &ToolRail::refresh);
    refresh();
}

// Remembers the bar the open rail starts below.
void ToolRail::setFlyoutBelow(QWidget* widget)
{
    flyoutBelow_ = widget;
    updateMask();
}

// While the rail floats open, cuts the part of its labels column that lies over the top bar away, so the page tabs
// stay in view and clickable. The narrow icon column stays whole.
void ToolRail::updateMask()
{
    if (!surface_)
        return;
    if (!open_ || pinned_ || !flyoutBelow_ || !flyoutBelow_->isVisible()) {
        if (!surface_->mask().isEmpty())
            surface_->clearMask();
        return;
    }
    const int below = std::clamp(mapFromGlobal(flyoutBelow_->mapToGlobal(QPoint(0, flyoutBelow_->height()))).y(), 0,
                                 surface_->height());
    const int narrow = std::min(Theme::instance().railWidth(), surface_->width());
    QRegion region(0, 0, narrow, surface_->height());
    region += QRegion(0, below, surface_->width(), surface_->height() - below);
    surface_->setMask(region);
}

// True when the pointer is over the visible rail.
bool ToolRail::pointerInside() const
{
    return surface_ && surface_->isVisible() && surface_->rect().contains(surface_->mapFromGlobal(QCursor::pos()));
}

// True when the keyboard focus is on a row of the rail.
bool ToolRail::focusInside() const
{
    QWidget* focus = QApplication::focusWidget();
    return focus != nullptr && surface_ && surface_->isAncestorOf(focus);
}

// Closes the rail when nothing holds it open: not pinned, no menu, no pointer and no focus on it.
void ToolRail::maybeClose()
{
    if (pinned_ || !open_)
        return;
    if (menu_ && menu_->isVisible())
        return;
    if (pointerInside() || focusInside())
        return;
    setOpen(false);
}

// Starts the hover delay before the rail opens.
void ToolRail::pointerEntered()
{
    if (!open_)
        hoverTimer_->start();
}

// Stops the hover delay and closes the rail if nothing else holds it open.
void ToolRail::pointerLeft()
{
    hoverTimer_->stop();
    maybeClose();
}

// Keeps a focused row in view and opens the rail when the keyboard brought the focus here.
void ToolRail::buttonFocused(RailButton* button, Qt::FocusReason reason)
{
    if (scroll_)
        scroll_->ensureWidgetVisible(button, 0, Theme::instance().gapTight());
    if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason || reason == Qt::ShortcutFocusReason ||
        reason == Qt::OtherFocusReason)
        setOpen(true);
}

// Esc on the rail closes it and gives the keyboard back to the window.
void ToolRail::escapePressed()
{
    hoverTimer_->stop();
    if (pinned_)
        return;
    if (QWidget* focus = QApplication::focusWidget(); focus && surface_ && surface_->isAncestorOf(focus))
        focus->clearFocus();
    setOpen(false);
}

// A new parent may put the rail in another window, so the visible rail moves with it.
bool ToolRail::event(QEvent* event)
{
    if (event->type() == QEvent::ParentChange)
        attach();
    return QWidget::event(event);
}

// A parent moved, resized or changed: the visible rail follows.
bool ToolRail::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
        place();
        break;
    case QEvent::ParentChange:
        QMetaObject::invokeMethod(this, [this]() { attach(); }, Qt::QueuedConnection);
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

// The rail's height or pinned width changed.
void ToolRail::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    place();
}

// The rail moved in its parent.
void ToolRail::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    place();
}

// Shows the visible rail with the rail.
void ToolRail::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (event->spontaneous())
        return;
    attach();
}

// Hides the visible rail with the rail and closes it at once.
void ToolRail::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    if (event->spontaneous() || !surface_)
        return;
    hoverTimer_->stop();
    surface_->hide();
    if (!pinned_ && open_) {
        open_ = false;
        surface_->setFixedWidth(Theme::instance().railWidth());
        surface_->setGraphicsEffect(nullptr);
    }
}

// The plain name of a tool.
QString ToolRail::toolName(ToolId id)
{
    switch (id) {
    case ToolId::Select: return tr("Select");
    case ToolId::Scale: return tr("Scale");
    case ToolId::Wall: return tr("Wall");
    case ToolId::Opening: return tr("Opening");
    case ToolId::Room: return tr("Room");
    case ToolId::Stair: return tr("Stair");
    case ToolId::Light: return tr("Light");
    case ToolId::Canopy: return tr("Canopy");
    case ToolId::LightStrip: return tr("Light strip");
    case ToolId::Deck: return tr("Deck");
    case ToolId::Railing: return tr("Railing");
    case ToolId::Dormer: return tr("Dormer");
    case ToolId::Site: return tr("Site");
    case ToolId::SlatScreen: return tr("Slat screen");
    case ToolId::Column: return tr("Column");
    case ToolId::Awning: return tr("Awning");
    case ToolId::Tower: return tr("Tower");
    case ToolId::BayWindow: return tr("Bay window");
    case ToolId::CornerWindow: return tr("Corner window");
    case ToolId::FloorVoid: return tr("Floor void");
    case ToolId::Shell: return tr("Shell");
    case ToolId::Furniture: return tr("Furniture");
    case ToolId::Detect: return tr("Detect");
    }
    return QString();
}

// The single key that picks a tool.
QString ToolRail::toolKey(ToolId id)
{
    switch (id) {
    case ToolId::Select: return QStringLiteral("V");
    case ToolId::Scale: return QStringLiteral("S");
    case ToolId::Wall: return QStringLiteral("W");
    case ToolId::Opening: return QStringLiteral("O");
    case ToolId::Room: return QStringLiteral("R");
    case ToolId::Stair: return QStringLiteral("T");
    case ToolId::Light: return QStringLiteral("L");
    case ToolId::Canopy: return QStringLiteral("C");
    case ToolId::LightStrip: return QStringLiteral("K");
    case ToolId::Deck: return QStringLiteral("B");
    case ToolId::Railing: return QStringLiteral("H");
    case ToolId::Dormer: return QStringLiteral("M");
    case ToolId::Site: return QStringLiteral("Y");
    case ToolId::SlatScreen: return QStringLiteral("J");
    case ToolId::Column: return QStringLiteral("U");
    case ToolId::Awning: return QStringLiteral("A");
    case ToolId::Tower: return QStringLiteral("N");
    case ToolId::BayWindow: return QStringLiteral("I");
    case ToolId::CornerWindow: return QStringLiteral("X");
    case ToolId::FloorVoid: return QStringLiteral("Q");
    case ToolId::Shell: return QStringLiteral("Z");
    case ToolId::Furniture: return QStringLiteral("P");
    case ToolId::Detect: return QStringLiteral("D");
    }
    return QString();
}

// The icon drawn for a tool, one of kIconNames.
std::string_view ToolRail::toolIcon(ToolId id)
{
    switch (id) {
    case ToolId::Select: return "select";
    case ToolId::Scale: return "scale";
    case ToolId::Wall: return "wall";
    case ToolId::Opening: return "opening";
    case ToolId::Room: return "room";
    case ToolId::Stair: return "stair";
    case ToolId::Light: return "light";
    case ToolId::Canopy: return "canopy";
    case ToolId::LightStrip: return "light-strip";
    case ToolId::Deck: return "deck";
    case ToolId::Railing: return "railing";
    case ToolId::Dormer: return "dormer";
    case ToolId::Site: return "site";
    case ToolId::SlatScreen: return "slat-screen";
    case ToolId::Column: return "column";
    case ToolId::Awning: return "awning";
    case ToolId::Tower: return "tower";
    case ToolId::BayWindow: return "bay-window";
    case ToolId::CornerWindow: return "corner-window";
    case ToolId::FloorVoid: return "floor-void";
    case ToolId::Shell: return "shell";
    case ToolId::Furniture: return "furniture";
    case ToolId::Detect: return "detect";
    }
    return "select";
}

}
