#include "Compass.h"

#include "theme/Theme.h"

#include <QPainter>
#include <QPainterPath>

#include <cmath>

namespace plynth::app {

// Makes the compass see no mouse input, so the plan under it stays usable.
Compass::Compass(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    Theme::setRole(this, Role::Floating);
    Theme::instance().applyShadow(this, Elevation::Overlay);
    setToolTip(tr("North on the plan. Set it in Sun and sky on the Project tab of the inspector."));
}

// Turns the arrow and draws again.
void Compass::setNorth(double degrees)
{
    if (std::abs(degrees - north_) < 1e-9)
        return;
    north_ = degrees;
    update();
}

// The size of the badge.
QSize Compass::sizeHint() const
{
    const int side = Theme::instance().unit() * 14;
    return QSize(side, side);
}

// Draws a round badge with a north arrow and an N at its tip.
void Compass::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF centre(width() / 2.0, height() / 2.0);
    const double radius = std::min(width(), height()) / 2.0 - 1.0;
    p.setPen(QPen(t.divider(), 1.0));
    p.setBrush(t.surface(Elevation::Overlay));
    p.drawEllipse(centre, radius, radius);

    p.translate(centre);
    p.rotate(north_);
    const double tip = radius * 0.5;
    const double half = radius * 0.17;
    QPainterPath north;
    north.moveTo(0, -tip);
    north.lineTo(half, 0);
    north.lineTo(-half, 0);
    north.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(t.accent());
    p.drawPath(north);
    QPainterPath south;
    south.moveTo(0, tip * 0.7);
    south.lineTo(half, 0);
    south.lineTo(-half, 0);
    south.closeSubpath();
    p.setBrush(t.muted());
    p.drawPath(south);

    p.setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    p.setPen(t.text());
    p.save();
    p.translate(0, -radius * 0.78);
    p.rotate(-north_);
    p.drawText(QRectF(-radius * 0.3, -radius * 0.2, radius * 0.6, radius * 0.4), Qt::AlignCenter, QStringLiteral("N"));
    p.restore();
}

}
