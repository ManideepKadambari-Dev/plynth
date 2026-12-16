#include "FloorTabs.h"

#include "document/FloorFocus.h"
#include "theme/Icons.h"
#include "theme/Theme.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QMenu>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStylePainter>

#include <algorithm>
#include <cmath>

namespace plynth::app {

namespace {

// A floor tab that asks for the width of its whole name even while the name is cut short, so cutting the text
// never makes the strip give the tab less room. The width is worked out when asked, after the style is applied.
// Its eye button sits inside the tab at the right end, and the text is drawn in the room left of it.
class FloorTabButton : public QPushButton {
public:
    using QPushButton::QPushButton;

    // Puts the eye button inside the tab.
    void setEye(QPushButton* eye, int space)
    {
        eye_ = eye;
        eyeSpace_ = space;
        eye_->setParent(this);
        eye_->show();
    }

    // Remembers the whole text, so the width asked for stays the same while the shown text is cut short.
    void keepFullText(const QString& full)
    {
        full_ = full;
        updateGeometry();
    }

    // The room the text may take at the tab's present width.
    int textRoom() const { return std::max(0, width() - extraWidth() - eyeSpace_); }

    // The width of everything but the text: the style's padding and border.
    int extraWidth() const
    {
        ensurePolished();
        return QPushButton::sizeHint().width() - fontMetrics().horizontalAdvance(text());
    }

    QSize sizeHint() const override
    {
        QSize size = QPushButton::sizeHint();
        if (!full_.isEmpty())
            size.setWidth(extraWidth() + fontMetrics().horizontalAdvance(full_) + eyeSpace_);
        return size;
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QPushButton::resizeEvent(event);
        if (eye_ != nullptr)
            eye_->move(width() - eye_->width() - Theme::instance().gapTight(), (height() - eye_->height()) / 2);
    }

    void paintEvent(QPaintEvent*) override
    {
        QStylePainter p(this);
        QStyleOptionButton option;
        initStyleOption(&option);
        p.drawControl(QStyle::CE_PushButtonBevel, option);
        // The style cuts a text that fills its room to the pixel, so it gets a few pixels more than the text needs.
        const int slack = Theme::instance().gapTight();
        option.rect.adjust(-slack, 0, slack - eyeSpace_, 0);
        p.drawControl(QStyle::CE_PushButtonLabel, option);
    }

private:
    QPushButton* eye_ = nullptr;
    int eyeSpace_ = 0;
    QString full_;
};

// A floor level as text in metres, with a minus sign below ground.
QString levelText(double level)
{
    return QObject::tr("%1 m").arg(std::abs(level) < 0.0005 ? 0.0 : level, 0, 'f', 2);
}


// Draws a small eye in the colour given, with a slash through it when crossed.
QIcon eyeIcon(const QColor& color, bool crossed, int side)
{
    QPixmap pixmap(side * 2, side * 2);
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal w = side;  // logical pixels
    const qreal mid = w / 2;
    QPen pen(color, std::max<qreal>(1.2, w / 12));
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    QPainterPath lid;
    lid.moveTo(w * 0.1, mid);
    lid.quadTo(mid, w * 0.12, w * 0.9, mid);
    lid.quadTo(mid, w * 0.88, w * 0.1, mid);
    p.drawPath(lid);
    p.setBrush(color);
    p.drawEllipse(QPointF(mid, mid), w * 0.12, w * 0.12);
    if (crossed)
        p.drawLine(QPointF(w * 0.2, w * 0.82), QPointF(w * 0.8, w * 0.18));
    return QIcon(pixmap);
}

}

// Builds the row with the plus button at its end.
FloorTabs::FloorTabs(FloorFocus& focus, QWidget* parent) : QWidget(parent), focus_(focus)
{
    const Theme& t = Theme::instance();
    setFixedHeight(t.floorTabsHeight());
    // The strip never asks its parent for width, so many floors cannot widen the window.
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(t.gap(), 0, t.gap(), 0);
    row_->setSpacing(t.unit());
    add_ = new QPushButton(this);
    Theme::setRole(add_, Role::IconButton);
    add_->setIcon(icon("plus"));
    add_->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    add_->setFixedSize(t.controlHeight(), t.controlHeight());
    add_->setFocusPolicy(Qt::NoFocus);
    add_->setToolTip(tr("Add a floor above the top floor"));
    add_->setAccessibleName(tr("Add a floor"));
    connect(add_, &QPushButton::clicked, this, &FloorTabs::addAboveRequested);
    row_->addWidget(add_, 0, Qt::AlignVCenter);
    row_->addStretch(1);
}

// Replaces the tabs, keeping the plus button last. Each tab shows the floor name and its level as plain button text.
void FloorTabs::setFloors(const QList<FloorTabInfo>& floors)
{
    const Theme& t = Theme::instance();
    for (QPushButton* tab : tabs_) {
        row_->removeWidget(tab);
        tab->deleteLater();
    }
    tabs_.clear();
    eyes_.clear();
    QSet<QString> known;
    for (const FloorTabInfo& info : floors)
        known.insert(info.id);
    const qsizetype before = hidden_.size();
    hidden_.intersect(known);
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
        const QString full = info.name + QStringLiteral("  ") + level;
        auto* tab = new FloorTabButton(full, this);
        Theme::setRole(tab, info.belowGround ? Role::PillTabBelow : Role::PillTab);
        auto* eye = new QPushButton(tab);
        Theme::setRole(eye, Role::IconButton);
        eye->setFocusPolicy(Qt::NoFocus);
        eye->setProperty("floorId", id);
        const int eyeSide = t.iconSize() + t.gapTight() * 2;
        eye->setFixedSize(eyeSide, eyeSide);
        eye->setIconSize(QSize(t.iconSize(), t.iconSize()));
        connect(eye, &QPushButton::clicked, this, [this, id]() {
            setFloorHidden(id, !hidden_.contains(id));
        });
        tab->setEye(eye, eyeSide + t.gapTight() * 2);
        tab->keepFullText(full);
        tab->setCheckable(true);
        tab->setFocusPolicy(Qt::NoFocus);
        tab->setMinimumWidth(t.controlHeight() * 2);
        tab->setProperty("floorId", id);
        tab->setProperty("fullText", full);
        tab->setChecked(id == shown_);
        tab->setToolTip(tr("Show floor %1 (%2), %3. Double click to rename it, right click for more").arg(info.name, id, where));
        tab->installEventFilter(this);
        connect(tab, &QPushButton::clicked, this, [this, id]() {
            focus_.setFloorId(id);
            setShown(focus_.floorId());
        });
        row_->insertWidget(at++, tab, 0, Qt::AlignVCenter);
        tabs_.append(tab);

        eyes_.append(eye);
        row_->insertSpacing(at++, t.gapTight());
    }
    updateEyes();
    if (hidden_.size() != before)
        emit hiddenFloorsChanged();
}

// Sets the look and tooltip of each eye button from the hidden floors.
void FloorTabs::updateEyes()
{
    const Theme& t = Theme::instance();
    const int side = t.iconSize();
    for (QPushButton* eye : std::as_const(eyes_)) {
        const QString id = eye->property("floorId").toString();
        const bool hidden = hidden_.contains(id);
        eye->setIcon(eyeIcon(hidden ? t.muted() : t.text(), hidden, side));
        const bool lastShown = !hidden && hidden_.size() + 1 >= eyes_.size();
        eye->setEnabled(!lastShown);
        eye->setToolTip(hidden ? tr("Floor %1 is hidden in the 3D view. Click to show it").arg(id)
                        : lastShown ? tr("The only floor shown in the 3D view cannot be hidden")
                                    : tr("Floor %1 is shown in the 3D view. Click to hide it").arg(id));
    }
}

// The ids of the hidden floors, in tab order.
QStringList FloorTabs::hiddenFloors() const
{
    QStringList list;
    for (QPushButton* eye : eyes_) {
        const QString id = eye->property("floorId").toString();
        if (hidden_.contains(id))
            list.append(id);
    }
    return list;
}

// Hides or shows one floor in the 3D view. The last shown floor stays.
void FloorTabs::setFloorHidden(const QString& floorId, bool hidden)
{
    const bool known = std::any_of(eyes_.begin(), eyes_.end(),
                                   [&](QPushButton* eye) { return eye->property("floorId").toString() == floorId; });
    if (!known || hidden_.contains(floorId) == hidden)
        return;
    if (hidden && hidden_.size() + 1 >= eyes_.size())
        return;
    if (hidden)
        hidden_.insert(floorId);
    else
        hidden_.remove(floorId);
    updateEyes();
    emit hiddenFloorsChanged();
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
    QAction* copy = menu->addAction(tr("Copy floor above..."));
    copy->setToolTip(tr("Add copies of this floor right above it, with the same walls, rooms, openings, furniture and stairs"));
    menu->addSeparator();
    QAction* remove = menu->addAction(tr("Remove floor..."));
    remove->setToolTip(tr("Remove this floor with everything on it"));
    for (QAction* action : {image, rename, ground, below, copy, remove})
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
    connect(copy, &QAction::triggered, this, [this, floorId]() { emit copyRequested(floorId); }, Qt::QueuedConnection);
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

// Cuts the text of a tab with dots to the width the strip gave it.
void FloorTabs::elideTab(QPushButton* tab)
{
    const QString full = tab->property("fullText").toString();
    const int room = static_cast<FloorTabButton*>(tab)->textRoom();
    // The style's padding is measured to the pixel, so a name that misses by a pixel or two still shows whole.
    const int needed = tab->fontMetrics().horizontalAdvance(full);
    const QString shown = needed <= room + 2 ? full : tab->fontMetrics().elidedText(full, Qt::ElideRight, room);
    if (tab->text() != shown)
        tab->setText(shown);
}

// Handles the right click and the double click on a tab.
bool FloorTabs::eventFilter(QObject* watched, QEvent* event)
{
    auto* tab = qobject_cast<QPushButton*>(watched);
    if (tab != nullptr && tabs_.contains(tab)) {
        if (event->type() == QEvent::Resize)
            elideTab(tab);
        if (event->type() == QEvent::ContextMenu) {
            showMenu(tab->property("floorId").toString(), static_cast<QContextMenuEvent*>(event)->globalPos());
            return true;
        }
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
    p.fillRect(QRect(0, 0, width(), 1), t.divider());
}

}
