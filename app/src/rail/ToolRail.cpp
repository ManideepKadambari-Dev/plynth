#include "ToolRail.h"

#include "panels/ToolStrip.h"
#include "theme/Theme.h"

#include <QPainter>
#include <QStyle>
#include <QStyleOption>
#include <QVBoxLayout>

namespace plynth::app {

// Holds the tool buttons in the rail's width.
ToolRail::ToolRail(ToolController* tools, QWidget* parent) : QWidget(parent), tools_(tools)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Toolbar);
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(t.railWidth());
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(new ToolStrip(tools_, this), 1, Qt::AlignHCenter);
}

// Keeps the rail open or lets it close, and says so when it changed.
void ToolRail::setPinned(bool pinned)
{
    if (pinned == pinned_)
        return;
    pinned_ = pinned;
    emit pinnedChanged(pinned);
}

// Opens a group's menu for a picture. The groups come with the grouped rail.
void ToolRail::openGroupForCheck(const QString& group)
{
    Q_UNUSED(group);
}

// Opens the rail with labels for a picture. The labels come with the grouped rail.
void ToolRail::openForCheck()
{
}

// Draws the rail's fill and the hairline on its right edge.
void ToolRail::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter p(this);
    QStyleOption option;
    option.initFrom(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &p, this);
    p.fillRect(QRect(width() - 1, 0, 1, height()), Theme::instance().divider());
}

}
