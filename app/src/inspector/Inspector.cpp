#include "Inspector.h"

#include "panels/PropertiesPanel.h"
#include "theme/PaneFit.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/Motion.h"
#include "widgets/SideTabs.h"

#include <QHBoxLayout>
#include <QPainter>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOption>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

// Builds the pages on the left and the strip of tabs on the right.
Inspector::Inspector(PropertiesPanel* properties, QWidget* parent) : QWidget(parent), properties_(properties)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    setAttribute(Qt::WA_StyledBackground);
    openWidth_ = t.inspectorWidth();
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(1, 0, 0, 0);
    row->setSpacing(0);

    content_ = new QWidget(this);
    auto* column = new QVBoxLayout(content_);
    column->setContentsMargins(0, t.gapTight(), 0, 0);
    column->setSpacing(0);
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

    tabs_ = new SideTabs(this);
    tabs_->addTab(tr("Selection"), tr("What is selected on the plan, or the tool in use"));
    tabs_->addTab(tr("Project"), tr("Settings of the whole project: scale, grid, export, sun, look, roofs and materials"));
    tabs_->addTab(tr("Floor"), tr("Settings of the shown floor: name, level, heights and plan image"));
    tabs_->addTab(tr("Terminal"), tr("Your shell in the project folder (Ctrl+`)"));
    tabs_->setAccessibleName(tr("Inspector tabs"));
    row->addWidget(tabs_);
    connect(tabs_, &SideTabs::tabClicked, this, &Inspector::onTabClicked);

    if (properties_) {
        // The panel turns to the Selection view by itself when something is picked on the plan. The terminal
        // keeps the panel while it is the open tab.
        connect(properties_, &PropertiesPanel::viewChanged, this, [this](PropertiesPanel::View view) {
            if (tab_ != Tab::Terminal)
                setTab(static_cast<Tab>(view));
        });
        tab_ = static_cast<Tab>(properties_->view());
    }
    tabs_->setCurrent(static_cast<int>(tab_));
    applyLimits();
}

// A click on a tab opens the inspector on it; a click on the tab that is open folds the inspector.
void Inspector::onTabClicked(int index)
{
    const Tab tab = static_cast<Tab>(index);
    if (open_ && tab_ == tab) {
        setOpen(false);
        return;
    }
    openTab(tab);
}

// Shows a tab and opens the inspector when it is folded.
void Inspector::openTab(Tab tab)
{
    setTab(tab);
    if (!open_)
        setOpen(true);
}

// Switches to a tab. The strip marks it only while the inspector is open.
void Inspector::setTab(Tab tab)
{
    const bool changed = tab != tab_;
    tab_ = tab;
    if (tab != Tab::Terminal && properties_)
        properties_->setView(static_cast<PropertiesPanel::View>(tab));
    tabs_->setCurrent(open_ ? static_cast<int>(tab_) : -1);
    showStackPage();
    if (changed && open_ && !sliding_) {
        fitting_ = true;
        applyLimits();
        fitting_ = false;
    }
    if (changed)
        emit tabChanged(tab_);
}

// Puts the terminal's page on the Terminal tab.
void Inspector::setTerminalPage(QWidget* page)
{
    if (terminalPage_) {
        stack_->removeWidget(terminalPage_);
        terminalPage_ = nullptr;
    }
    terminalPage_ = page ? page : new EmptyState("terminal", tr("The terminal is not available in this window."), stack_);
    if (page)
        page->setParent(stack_);
    stack_->addWidget(terminalPage_);
    showStackPage();
}

// Shows the page of the open tab: the details of the Export page in place of Selection, the terminal, or the panel.
void Inspector::showStackPage()
{
    if (tab_ == Tab::Terminal && terminalPage_)
        stack_->setCurrentWidget(terminalPage_);
    else if (tab_ == Tab::Selection && details_)
        stack_->setCurrentWidget(details_);
    else
        stack_->setCurrentWidget(tabsPage_);
}

// The width of the folded inspector: the strip and the hairline.
int Inspector::foldedWidth() const
{
    return Theme::instance().sideTabWidth() + 1;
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
    const Theme& t = Theme::instance();
    const int limit = tab_ == Tab::Terminal ? std::max(t.inspectorMaxWidth(), t.inspectorTerminalWidth()) : t.inspectorMaxWidth();
    return std::max(minimumOpenWidth(), std::min(limit, paneWidthLimit(this)));
}

// The width the inspector opens at: on the Terminal tab the terminal's, otherwise the user's, else the wide one on a
// window wider than the theme's wide screen, else the normal one.
int Inspector::openWidth() const
{
    const Theme& t = Theme::instance();
    if (tab_ == Tab::Terminal)
        return std::clamp(terminalWidth_ > 0 ? terminalWidth_ : t.inspectorTerminalWidth(), minimumOpenWidth(), maximumOpenWidth());
    int width = openWidth_;
    if (!chosen_)
        width = window()->width() > t.wideScreenWidth() ? t.inspectorWideWidth() : t.inspectorWidth();
    return std::clamp(width, minimumOpenWidth(), maximumOpenWidth());
}

// Keeps a width for the next time the inspector opens, inside its limits. 0 goes back to the default.
void Inspector::setOpenWidth(int width)
{
    chosen_ = width > 0;
    openWidth_ = chosen_ ? std::clamp(width, minimumOpenWidth(), maximumOpenWidth()) : Theme::instance().inspectorWidth();
}

// Takes the width on screen as the user's choice.
void Inspector::markWidthChosen()
{
    if (tab_ == Tab::Terminal) {
        if (open_ && !sliding_)
            terminalWidth_ = std::clamp(width(), minimumOpenWidth(), maximumOpenWidth());
        terminalChosen_ = true;
        return;
    }
    if (open_ && !sliding_)
        openWidth_ = std::clamp(width(), minimumOpenWidth(), maximumOpenWidth());
    chosen_ = true;
}

// Gives the open inspector its drag range, or the folded one the strip's width.
void Inspector::applyLimits()
{
    if (sliding_)
        return;
    if (open_) {
        setMinimumWidth(minimumOpenWidth());
        setMaximumWidth(maximumOpenWidth());
    } else {
        setFixedWidth(foldedWidth());
        motion::fitInSplitter(this, foldedWidth());
    }
}

// Slides the inspector open to its width, or folded to the strip. With animations off it changes at once.
void Inspector::setOpen(bool open)
{
    if (open == open_ && !sliding_)
        return;
    const bool changed = open != open_;
    if (!open && open_ && chosen_ && tab_ != Tab::Terminal && width() > foldedWidth())
        openWidth_ = std::clamp(width(), minimumOpenWidth(), maximumOpenWidth());
    open_ = open;
    sliding_ = true;
    tabs_->setCurrent(open ? static_cast<int>(tab_) : -1);
    if (open) {
        content_->hide();
        setMinimumWidth(0);
        setMaximumWidth(QWIDGETSIZE_MAX);
        motion::slideWidth(this, openWidth(), [this]() {
            sliding_ = false;
            applyLimits();
            motion::fadeIn(content_);
        });
    } else {
        content_->hide();
        motion::slideWidth(this, foldedWidth(), [this]() {
            sliding_ = false;
            applyLimits();
        });
    }
    if (changed)
        emit openChanged(open);
}

// Puts a page's details in place of the Selection page, or the Selection page back for null.
void Inspector::showPageDetails(QWidget* details)
{
    if (details_ && details_ != details) {
        stack_->removeWidget(details_);
        details_ = nullptr;
    }
    if (details) {
        if (stack_->indexOf(details) < 0)
            stack_->addWidget(details);
        details_ = details;
    }
    showStackPage();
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
    if (!open_ || sliding_ || fitting_ || event->size().width() == event->oldSize().width())
        return;
    if (tab_ == Tab::Terminal) {
        if (terminalChosen_)
            terminalWidth_ = event->size().width();
    } else if (chosen_) {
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
