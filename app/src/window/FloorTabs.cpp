#include "FloorTabs.h"

#include "document/FloorFocus.h"
#include "theme/TabButton.h"
#include "theme/Theme.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>

#include <cmath>

namespace plynth::app {

namespace {

// A floor level as text in metres, with a minus sign below ground.
QString levelText(double level)
{
    return QObject::tr("%1 m").arg(std::abs(level) < 0.0005 ? 0.0 : level, 0, 'f', 2);
}

}

// Builds the row with the plus button at its end.
FloorTabs::FloorTabs(FloorFocus& focus, QWidget* parent) : QWidget(parent), focus_(focus)
{
    const Theme& t = Theme::instance();
    setFixedHeight(t.buildBarHeight());

    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(t.unit() * 3, t.unit() * 2, t.unit() * 3, 0);
    row_->setSpacing(0);
    add_ = makeTabButton(QStringLiteral("+"), tr("Add a floor above the top floor"), this,
                         t.unit() * 2, t.unit() * 3);
    add_->setCheckable(false);
    connect(add_, &QPushButton::clicked, this, &FloorTabs::addAboveRequested);
    row_->addWidget(add_);
    row_->addStretch(1);
}

// Replaces the tabs, keeping the plus button last. Each tab holds the floor name and its level.
void FloorTabs::setFloors(const QList<FloorTabInfo>& floors)
{
    const Theme& t = Theme::instance();
    for (QPushButton* tab : tabs_) {
        row_->removeWidget(tab);
        tab->deleteLater();
    }
    tabs_.clear();
    groundFloor_.clear();
    int at = 0;
    for (const FloorTabInfo& info : floors) {
        const QString id = info.id;
        const QString level = levelText(info.level);
        if (info.ground)
            groundFloor_ = id;
        const QString where = info.ground        ? tr("at ground level, %1").arg(level)
                              : info.belowGround ? tr("below ground, %1").arg(level)
                                                 : tr("%1 above ground").arg(level);
        QPushButton* tab = makeTabButton(QString(), QString(), this, 0, 0);
        tab->setProperty("floorId", id);
        tab->setChecked(id == shown_);
        tab->setToolTip(tr("Show floor %1 (%2), %3. Double click to rename it, right click for more").arg(info.name, id, where));
        if (info.belowGround)
            tab->setStyleSheet(tab->styleSheet() + QStringLiteral("QPushButton { border-bottom-style: dashed; }"));
        auto* inside = new QHBoxLayout(tab);
        inside->setContentsMargins(t.unit() * 4, t.unit() * 2, t.unit() * 4, t.unit() * 2 + 2);
        inside->setSpacing(t.unit() * 2);
        auto* name = new QLabel(info.name, tab);
        name->setObjectName(QStringLiteral("floorName"));
        name->setFont(t.uiFont(t.sizeNormal(), QFont::DemiBold));
        auto* height = new QLabel(level, tab);
        height->setObjectName(QStringLiteral("floorLevel"));
        height->setFont(t.monoFont(t.sizeSmall()));
        for (QLabel* label : {name, height}) {
            label->setTextFormat(Qt::PlainText);
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            inside->addWidget(label, 0, Qt::AlignVCenter);
        }
        tab->installEventFilter(this);
        connect(tab, &QPushButton::clicked, this, [this, id]() {
            focus_.setFloorId(id);
            setShown(focus_.floorId());
        });
        connect(tab, &QPushButton::toggled, this, [this, tab]() { styleTabText(tab); });
        row_->insertWidget(at++, tab);
        tabs_.append(tab);
        styleTabText(tab);
    }
}

// Colors the name of a tab bright when it is shown or under the mouse and muted otherwise. The level stays muted.
void FloorTabs::styleTabText(QPushButton* tab) const
{
    const Theme& t = Theme::instance();
    const bool bright = tab->isChecked() || tab->underMouse();
    if (auto* name = tab->findChild<QLabel*>(QStringLiteral("floorName")))
        name->setStyleSheet(QStringLiteral("color: %1;").arg((bright ? t.text() : t.muted()).name()));
    if (auto* level = tab->findChild<QLabel*>(QStringLiteral("floorLevel")))
        level->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
}

// Checks the tab of the floor in view.
void FloorTabs::setShown(const QString& floorId)
{
    shown_ = floorId;
    for (QPushButton* tab : tabs_)
        tab->setChecked(tab->property("floorId").toString() == floorId);
}

// Remembers which floors have a plan image.
void FloorTabs::setImageFloors(const QSet<QString>& floorIds)
{
    imageFloors_ = floorIds;
}

// Turns the controls that change the plan on or off.
void FloorTabs::setEditable(bool editable)
{
    editable_ = editable;
    add_->setEnabled(editable);
}

// Makes the menu of a tab. Each entry sends its request when it is picked.
QMenu* FloorTabs::makeMenu(const QString& floorId)
{
    auto* menu = new QMenu(this);
    menu->setToolTipsVisible(true);
    const bool hasImage = imageFloors_.contains(floorId);
    QAction* image = menu->addAction(hasImage ? tr("Replace plan image...") : tr("Set plan image..."));
    image->setToolTip(hasImage ? tr("Pick another plan image for this floor") : tr("Pick the plan image of this floor"));
    menu->addSeparator();
    QAction* rename = menu->addAction(tr("Rename..."));
    rename->setToolTip(tr("Give this floor another name"));
    const bool isGround = floorId == groundFloor_;
    QAction* ground = menu->addAction(tr("Ground floor"));
    ground->setCheckable(true);
    ground->setChecked(isGround);
    ground->setToolTip(isGround ? tr("This floor is at ground level. Floors under it are below ground")
                                : tr("Make this the floor at ground level. Floors under it go below ground"));
    QAction* below = menu->addAction(tr("Add floor below"));
    below->setToolTip(tr("Add an empty floor under this one"));
    menu->addSeparator();
    QAction* remove = menu->addAction(tr("Remove floor..."));
    remove->setToolTip(tr("Remove this floor with everything on it"));
    for (QAction* action : {image, rename, ground, below, remove})
        action->setEnabled(editable_);
    ground->setEnabled(editable_ && !isGround);
    remove->setEnabled(editable_ && tabs_.size() > 1);
    if (tabs_.size() <= 1)
        remove->setToolTip(tr("The only floor cannot be removed"));
    // Queued, so the menu has closed before a file dialog or a question opens.
    connect(image, &QAction::triggered, this, [this, floorId]() { emit planImageRequested(floorId); }, Qt::QueuedConnection);
    connect(rename, &QAction::triggered, this, [this, floorId]() { emit renameRequested(floorId); }, Qt::QueuedConnection);
    connect(ground, &QAction::triggered, this, [this, floorId]() { emit groundFloorRequested(floorId); }, Qt::QueuedConnection);
    connect(below, &QAction::triggered, this, [this, floorId]() { emit addBelowRequested(floorId); }, Qt::QueuedConnection);
    connect(remove, &QAction::triggered, this, [this, floorId]() { emit removeRequested(floorId); }, Qt::QueuedConnection);
    return menu;
}

// Opens the menu of a tab and waits until it closes.
void FloorTabs::showMenu(const QString& floorId, const QPoint& global)
{
    QMenu* menu = makeMenu(floorId);
    menu->exec(global);
    menu->deleteLater();
}

// Opens the menu above the tab of the floor and returns at once.
QMenu* FloorTabs::popupMenuForCheck(const QString& floorId)
{
    for (QPushButton* tab : std::as_const(tabs_)) {
        if (tab->property("floorId").toString() != floorId)
            continue;
        QMenu* menu = makeMenu(floorId);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->popup(tab->mapToGlobal(QPoint(tab->width() / 2, -menu->sizeHint().height())));
        checkMenu_ = menu;
        return menu;
    }
    return nullptr;
}

// Handles the right click and the double click on a tab.
bool FloorTabs::eventFilter(QObject* watched, QEvent* event)
{
    auto* tab = qobject_cast<QPushButton*>(watched);
    if (tab != nullptr && tabs_.contains(tab)) {
        if (event->type() == QEvent::ContextMenu) {
            showMenu(tab->property("floorId").toString(), static_cast<QContextMenuEvent*>(event)->globalPos());
            return true;
        }
        if (event->type() == QEvent::Enter || event->type() == QEvent::Leave)
            styleTabText(tab);
        if (event->type() == QEvent::MouseButtonDblClick) {
            if (editable_)
                emit renameRequested(tab->property("floorId").toString());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// Draws the bar background and the line along its top edge.
void FloorTabs::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.fillRect(rect(), t.panel());
    p.fillRect(QRect(0, 0, width(), 1), t.line());
}

}
