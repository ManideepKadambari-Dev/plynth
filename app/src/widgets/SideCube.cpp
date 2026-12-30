#include "SideCube.h"

#include "theme/Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <cmath>

namespace plynth::app {

namespace {

struct Vec {
    double x, y, z;
};

// A side's outward direction in the model's own frame: x right, y back, z up.
Vec faceNormal(plynth::MountFace face)
{
    switch (face) {
    case plynth::MountFace::Top: return {0, 0, 1};
    case plynth::MountFace::Bottom: return {0, 0, -1};
    case plynth::MountFace::Back: return {0, 1, 0};
    case plynth::MountFace::Front: return {0, -1, 0};
    case plynth::MountFace::Left: return {-1, 0, 0};
    case plynth::MountFace::Right: return {1, 0, 0};
    }
    return {0, 0, 1};
}

// The name shown on a side.
QString faceText(plynth::MountFace face)
{
    switch (face) {
    case plynth::MountFace::Top: return QObject::tr("Top");
    case plynth::MountFace::Bottom: return QObject::tr("Bottom");
    case plynth::MountFace::Back: return QObject::tr("Back");
    case plynth::MountFace::Front: return QObject::tr("Front");
    case plynth::MountFace::Left: return QObject::tr("Left");
    case plynth::MountFace::Right: return QObject::tr("Right");
    }
    return {};
}

constexpr plynth::MountFace kFaces[] = {plynth::MountFace::Top,  plynth::MountFace::Bottom, plynth::MountFace::Back,
                                         plynth::MountFace::Front, plynth::MountFace::Left,   plynth::MountFace::Right};

}

// A box with no marks until it is given sides.
SideCube::SideCube(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(220, 200);
}

// Keeps the proportions; zero sizes draw as a cube.
void SideCube::setSize(double width, double depth, double height)
{
    width_ = width > 0 ? width : 1.0;
    depth_ = depth > 0 ? depth : 1.0;
    height_ = height > 0 ? height : 1.0;
    update();
}

// Keeps the marked sides and draws again.
void SideCube::setSides(plynth::MountFace front, std::optional<plynth::MountFace> top)
{
    front_ = front;
    top_ = top;
    update();
}

QSize SideCube::sizeHint() const
{
    return {260, 230};
}

// Draws the six sides from back to front, the marked ones filled, with the front's direction as an arrow.
void SideCube::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.fillRect(rect(), t.canvas());

    // The view looks from the front, right and above. Screen x follows the model's x and y, screen up follows z.
    constexpr double yaw = 0.62;
    constexpr double pitch = 0.5;
    const double cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const auto project = [&](const Vec& v) -> QPointF {
        const double rx = v.x * cy - v.y * sy;
        const double ry = v.x * sy + v.y * cy;
        return {rx, -(v.z * cp - ry * sp)};
    };
    const auto depthOf = [&](const Vec& v) {
        const double ry = v.x * sy + v.y * cy;
        return ry * cp - v.z * sp;
    };

    const double longest = std::max({width_, depth_, height_});
    const Vec half{width_ / longest / 2, depth_ / longest / 2, height_ / longest / 2};

    std::array<QPointF, 8> corners{};
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (int i = 0; i < 8; ++i) {
        const Vec v{(i & 1 ? 1 : -1) * half.x, (i & 2 ? 1 : -1) * half.y, (i & 4 ? 1 : -1) * half.z};
        corners[i] = project(v);
        minX = std::min(minX, corners[i].x());
        maxX = std::max(maxX, corners[i].x());
        minY = std::min(minY, corners[i].y());
        maxY = std::max(maxY, corners[i].y());
    }
    const double pad = 28;
    const double scale = std::min((width() - 2 * pad) / (maxX - minX), (height() - 2 * pad) / (maxY - minY));
    const QPointF centre((minX + maxX) / 2, (minY + maxY) / 2);
    const auto toScreen = [&](const Vec& v) {
        const QPointF q = project(v);
        return QPointF(width() / 2.0 + (q.x() - centre.x()) * scale, height() / 2.0 + (q.y() - centre.y()) * scale);
    };

    struct Side {
        plynth::MountFace face;
        QPolygonF outline;
        double depth;
        QPointF middle;
    };
    std::vector<Side> sides;
    for (const plynth::MountFace face : kFaces) {
        const Vec n = faceNormal(face);
        // The two directions along the side.
        Vec a{0, 0, 0}, b{0, 0, 0};
        if (n.x != 0) { a = {0, half.y, 0}; b = {0, 0, half.z}; }
        else if (n.y != 0) { a = {half.x, 0, 0}; b = {0, 0, half.z}; }
        else { a = {half.x, 0, 0}; b = {0, half.y, 0}; }
        const Vec c{n.x * half.x, n.y * half.y, n.z * half.z};
        QPolygonF poly;
        for (const auto [sa, sb] : {std::pair{-1, -1}, std::pair{1, -1}, std::pair{1, 1}, std::pair{-1, 1}})
            poly << toScreen({c.x + sa * a.x + sb * b.x, c.y + sa * a.y + sb * b.y, c.z + sa * a.z + sb * b.z});
        sides.push_back({face, poly, depthOf(c), toScreen(c)});
    }
    std::sort(sides.begin(), sides.end(), [](const Side& l, const Side& r) { return l.depth > r.depth; });

    const QColor frontColor = t.accent();
    const QColor topColor = t.signalAmber();
    QPointF frontMiddle;
    for (const Side& side : sides) {
        const bool isFront = side.face == front_;
        const bool isTop = top_ && side.face == *top_;
        QColor fill = t.raised();
        fill.setAlpha(150);
        if (isFront) {
            fill = frontColor;
            fill.setAlpha(150);
        } else if (isTop) {
            fill = topColor;
            fill.setAlpha(130);
        }
        p.setPen(QPen(t.line(), 1.2));
        p.setBrush(fill);
        p.drawPolygon(side.outline);
        if (isFront)
            frontMiddle = side.middle;
    }

    // The labels go on top so a name never hides behind a side drawn later.
    for (const Side& side : sides) {
        const bool isFront = side.face == front_;
        const bool isTop = top_ && side.face == *top_;
        const Vec normal = faceNormal(side.face);
        const bool seen = depthOf(normal) < 0;
        if (!seen && !isFront && !isTop)
            continue;
        QString text = faceText(side.face);
        if (isFront)
            text = tr("Front");
        else if (isTop)
            text = tr("Top");
        QFont font = t.uiFont(isFront || isTop ? 13 : 11, isFront || isTop ? QFont::DemiBold : QFont::Normal);
        p.setFont(font);
        p.setPen(isFront || isTop ? t.text() : t.muted());
        const QRectF box(side.middle.x() - 40, side.middle.y() - 10, 80, 20);
        p.drawText(box, Qt::AlignCenter, text);
    }

    // An arrow from the middle of the front side outward, away from the box.
    const Vec n = faceNormal(front_);
    const QPointF from = frontMiddle;
    QPointF dir = toScreen({n.x * (half.x + 0.35), n.y * (half.y + 0.35), n.z * (half.z + 0.35)}) - from;
    const double len = std::hypot(dir.x(), dir.y());
    if (len > 1.0) {
        const QPointF tip = from + dir;
        p.setPen(QPen(t.text(), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(from + dir / len * 16, tip);
        const QPointF unit = dir / len;
        const QPointF side(-unit.y(), unit.x());
        QPolygonF head;
        head << tip << tip - unit * 9 + side * 5 << tip - unit * 9 - side * 5;
        p.setBrush(t.text());
        p.drawPolygon(head);
    }
}

}
