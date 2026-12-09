#include "Inspector.h"

#include "panels/PropertiesPanel.h"
#include "theme/Icons.h"
#include "theme/PaneFit.h"
#include "theme/Theme.h"
#include "widgets/Motion.h"
#include "widgets/SegmentedTabs.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QPainter>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOption>
#include <QToolButton>
#include <QTransform>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

namespace {

// The chevron of the edge grip, pointing left to say the inspector opens that way.
QIcon openIcon(qreal ratio)
{
    const Theme& t = Theme::instance();
    QIcon result;
    const auto add = [&](const QColor& colour, QIcon::Mode mode) {
        QPixmap pixmap = iconPixmap("chevron-right", t.iconSizeSmall(), colour, ratio).transformed(QTransform().rotate(180));
        pixmap.setDevicePixelRatio(ratio);
        result.addPixmap(pixmap, mode);
    };
    add(t.muted(), QIcon::Normal);
    add(t.text(), QIcon::Active);
    add(t.disabled(), QIcon::Disabled);
    return result;
}

}

// Builds the grip, the tab row with its hide button and the properties under them.
Inspector::Inspector(PropertiesPanel* properties, QWidget* parent) : QWidget(parent), properties_(properties)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    setAttribute(Qt::WA_StyledBackground);
    openWidth_ = t.inspectorWidth();
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(1, 0, 0, 0);
    row->setSpacing(0);

    grip_ = new QToolButton(this);
    Theme::setRole(grip_, Role::IconButton);
    grip_->setIcon(openIcon(devicePixelRatioF()));
    grip_->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    grip_->setFixedWidth(t.inspectorGrip());
    grip_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    grip_->setCursor(Qt::PointingHandCursor);
    grip_->setToolTip(tr("Open the inspector (Ctrl+Shift+P)"));
    grip_->setAccessibleName(tr("Open the inspector"));
    grip_->hide();
    connect(grip_, &QToolButton::clicked, this, [this]() { setOpen(true); });
    row->addWidget(grip_);

    content_ = new QWidget(this);
    auto* column = new QVBoxLayout(content_);
    column->setContentsMargins(0, t.gapTight(), 0, 0);
    column->setSpacing(t.gapTight());

    auto* head = new QHBoxLayout;
    head->setContentsMargins(t.panelPadding(), 0, t.gapTight(), 0);
    head->setSpacing(t.gapTight());
    tabs_ = new SegmentedTabs(content_);
    tabs_->addTab(tr("Selection"));
    tabs_->addTab(tr("Project"));
    tabs_->addTab(tr("Floor"));
    tabs_->setTabToolTip(0, tr("What is selected on the plan, or the tool in use"));
    tabs_->setTabToolTip(1, tr("Settings of the whole project: scale, grid, export, sun, look, roofs and materials"));
    tabs_->setTabToolTip(2, tr("Settings of the shown floor: name, level, heights and plan image"));
    head->addWidget(tabs_, 1);
    hide_ = new QToolButton(content_);
    Theme::setRole(hide_, Role::IconButton);
    hide_->setIcon(icon("chevron-right"));
    hide_->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    hide_->setFixedSize(t.controlHeight(), t.controlHeight());
    hide_->setToolTip(tr("Hide the inspector (Ctrl+Shift+P)"));
    hide_->setAccessibleName(tr("Hide the inspector"));
    connect(hide_, &QToolButton::clicked, this, [this]() { setOpen(false); });
    head->addWidget(hide_, 0, Qt::AlignVCenter);
    column->addLayout(head);

    auto* rule = new QWidget(content_);
    Theme::setRole(rule, Role::Divider);
    rule->setAttribute(Qt::WA_StyledBackground);
    rule->setFixedHeight(1);
    column->addWidget(rule);

    stack_ = new QStackedWidget(content_);
    tabsPage_ = new QWidget(stack_);
    auto* tabsColumn = new QVBoxLayout(tabsPage_);
    tabsColumn->setContentsMargins(0, 0, 0, 0);
    tabsColumn->setSpacing(0);
    if (properties_) {
        properties_->setParent(tabsPage_);
        tabsColumn->addWidget(properties_, 1);
    }
    stack_->addWidget(tabsPage_);
    column->addWidget(stack_, 1);
    row->addWidget(content_, 1);

    connect(tabs_, &SegmentedTabs::currentChanged, this, [this](int index) {
        tab_ = static_cast<Tab>(index);
        if (properties_)
            properties_->setView(static_cast<PropertiesPanel::View>(index));
        emit tabChanged(tab_);
    });
    if (properties_) {
        // The panel turns to the Selection view by itself when something is picked on the plan.
        connect(properties_, &PropertiesPanel::viewChanged, this,
                [this](PropertiesPanel::View view) { tabs_->setCurrent(static_cast<int>(view)); });
        tabs_->setCurrent(static_cast<int>(properties_->view()));
    }
    applyLimits();
}

// Switches to a tab.
void Inspector::setTab(Tab tab)
{
    tabs_->setCurrent(static_cast<int>(tab));
}

// The narrowest the open inspector may be.
int Inspector::minimumOpenWidth() const
{
    return Theme::instance().inspectorMinWidth();
}

// The widest the open inspector may be: the theme's limit, and never more than its share of the screen, so a
// maximised window is never pushed off the screen.
int Inspector::maximumOpenWidth() const
{
    return std::max(minimumOpenWidth(), std::min(Theme::instance().inspectorMaxWidth(), paneWidthLimit(this)));
}

// Keeps a width for the next time the inspector opens, inside its limits.
void Inspector::setOpenWidth(int width)
{
    openWidth_ = std::clamp(width > 0 ? width : Theme::instance().inspectorWidth(), minimumOpenWidth(), maximumOpenWidth());
}

// Gives the open inspector its drag range, or the folded one the grip's width.
void Inspector::applyLimits()
{
    if (sliding_)
        return;
    if (open_) {
        setMinimumWidth(minimumOpenWidth());
        setMaximumWidth(maximumOpenWidth());
    } else {
        setFixedWidth(Theme::instance().inspectorGrip() + 1);
        motion::fitInSplitter(this, Theme::instance().inspectorGrip() + 1);
    }
}

// Slides the inspector open to its width, or folded to the grip. With animations off it changes at once.
void Inspector::setOpen(bool open)
{
    if (open == open_ && !sliding_)
        return;
    const Theme& t = Theme::instance();
    const bool changed = open != open_;
    if (!open && open_ && width() > t.inspectorGrip() + 1)
        openWidth_ = std::clamp(width(), minimumOpenWidth(), maximumOpenWidth());
    open_ = open;
    sliding_ = true;
    if (open) {
        grip_->hide();
        content_->hide();
        setMinimumWidth(0);
        setMaximumWidth(QWIDGETSIZE_MAX);
        motion::slideWidth(this, std::clamp(openWidth_, minimumOpenWidth(), maximumOpenWidth()), [this]() {
            sliding_ = false;
            applyLimits();
            motion::fadeIn(content_);
        });
    } else {
        content_->hide();
        motion::slideWidth(this, t.inspectorGrip() + 1, [this]() {
            sliding_ = false;
            applyLimits();
            grip_->show();
        });
    }
    if (changed)
        emit openChanged(open);
}

// Puts a page's details in place of the tabs, or the tabs back for null.
void Inspector::showPageDetails(QWidget* details)
{
    if (details_ && details_ != details) {
        stack_->removeWidget(details_);
        details_ = nullptr;
    }
    tabs_->setVisible(details == nullptr);
    if (!details) {
        stack_->setCurrentWidget(tabsPage_);
        return;
    }
    if (stack_->indexOf(details) < 0)
        stack_->addWidget(details);
    details_ = details;
    stack_->setCurrentWidget(details);
}

// Draws the fill and the hairline on the left edge.
void Inspector::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter p(this);
    QStyleOption option;
    option.initFrom(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &p, this);
    p.fillRect(QRect(0, 0, 1, height()), Theme::instance().divider());
}

// Says the new width while the inspector is open and the user drags it.
void Inspector::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (open_ && !sliding_ && event->size().width() != event->oldSize().width()) {
        openWidth_ = event->size().width();
        emit widthChanged(event->size().width());
    }
}

// Takes the limits of the screen the window is on, which is only known once it shows.
void Inspector::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    applyLimits();
}

}
