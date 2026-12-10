#include "ZoomPill.h"

#include "theme/Icons.h"
#include "theme/Theme.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

#include <cmath>

namespace plynth::app {

// Builds the pill: minus, the percent label, plus and fit, on the Overlay step with its shadow.
ZoomPill::ZoomPill(QWidget* parent) : QFrame(parent)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Floating);
    t.applyShadow(this, Elevation::Overlay);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(t.unit(), t.unit(), t.unit(), t.unit());
    row->setSpacing(0);

    QPushButton* minus = makeButton("minus", tr("Zoom out (Ctrl+-)"));
    connect(minus, &QPushButton::clicked, this, &ZoomPill::zoomOutRequested);
    row->addWidget(minus);

    percent_ = new QLabel(this);
    t.setText(percent_, TextRole::Mono);
    percent_->setAlignment(Qt::AlignCenter);
    percent_->setFixedWidth(QFontMetrics(t.font(TextRole::Mono)).horizontalAdvance(QStringLiteral("9999%")) +
                            t.unit() * 2);
    percent_->setToolTip(tr("Zoom of the plan"));
    row->addWidget(percent_);

    QPushButton* plus = makeButton("plus", tr("Zoom in (Ctrl+=)"));
    connect(plus, &QPushButton::clicked, this, &ZoomPill::zoomInRequested);
    row->addWidget(plus);

    QPushButton* fit = makeButton("fit", tr("Fit to window (Ctrl+0)"));
    connect(fit, &QPushButton::clicked, this, &ZoomPill::fitRequested);
    row->addWidget(fit);

    setZoom(1.0);
}

// Makes one icon button of the pill. It never takes keyboard focus, so the plan keeps it.
QPushButton* ZoomPill::makeButton(std::string_view iconName, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* button = new QPushButton(this);
    Theme::setRole(button, Role::IconButton);
    button->setIcon(icon(iconName));
    button->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    button->setFixedSize(t.controlHeight(), t.controlHeight());
    button->setFocusPolicy(Qt::NoFocus);
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    return button;
}

// Shows the zoom as a whole percent.
void ZoomPill::setZoom(double zoom)
{
    percent_->setText(QStringLiteral("%1%").arg(static_cast<int>(std::lround(zoom * 100.0))));
}

}
