#include "RailingPaint.h"

#include "theme/Theme.h"

#include <plynth/core/Railings.h>

#include <QFontMetrics>
#include <QObject>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace plynth::app {

namespace {

constexpr double kSamePlace = 1e-6;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The lowest and highest u of a prism's outline.
std::pair<double, double> prismSpan(const plynth::PartPrism& prism)
{
    double low = std::numeric_limits<double>::max();
    double high = std::numeric_limits<double>::lowest();
    for (const plynth::Vec2& p : prism.outline) {
        low = std::min(low, p.x);
        high = std::max(high, p.x);
    }
    return {low, high};
}

}

// The registered name of a style, or its id.
QString railingStyleText(const std::string& styleId)
{
    if (const plynth::RailingStyle* style = plynth::findRailingStyle(styleId))
        return fromCore(style->name());
    return fromCore(styleId);
}

// The refusal of checkRailing, then the warnings the build would give.
QStringList railingProblemTexts(const plynth::Floor& floor, const plynth::Railing& railing)
{
    QStringList texts;
    const plynth::Status status = plynth::checkRailing(railing);
    if (!status.ok())
        texts << fromCore(status.message);
    for (const plynth::BuildProblem& problem : plynth::railingProblems(floor, railing))
        texts << fromCore(problem.message);
    return texts;
}

// Walks the railing's runs and asks its style where the posts and glass panels go on each.
OverlayRailing makeOverlayRailing(const plynth::Floor& floor, const plynth::Railing& railing, double ppm)
{
    OverlayRailing entry;
    entry.id = fromCore(railing.id);
    for (const plynth::PlanXY& p : railing.points)
        entry.points << QPointF(p.x * ppm, p.y * ppm);

    std::vector<plynth::PlanXY> line;
    for (const plynth::PlanXY& p : railing.points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y))
            continue;
        if (line.empty() || std::hypot(p.x - line.back().x, p.y - line.back().y) >= kSamePlace)
            line.push_back(p);
    }
    bool closed = railing.closed;
    if (line.size() >= 2 && std::hypot(line.front().x - line.back().x, line.front().y - line.back().y) < kSamePlace) {
        line.pop_back();
        closed = true;
    }
    closed = closed && line.size() >= 3;
    for (const plynth::PlanXY& p : line)
        entry.line << QPointF(p.x * ppm, p.y * ppm);
    if (closed && !entry.line.isEmpty())
        entry.line << entry.line.first();

    // A style that is not installed builds as posts and rails (railing_style_unknown), so it is drawn that way.
    const plynth::RailingStyle* style = plynth::findRailingStyle(railing.style);
    if (style == nullptr)
        style = plynth::findRailingStyle("posts_rails");
    const std::size_t runs = line.size() < 2 ? 0 : (closed ? line.size() : line.size() - 1);
    for (std::size_t i = 0; i < runs && style != nullptr; ++i) {
        const plynth::PlanXY a = line[i];
        const plynth::PlanXY b = line[(i + 1) % line.size()];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        if (length < kSamePlace)
            continue;
        const QPointF from(a.x * ppm, a.y * ppm);
        const QPointF along((b.x - a.x) / length * ppm, (b.y - a.y) / length * ppm);
        plynth::RailingRunInput input;
        input.length = length;
        input.height = railing.height;
        input.postAtStart = true;
        input.postAtEnd = !closed && i + 1 == runs;
        std::vector<std::pair<double, double>> panels;
        for (const plynth::RailingPiece& piece : style->run(input)) {
            if (piece.role == plynth::RailingPiece::Role::Post)
                for (const plynth::PartPrism& prism : piece.prisms)
                    entry.posts << from + along * ((prismSpan(prism).first + prismSpan(prism).second) / 2.0);
            if (piece.role == plynth::RailingPiece::Role::Glass) {
                entry.glass = true;
                for (const plynth::PartPrism& prism : piece.prisms)
                    panels.push_back(prismSpan(prism));
            }
        }
        std::sort(panels.begin(), panels.end());
        for (std::size_t k = 1; k < panels.size(); ++k) {
            const QPointF at = from + along * ((panels[k - 1].second + panels[k].first) / 2.0);
            entry.joints << QLineF(at, at + along);
        }
    }

    const QStringList problems = railingProblemTexts(floor, railing);
    entry.problem = !problems.isEmpty();
    QString stands = QObject::tr("%1 m above the floor").arg(railing.base, 0, 'f', 2);
    if (railing.host)
        stands = QObject::tr("on deck %1").arg(fromCore(*railing.host));
    entry.tip = QObject::tr("%1 %2, %3 m tall, %4")
                    .arg(railingStyleText(railing.style), entry.id)
                    .arg(railing.height, 0, 'f', 2)
                    .arg(stands);
    if (entry.problem)
        entry.tip += QLatin1Char('\n') + problems.join(QLatin1Char('\n'));
    return entry;
}

// Paints the line, the post marks, the glass ticks, the handles and the label chip of one railing.
void paintRailing(QPainter& painter, const QPolygonF& line, const QPolygonF& points, const QVector<QPointF>& posts,
                  const QVector<QLineF>& joints, bool glass, const QString& label, bool selected, bool problem)
{
    const Theme& t = Theme::instance();
    const QColor ink = selected || problem ? t.signalAmber() : t.text();
    const Qt::PenStyle style = problem && !selected ? Qt::DashLine : Qt::SolidLine;
    const double width = t.railingLine();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    if (line.size() >= 2) {
        if (glass) {
            const double gap = t.railingGlassGap();
            painter.setPen(QPen(ink, gap + width, style, Qt::FlatCap, Qt::MiterJoin));
            painter.drawPolyline(line);
            painter.setPen(QPen(t.ground(), gap, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
            painter.drawPolyline(line);
            painter.setPen(QPen(ink, width, Qt::SolidLine, Qt::FlatCap));
            for (const QLineF& joint : joints) {
                const QPointF d = joint.p2() - joint.p1();
                const double length = std::hypot(d.x(), d.y());
                if (length < 1e-9)
                    continue;
                const QPointF side(-d.y() / length, d.x() / length);
                const double reach = gap / 2.0 + width;
                painter.drawLine(joint.p1() - side * reach, joint.p1() + side * reach);
            }
        } else {
            painter.setPen(QPen(ink, width, style, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolyline(line);
        }
    }

    const double half = t.railingPost() / 2.0;
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    for (const QPointF& post : posts)
        painter.drawRect(QRectF(post.x() - half, post.y() - half, half * 2.0, half * 2.0));

    if (selected) {
        const double handle = t.handleSize() / 2.0;
        painter.setPen(QPen(t.signalAmber(), t.markStroke()));
        painter.setBrush(t.ground());
        for (const QPointF& point : points)
            painter.drawRect(QRectF(point.x() - handle, point.y() - handle, handle * 2.0, handle * 2.0));
    }

    if (!label.isEmpty() && line.size() >= 2) {
        const QPointF a = line[0];
        const QPointF b = line[1];
        const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
        const QFont font = t.monoFont(t.sizeSmall());
        const QFontMetrics metrics(font);
        const int pad = t.unit();
        QRectF chip(0, 0, metrics.horizontalAdvance(label) + pad * 2.0, metrics.height() + pad);
        QPointF side(0.0, -1.0);
        if (length > 1e-6)
            side = QPointF((b.y() - a.y()) / length, -(b.x() - a.x()) / length);
        const double away = std::max(half, t.railingGlassGap() + width) + pad + chip.height() / 2.0;
        chip.moveCenter((a + b) / 2.0 + side * away);
        painter.setPen(QPen(selected ? t.signalAmber() : t.divider(), 1.0));
        painter.setBrush(t.panel());
        painter.drawRoundedRect(chip, t.radius(), t.radius());
        painter.setFont(font);
        painter.setPen(selected ? t.signalAmber() : t.text());
        painter.drawText(chip, Qt::AlignCenter, label);
    }
    painter.restore();
}

}
