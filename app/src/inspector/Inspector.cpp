#include "Inspector.h"

#include "panels/PropertiesPanel.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/SegmentedTabs.h"

#include <QHBoxLayout>
#include <QPainter>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOption>
#include <QToolButton>
#include <QVBoxLayout>

namespace plynth::app {

// Builds the grip, the tabs and the properties under them.
Inspector::Inspector(PropertiesPanel* properties, QWidget* parent) : QWidget(parent), properties_(properties)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(1, 0, 0, 0);
    row->setSpacing(0);

    grip_ = new QToolButton(this);
    Theme::setRole(grip_, Role::IconButton);
    grip_->setIcon(icon("chevron-right"));
    grip_->setFixedWidth(t.inspectorGrip());
    grip_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    grip_->setToolTip(tr("Open the inspector (Ctrl+Shift+P)"));
    grip_->hide();
    connect(grip_, &QToolButton::clicked, this, [this]() {
        setOpen(true);
    });
    row->addWidget(grip_);

    content_ = new QWidget(this);
    auto* column = new QVBoxLayout(content_);
    column->setContentsMargins(0, t.gapTight(), 0, 0);
    column->setSpacing(t.gapTight());
    stack_ = new QStackedWidget(content_);
    tabsPage_ = new QWidget(stack_);
    auto* tabsColumn = new QVBoxLayout(tabsPage_);
    tabsColumn->setContentsMargins(0, 0, 0, 0);
    tabsColumn->setSpacing(t.gapTight());
    tabs_ = new SegmentedTabs(tabsPage_);
    tabs_->addTab(tr("Selection"));
    tabs_->addTab(tr("Project"));
    tabs_->addTab(tr("Floor"));
    auto* tabsRow = new QHBoxLayout;
    tabsRow->setContentsMargins(t.gapTight(), 0, t.gapTight(), 0);
    tabsRow->addWidget(tabs_);
    tabsColumn->addLayout(tabsRow);
    if (properties_) {
        properties_->setParent(tabsPage_);
        tabsColumn->addWidget(properties_, 1);
    }
    stack_->addWidget(tabsPage_);
    column->addWidget(stack_, 1);
    row->addWidget(content_, 1);

    connect(tabs_, &SegmentedTabs::currentChanged, this, [this](int index) {
        tab_ = static_cast<Tab>(index);
        emit tabChanged(tab_);
    });
    setMinimumWidth(t.inspectorMinWidth());
    setMaximumWidth(t.inspectorMaxWidth());
}

// Switches to a tab.
void Inspector::setTab(Tab tab)
{
    tabs_->setCurrent(static_cast<int>(tab));
}

// Shows the content at its width limits, or only the grip at the grip's width.
void Inspector::setOpen(bool open)
{
    const Theme& t = Theme::instance();
    const bool changed = open != open_;
    open_ = open;
    content_->setVisible(open);
    grip_->setVisible(!open);
    if (open) {
        setMinimumWidth(t.inspectorMinWidth());
        setMaximumWidth(t.inspectorMaxWidth());
    } else {
        setFixedWidth(t.inspectorGrip() + 1);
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

// Says the new width while the inspector is open.
void Inspector::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (open_ && event->size().width() != event->oldSize().width())
        emit widthChanged(event->size().width());
}

}
