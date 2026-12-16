#include "TopBar.h"

#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/ProgressLine.h"
#include "widgets/SegmentedTabs.h"
#include "widgets/SideMenu.h"
#include "widgets/StateChip.h"

#include <QAction>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QStyleOption>
#include <QToolButton>

namespace plynth::app {

// Builds the step switch, the state chip and the Build button with its menu.
TopBar::TopBar(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    setAttribute(Qt::WA_StyledBackground);
    setFixedHeight(t.topBarHeight());
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(t.gapWide(), 0, t.gapWide(), 0);
    row->setSpacing(t.gapTight());

    steps_ = new SegmentedTabs(this);
    steps_->addTab(tr("Plan"), QStringLiteral("1"));
    steps_->addTab(tr("3D"), QStringLiteral("2"));
    steps_->addTab(tr("Export"), QStringLiteral("3"));
    steps_->setTabToolTip(0, tr("Show the plan (1)"));
    steps_->setTabToolTip(1, tr("Show the 3D view of the last build (2)"));
    steps_->setTabToolTip(2, tr("Show the Export page (3 or Ctrl+Shift+X)"));
    row->addWidget(steps_);
    row->addStretch(1);
    connect(steps_, &SegmentedTabs::currentChanged, this, [this](int index) {
        if (!settingStep_)
            emit stepRequested(static_cast<Step>(index));
    });

    chip_ = new StateChip(this);
    chip_->setToolTip(tr("Show the problems of the last build (Ctrl+Shift+B)"));
    // While a build runs the chip opens its log, where the steps show; otherwise the problems of the last build.
    connect(chip_, &QPushButton::clicked, this, [this]() {
        if (building_)
            emit buildLogRequested();
        else
            emit problemsRequested();
    });
    row->addWidget(chip_);

    build_ = new QPushButton(tr("Build"), this);
    Theme::setRole(build_, Role::Primary);
    build_->setIcon(icon("build"));
    build_->setToolTip(tr("Build the building in Blender (Ctrl+B)"));
    // While a build runs the same button is Cancel.
    connect(build_, &QPushButton::clicked, this, [this]() {
        if (building_)
            emit cancelRequested();
        else
            emit buildRequested();
    });
    row->addWidget(build_);

    more_ = new QToolButton(this);
    Theme::setRole(more_, Role::IconButton);
    more_->setIcon(icon("chevron-down"));
    more_->setToolTip(tr("More build actions"));
    row->addWidget(more_);

    menu_ = new SideMenu(this);
    connect(menu_->addEntry("build", tr("Build"), QKeySequence(Qt::CTRL | Qt::Key_B)), &QAction::triggered, this,
            &TopBar::buildRequested);
    connect(menu_->addEntry("export", tr("Build and export")), &QAction::triggered, this, &TopBar::buildAndExportRequested);
    connect(menu_->addEntry("build-log", tr("Open build log")), &QAction::triggered, this, &TopBar::buildLogRequested);
    connect(more_, &QToolButton::clicked, this, [this]() { menu_->openBeside(more_, Qt::BottomEdge); });

    setBuildState(BuildState{});
}

// Checks a step without sending a request.
void TopBar::setStep(Step step)
{
    settingStep_ = true;
    steps_->setCurrent(static_cast<int>(step));
    settingStep_ = false;
}

// Turns one step of the switch on or off.
void TopBar::setStepEnabled(Step step, bool on)
{
    steps_->setTabEnabled(static_cast<int>(step), on);
}

// Shows the build state in the chip. While building, the Build button reads Cancel and works if the build can be stopped.
void TopBar::setBuildState(const BuildState& state)
{
    using Kind = BuildState::Kind;
    const QString problems = state.problems == 1 ? tr("1 problem") : tr("%1 problems").arg(state.problems);
    switch (state.kind) {
    case Kind::NotBuilt:
        chip_->setState(Tone::Neutral, tr("Not built yet"));
        break;
    case Kind::Building:
        chip_->setState(Tone::Working,
                        state.percent >= 0 ? tr("Building %1 percent").arg(state.percent) : tr("Building"), true);
        break;
    case Kind::Built:
        if (state.problems > 0)
            chip_->setState(Tone::Warning, tr("Built %1, %2").arg(state.time, problems));
        else
            chip_->setState(Tone::Success, tr("Built %1").arg(state.time));
        break;
    case Kind::Failed:
        chip_->setState(Tone::Danger, tr("Build failed"));
        break;
    case Kind::Outdated:
        chip_->setState(Tone::Warning, tr("Plan changed since the build"));
        break;
    }
    building_ = state.kind == Kind::Building;
    chip_->setToolTip(building_ ? tr("%1. Show the build log").arg(ProgressLine::summary(state.step, state.index, state.count, state.percent))
                                : tr("Show the problems of the last build (Ctrl+Shift+B)"));
    build_->setText(building_ ? tr("Cancel") : tr("Build"));
    build_->setIcon(icon(building_ ? "close" : "build"));
    build_->setEnabled(building_ ? state.canCancel : true);
    if (building_)
        build_->setToolTip(tr("Stop the build"));
    else
        build_->setToolTip(state.buildTip.isEmpty() ? tr("Build the building in Blender (Ctrl+B)") : state.buildTip);
}

// Opens the Build menu, for a picture of it.
void TopBar::openBuildMenuForCheck()
{
    menu_->openBeside(more_, Qt::BottomEdge);
}

// Draws the bar's fill and the hairline under it.
void TopBar::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter p(this);
    QStyleOption option;
    option.initFrom(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &p, this);
    p.fillRect(QRect(0, height() - 1, width(), 1), Theme::instance().divider());
}

}
