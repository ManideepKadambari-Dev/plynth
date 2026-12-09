#include "BottomPanel.h"

#include "BuildLogView.h"
#include "building/BuildPanel.h"
#include "terminal/TerminalDock.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/SegmentedTabs.h"

#include <plynth/core/Settings.h>

#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOption>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace plynth::app {

// Builds the tab row with its close button and one page for each tab. It starts closed.
BottomPanel::BottomPanel(TerminalDock* terminal, BuildPanel* problems, QWidget* parent)
    : QWidget(parent), terminal_(terminal), problems_(problems)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    setAttribute(Qt::WA_StyledBackground);
    setMinimumHeight(t.bottomPanelMinHeight());
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 1, 0, 0);
    column->setSpacing(0);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(t.gapTight(), t.unit(), t.gapTight(), t.unit());
    header->setSpacing(t.gapTight());
    tabs_ = new SegmentedTabs(this);
    tabs_->addTab(tr("Terminal"));
    tabs_->addTab(tr("Problems"));
    tabs_->addTab(tr("Build log"));
    tabs_->setTabToolTip(0, tr("Terminal: your shell in the project folder (Ctrl+`)"));
    tabs_->setTabToolTip(1, tr("Problems of the last build and the last check (Ctrl+Shift+B)"));
    tabs_->setTabToolTip(2, tr("Build log: what Blender wrote during the last build"));
    header->addWidget(tabs_);
    header->addStretch(1);
    close_ = new QToolButton(this);
    Theme::setRole(close_, Role::IconButton);
    close_->setIcon(icon("close"));
    close_->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    close_->setToolTip(tr("Close the panel. The terminal keeps running"));
    close_->setAccessibleName(tr("Close the panel"));
    connect(close_, &QToolButton::clicked, this, &BottomPanel::close);
    header->addWidget(close_);
    column->addLayout(header);

    // The pages sit on the ground colour, a step darker than the tab row.
    stack_ = new QStackedWidget(this);
    stack_->setAutoFillBackground(true);
    if (terminal_) {
        stack_->addWidget(terminal_->page());
        returnFocus_ = terminal_->area();
        connect(terminal_, &TerminalDock::showRequested, this, [this]() { open(Tab::Terminal); });
        connect(terminal_, &TerminalDock::hideRequested, this, [this]() {
            if (tab_ == Tab::Terminal)
                close();
        });
    } else {
        stack_->addWidget(new EmptyState("terminal", tr("The terminal is not available in this window."), stack_));
    }
    if (problems_) {
        stack_->addWidget(problems_);
        connect(problems_, &BuildPanel::resultsChanged, this, &BottomPanel::updateBadge);
        connect(problems_, &BuildPanel::buildRequested, this, &BottomPanel::buildRequested);
    } else {
        stack_->addWidget(new EmptyState("problems", tr("No build yet. Build to see its problems here."), stack_));
    }
    log_ = new BuildLogView(stack_);
    connect(log_, &BuildLogView::buildRequested, this, &BottomPanel::buildRequested);
    stack_->addWidget(log_);
    column->addWidget(stack_, 1);

    // Tab goes through the tabs, the close button and then the page.
    if (problems_)
        setTabOrder(close_, problems_);
    connect(tabs_, &SegmentedTabs::currentChanged, this, [this](int index) {
        if (!settingTab_)
            showTab(static_cast<Tab>(index));
    });
    hide();
}

// Shows the panel on a tab.
void BottomPanel::open(Tab tab)
{
    showTab(tab);
    if (open_)
        return;
    open_ = true;
    show();
    emit openChanged(true);
}

// Closes the panel when it shows this tab, else opens it on the tab and gives the tab the keyboard.
void BottomPanel::toggle(Tab tab)
{
    if (open_ && tab_ == tab) {
        close();
        return;
    }
    open(tab);
    focusPage();
}

// Hides the panel and gives the keyboard back to the plan when the panel had it. The terminal's shell keeps
// running.
void BottomPanel::close()
{
    if (!open_)
        return;
    const QWidget* focused = QApplication::focusWidget();
    const bool hadFocus = focused != nullptr && (focused == this || isAncestorOf(focused));
    open_ = false;
    hide();
    if (hadFocus)
        focusPlan();
    emit openChanged(false);
}

// Keeps the count and shows it on the Problems tab.
void BottomPanel::setProblemCount(int count)
{
    problemCount_ = count;
    updateBadge();
}

// Loads a log file into the Build log tab. A file that cannot be read leaves the tab as it is.
void BottomPanel::setLogFile(const QString& file)
{
    log_->setLogFile(file);
}

// Adds one line at the end of the Build log tab.
void BottomPanel::appendLogLine(const QString& line)
{
    log_->appendLine(line);
}

// Empties the Build log tab.
void BottomPanel::clearLog()
{
    log_->clear();
}

// Shows the running build's step, count and percent at the foot of the Build log tab.
void BottomPanel::showBuildProgress(const QString& step, int index, int count, int percent)
{
    log_->showProgress(step, index, count, percent);
}

// Shows Cancel beside the build's progress; an empty function hides it.
void BottomPanel::setBuildCancel(std::function<void()> cancel)
{
    log_->setCancel(std::move(cancel));
}

// Takes the build's progress away when the build is over.
void BottomPanel::endBuildProgress()
{
    log_->endProgress();
}

// Remembers the widget that gets the keyboard on Esc and when the panel closes.
void BottomPanel::setReturnFocus(QWidget* plan)
{
    returnFocus_ = plan;
}

// The name of a tab as the settings file writes it.
QString BottomPanel::tabKey(Tab tab)
{
    const std::string_view key = plynth::kBottomPanelTabs[static_cast<size_t>(tab)];
    return QString::fromUtf8(key.data(), static_cast<qsizetype>(key.size()));
}

// The tab for a name of the settings file. An unknown name gives the Terminal tab.
BottomPanel::Tab BottomPanel::tabFromKey(const QString& key)
{
    for (size_t i = 0; i < plynth::kBottomPanelTabs.size(); ++i) {
        if (key == tabKey(static_cast<Tab>(i)))
            return static_cast<Tab>(i);
    }
    return Tab::Terminal;
}

// Switches the page and the tab, and says so when the tab changed.
void BottomPanel::showTab(Tab tab)
{
    settingTab_ = true;
    tabs_->setCurrent(static_cast<int>(tab));
    settingTab_ = false;
    stack_->setCurrentIndex(static_cast<int>(tab));
    if (tab == tab_)
        return;
    tab_ = tab;
    emit tabChanged(tab);
}

// Gives the keyboard to the page of the tab that shows.
void BottomPanel::focusPage()
{
    if (QWidget* page = stack_->currentWidget())
        page->setFocus();
}

// Gives the keyboard back to the plan.
void BottomPanel::focusPlan()
{
    if (returnFocus_)
        returnFocus_->setFocus();
}

// Shows the count on the Problems tab: danger when a row is an error, else warning.
void BottomPanel::updateBadge()
{
    const bool errors = problems_ != nullptr && problems_->errorCount() > 0;
    tabs_->setBadge(static_cast<int>(Tab::Problems), problemCount_, errors ? Tone::Danger : Tone::Warning);
}

// Keeps Esc for the panel while the keyboard is in it, so no window shortcut takes it first.
bool BottomPanel::event(QEvent* event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

// Esc gives the keyboard back to the plan. The panel stays open. The terminal keeps Esc for its shell.
void BottomPanel::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        focusPlan();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

// Draws the fill and the hairline on the top edge.
void BottomPanel::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter p(this);
    QStyleOption option;
    option.initFrom(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &p, this);
    p.fillRect(QRect(0, 0, width(), 1), Theme::instance().divider());
}

// Says the new height while the panel is open.
void BottomPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (open_ && event->size().height() != event->oldSize().height())
        emit heightChanged(event->size().height());
}

}
