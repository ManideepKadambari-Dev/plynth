#include "BottomPanel.h"

#include "building/BuildPanel.h"
#include "terminal/TerminalDock.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/SegmentedTabs.h"

#include <QFile>
#include <QHBoxLayout>
#include <QPainter>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOption>
#include <QToolButton>
#include <QVBoxLayout>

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
    tabs_->setTabToolTip(0, tr("The terminal of the project folder (Ctrl+`)"));
    tabs_->setTabToolTip(1, tr("The problems of the last build (Ctrl+Shift+B)"));
    tabs_->setTabToolTip(2, tr("The log of the last build"));
    header->addWidget(tabs_);
    header->addStretch(1);
    close_ = new QToolButton(this);
    Theme::setRole(close_, Role::IconButton);
    close_->setIcon(icon("close"));
    close_->setToolTip(tr("Close the panel"));
    connect(close_, &QToolButton::clicked, this, &BottomPanel::close);
    header->addWidget(close_);
    column->addLayout(header);

    stack_ = new QStackedWidget(this);
    stack_->addWidget(new EmptyState("terminal", tr("The terminal opens over the plan with Ctrl+`."), stack_));
    if (problems_) {
        problems_->setParent(stack_);
        stack_->addWidget(problems_);
    } else {
        stack_->addWidget(new EmptyState("problems", tr("Build to see the problems here."), stack_));
    }
    log_ = new QPlainTextEdit(stack_);
    log_->setReadOnly(true);
    log_->setFont(t.font(TextRole::Mono));
    log_->setLineWrapMode(QPlainTextEdit::NoWrap);
    log_->setPlaceholderText(tr("Build to see its log here."));
    stack_->addWidget(log_);
    column->addWidget(stack_, 1);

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

// Closes the panel when it shows this tab, else opens it on the tab.
void BottomPanel::toggle(Tab tab)
{
    if (open_ && tab_ == tab)
        close();
    else
        open(tab);
}

// Hides the panel; the terminal's shell keeps running.
void BottomPanel::close()
{
    if (!open_)
        return;
    open_ = false;
    hide();
    emit openChanged(false);
}

// Shows the count on the Problems tab, in the warning tone.
void BottomPanel::setProblemCount(int count)
{
    tabs_->setBadge(static_cast<int>(Tab::Problems), count, Tone::Warning);
}

// Loads a log file into the Build log tab. A file that cannot be read leaves the tab empty.
void BottomPanel::setLogFile(const QString& file)
{
    QFile in(file);
    log_->setPlainText(in.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(in.readAll()) : QString());
    log_->moveCursor(QTextCursor::End);
}

// Adds one line at the end of the Build log tab.
void BottomPanel::appendLogLine(const QString& line)
{
    log_->appendPlainText(line);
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
