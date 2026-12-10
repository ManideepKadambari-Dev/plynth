#include "WallFaceView.h"

#include "document/Selection.h"
#include "theme/Theme.h"
#include "furniture/FurniturePicker.h"
#include "tools/ToolController.h"
#include "widgets/HoverFade.h"

#include <QApplication>
#include <QFontMetrics>
#include <QGraphicsScene>

#include <plynth/core/Items.h>
#include <plynth/core/Openings.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/Facade.h>
#include <plynth/core/commands/FacadeCommands.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/OpeningCommands.h>

#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

constexpr double kMinScale = 3.0;
constexpr double kMaxScale = 3000.0;
constexpr double kStep = 1.25;
constexpr double kNotch = 120.0;
constexpr int kRulerWidth = 44;
constexpr double kLevelTolerance = 1e-6;

}

// Sets up an empty scene (the face is painted directly), hides the scroll bars and turns on mouse tracking. The
// view sits on the plan sheet's paper, so its focus marks use the plan selection colour.
WallFaceView::WallFaceView(ToolController* host, QWidget* parent)
    : QGraphicsView(parent), host_(host)
{
    setProperty("plynthOnSheet", true);
    handleFade_ = new HoverFade(this, [this]() { viewport()->update(); });
    setScene(new QGraphicsScene(this));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    setAcceptDrops(true);
    setToolTip(tr("Wall face at true scale. Wheel zooms at the cursor. Middle drag pans. Home fits the wall."));
}

// Keeps the new data. A different wall, or fit mode, fits the face in the view again.
void WallFaceView::setData(const WallViewData& data)
{
    const bool otherWall = data.wallId != data_.wallId;
    data_ = data;
    if (data_.valid && (fitMode_ || otherWall)) {
        fitMode_ = true;
        applyFit();
    }
    viewport()->update();
}

// Fits the whole face and keeps it fitted while the view is resized.
void WallFaceView::fit()
{
    fitMode_ = true;
    applyFit();
    viewport()->update();
}

// Works out the scale that shows the face with its margin and ruler, and centres it.
void WallFaceView::applyFit()
{
    if (!data_.valid || data_.length <= 0.0)
        return;
    const int margin = Theme::instance().wallViewMargin();
    const double contentW = data_.length;
    const double contentH = std::max({data_.height, data_.ceilingHeight, 0.1});
    const double availW = std::max(1, viewport()->width() - 2 * margin - kRulerWidth);
    const double top = margin;
    const double bottom = viewport()->height() - margin;
    const double availH = std::max(1.0, bottom - top);
    scale_ = std::clamp(std::min(availW / contentW, availH / contentH), kMinScale, kMaxScale);
    const double left = margin + kRulerWidth + (availW - contentW * scale_) / 2.0;
    const double floorY = top + availH - (availH - contentH * scale_) / 2.0;
    origin_ = QPointF(left, floorY);
}

// The canvas position of a place on the face. u is mirrored when the face is seen from the left side.
QPointF WallFaceView::toView(double u, double v) const
{
    const double shown = data_.seenFromRight ? u : data_.length - u;
    return QPointF(origin_.x() + shown * scale_, origin_.y() - v * scale_);
}

// The place on the face under a canvas position.
QPointF WallFaceView::toFace(const QPointF& view) const
{
    const double shown = (view.x() - origin_.x()) / scale_;
    return QPointF(data_.seenFromRight ? shown : data_.length - shown, (origin_.y() - view.y()) / scale_);
}

// Paints the sheet's paper and then the face, ruler, openings, notes and, when part of the face is out of view,
// the note that Home fits it.
void WallFaceView::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), t.sheet());
    if (!data_.valid)
        return;
    painter.setRenderHint(QPainter::Antialiasing, true);
    paintFace(painter);
    paintCladding(painter);
    paintDecals(painter);
    paintOpenings(painter);
    paintItems(painter);
    paintCentreLine(painter);
    paintRuler(painter);
    paintMeasures(painter);
    paintHandles(painter);
    paintNotes(painter);
}

// Paints the wall face in the room fill with its plan line outline, the shaded parts outside the free span,
// the dashed ceiling line and the floor line, all in the sheet's colours.
void WallFaceView::paintFace(QPainter& painter)
{
    const Theme& t = Theme::instance();
    const QRectF face = QRectF(toView(0.0, data_.height), toView(data_.length, 0.0)).normalized();
    painter.setPen(Qt::NoPen);
    painter.setBrush(t.planRoom());
    painter.drawRect(face);

    if (data_.hasSpan) {
        QColor shade = t.planLine();
        shade.setAlpha(t.wallShadeAlpha());
        painter.setBrush(shade);
        const double a = std::clamp(data_.spanStart, 0.0, data_.length);
        const double b = std::clamp(data_.spanEnd, 0.0, data_.length);
        if (b < a) {
            painter.drawRect(face);
        } else {
            if (a > 0.0)
                painter.drawRect(QRectF(toView(0.0, data_.height), toView(a, 0.0)).normalized());
            if (b < data_.length)
                painter.drawRect(QRectF(toView(b, data_.height), toView(data_.length, 0.0)).normalized());
        }
    }

    if (std::abs(data_.height - data_.ceilingHeight) > kLevelTolerance) {
        QPen dashed(t.sheetInk(), 1.0);
        dashed.setCosmetic(true);
        dashed.setDashPattern({4.0, 4.0});
        painter.setPen(dashed);
        const QPointF left = toView(0.0, data_.ceilingHeight);
        const QPointF right = toView(data_.length, data_.ceilingHeight);
        const double xa = std::min(left.x(), right.x()) - t.gapTight();
        const double xb = std::max(left.x(), right.x()) + t.gapTight();
        painter.drawLine(QPointF(xa, left.y()), QPointF(xb, left.y()));
        painter.setFont(t.font(TextRole::Mono));
        painter.drawText(QPointF(xa, left.y() - t.unit()), tr("ceiling %1 m").arg(data_.ceilingHeight, 0, 'f', 2));
    }

    painter.setPen(QPen(t.planLine(), 1.5));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(face);

    painter.setPen(QPen(t.sheetInk(), 2.0));
    const QPointF floorLeft = toView(0.0, 0.0);
    const QPointF floorRight = toView(data_.length, 0.0);
    painter.drawLine(QPointF(std::min(floorLeft.x(), floorRight.x()) - t.gapTight(), floorLeft.y()),
                     QPointF(std::max(floorLeft.x(), floorRight.x()) + t.gapTight(), floorLeft.y()));
}

// Paints the decals of the face shown as dashed, turned boxes with their names.
void WallFaceView::paintDecals(QPainter& painter)
{
    const Theme& t = Theme::instance();
    const QFont nameFont = t.font(TextRole::Small);
    const QPointF unit = toView(1.0, 0.0) - toView(0.0, 0.0);
    const double scale = std::hypot(unit.x(), unit.y());
    QColor fill = t.sheetInk();
    fill.setAlpha(60);
    for (const WallViewDecal& decal : data_.decals) {
        const QPointF centre = toView(decal.along, decal.z);
        const double angle = decal.rotation * 3.14159265358979323846 / 180.0;
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        QPolygonF shape;
        for (const QPointF corner : {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1)}) {
            const double x = corner.x() * decal.width / 2.0;
            const double y = corner.y() * decal.height / 2.0;
            shape << centre + QPointF((x * c - y * s) * scale, -(x * s + y * c) * scale);
        }
        QPen pen(t.sheetInk(), 1.0);
        pen.setDashPattern({3.0, 3.0});
        painter.setPen(pen);
        painter.setBrush(fill);
        painter.drawPolygon(shape);
        painter.setFont(nameFont);
        painter.drawText(QRectF(centre.x() - 80.0, centre.y() - 10.0, 160.0, 20.0), Qt::AlignCenter, decal.name);
    }
}

// Paints the cladding zones of the face shown: a hatched box with an ink outline and the material's name when it
// fits. The part past the wall is left off. The selected zone is in the plan selection colour, one cut to fit has
// a dashed outline in that colour.
void WallFaceView::paintCladding(QPainter& painter)
{
    const Theme& t = Theme::instance();
    const QFont nameFont = t.font(TextRole::Small);
    const QFontMetrics names(nameFont);
    QColor hatch = t.sheetInk();
    hatch.setAlpha(t.wallHatchAlpha());
    for (const WallViewCladding& zone : data_.cladding) {
        const double u0 = std::clamp(zone.start, 0.0, data_.length);
        const double u1 = std::clamp(zone.end, 0.0, data_.length);
        const double v0 = std::clamp(zone.bottom, 0.0, data_.height);
        const double v1 = std::clamp(zone.top, 0.0, data_.height);
        if (u1 <= u0 || v1 <= v0)
            continue;
        const QRectF box = QRectF(toView(u0, v1), toView(u1, v0)).normalized();
        painter.setPen(Qt::NoPen);
        painter.setBrush(t.planRoom());
        painter.drawRect(box);
        painter.setBrush(QBrush(hatch, Qt::BDiagPattern));
        painter.drawRect(box);
        QPen pen(zone.selected || zone.problem ? t.planSelection() : t.sheetInk(), zone.selected ? 2.0 : 1.0);
        if (zone.problem && !zone.selected)
            pen.setDashPattern({4.0, 3.0});
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(box);
        if (box.width() > names.horizontalAdvance(zone.name) + t.unit() * 4 && box.height() > names.height() * 2) {
            painter.setFont(nameFont);
            painter.setPen(t.sheetInk());
            painter.drawText(box.adjusted(t.unit() * 2, t.unit(), -t.unit() * 2, -t.unit()), Qt::AlignLeft | Qt::AlignBottom,
                             zone.name);
        }
    }
}

// Paints the openings as holes in the face, where the paper shows through. The selected one is in the plan
// selection colour, one that does not fit is dashed in it. An opening with a fill of its own, such as a glass
// wall, has the fill's name in it when it fits.
void WallFaceView::paintOpenings(QPainter& painter)
{
    const Theme& t = Theme::instance();
    const QFont nameFont = t.font(TextRole::Small);
    const QFontMetrics names(nameFont);
    for (const WallViewOpening& opening : data_.openings) {
        const bool selected = opening.id == data_.selectedOpening;
        QPolygonF shape;
        for (const QPointF& corner : opening.outline)
            shape << toView(corner.x(), corner.y());
        QPen pen(selected || opening.problem ? t.planSelection() : t.planLine(), selected ? 2.0 : 1.5);
        if (opening.problem)
            pen.setDashPattern({4.0, 3.0});
        painter.setPen(pen);
        painter.setBrush(t.sheet());
        painter.drawPolygon(shape);
        if (opening.fill.isEmpty())
            continue;
        const QString text = opening.cornerGlass ? tr("%1, corner glass").arg(opening.fill) : opening.fill;
        const QRectF box = shape.boundingRect();
        if (box.width() > names.horizontalAdvance(text) + t.unit() * 2 && box.height() > names.height() + t.unit() * 2) {
            painter.setFont(nameFont);
            painter.setPen(t.sheetInk());
            painter.drawText(box, Qt::AlignCenter, text);
        }
    }
}

// Paints the items mounted on the face: a paper box with an ink outline and the name when it fits. The selected
// one is in the plan selection colour and shows its centre height in mono, one with a problem has a dashed
// outline in that colour, and a missing asset's text is in it too.
void WallFaceView::paintItems(QPainter& painter)
{
    const Theme& t = Theme::instance();
    QColor fill = t.sheet();
    fill.setAlpha(t.itemFillAlpha());
    const QFont nameFont = t.font(TextRole::Small);
    const QFont monoFont = t.font(TextRole::Mono);
    const QFontMetrics names(nameFont);
    const QFontMetrics monos(monoFont);
    for (const WallViewItem& item : data_.items) {
        QPolygonF shape;
        for (const QPointF& corner : item.outline)
            shape << toView(corner.x(), corner.y());
        QPen pen(item.selected || item.problem ? t.planSelection() : t.sheetInk(), item.selected ? 2.0 : 1.0);
        if (item.problem && !item.selected)
            pen.setDashPattern({4.0, 3.0});
        painter.setPen(pen);
        painter.setBrush(fill);
        painter.drawPolygon(shape);
        const QRectF box = shape.boundingRect();
        const QString name = item.missing && !item.missingText.isEmpty() ? item.missingText : item.name;
        const QString centre = tr("centre %1 m").arg(item.centreHeight, 0, 'f', 2);
        const bool withCentre = item.selected && box.height() > names.height() + monos.height() + t.unit() * 2 &&
                                box.width() > monos.horizontalAdvance(centre) + t.unit() * 2;
        if (box.width() > names.horizontalAdvance(name) + t.unit() * 2 && box.height() > names.height() + t.unit()) {
            const double blockHeight = withCentre ? names.height() + monos.height() : names.height();
            const QPointF middle = box.center();
            painter.setFont(nameFont);
            painter.setPen(item.missing ? t.planSelection() : t.sheetInk());
            painter.drawText(QRectF(box.left(), middle.y() - blockHeight / 2.0, box.width(), names.height()),
                             Qt::AlignCenter, name);
            if (withCentre) {
                painter.setFont(monoFont);
                painter.setPen(t.sheetInk());
                painter.drawText(QRectF(box.left(), middle.y() - blockHeight / 2.0 + names.height(), box.width(),
                                        monos.height()),
                                 Qt::AlignCenter, centre);
            }
        }
    }
}

// Paints the dashed line at the project's wall item centre while an item is dragged, so heights line up.
void WallFaceView::paintCentreLine(QPainter& painter)
{
    if (drag_ != Drag::Item || host_ == nullptr)
        return;
    const Theme& t = Theme::instance();
    const double centre = host_->document().project().settings.defaults.wallItemCentre;
    QPen dashed(t.sheetInk(), 1.0);
    dashed.setDashPattern({4.0, 4.0});
    painter.setPen(dashed);
    const QPointF left = toView(0.0, centre);
    const QPointF right = toView(data_.length, centre);
    painter.drawLine(QPointF(std::min(left.x(), right.x()), left.y()), QPointF(std::max(left.x(), right.x()), left.y()));
    painter.setFont(t.font(TextRole::Mono));
    painter.drawText(QPointF(std::min(left.x(), right.x()) + t.unit(), left.y() - t.unit()),
                     tr("centre %1 m").arg(centre, 0, 'f', 2));
}

// Paints the height ruler at the left of the face in ink: a tick every 0.5 m, a label every 1 m.
void WallFaceView::paintRuler(QPainter& painter)
{
    const Theme& t = Theme::instance();
    const double top = std::max({data_.height, data_.ceilingHeight});
    const double x = origin_.x() - 14.0;
    painter.setPen(QPen(t.sheetInk(), 1.0));
    painter.setFont(t.font(TextRole::Mono));
    const QFontMetrics metrics(painter.font());
    for (int half = 0; half * 0.5 <= top + 1e-9; ++half) {
        const double v = half * 0.5;
        const double y = origin_.y() - v * scale_;
        const bool whole = half % 2 == 0;
        painter.drawLine(QPointF(x, y), QPointF(x + (whole ? 8.0 : 4.0), y));
        if (whole) {
            const QString label = tr("%1 m").arg(half / 2);
            painter.drawText(QPointF(x - t.unit() - metrics.horizontalAdvance(label), y + metrics.ascent() / 2.0 - 1.0),
                             label);
        }
    }
    painter.drawLine(QPointF(x + 8.0, origin_.y()), QPointF(x + 8.0, origin_.y() - top * scale_));
}

// Paints the notes over the face: a curved wall is shown unrolled, and when part of the face is out of view
// Home brings it back.
void WallFaceView::paintNotes(QPainter& painter)
{
    if (data_.curved)
        paintNote(painter, tr("Curved wall, shown unrolled"), Qt::AlignLeft | Qt::AlignTop);
    const QRectF face = QRectF(toView(0.0, std::max(data_.height, data_.ceilingHeight)), toView(data_.length, 0.0))
                            .normalized();
    const QRectF seen = QRectF(viewport()->rect()).adjusted(-1.0, -1.0, 1.0, 1.0);
    if (!seen.contains(face))
        paintNote(painter, tr("Part of the wall is out of view. Home fits it."), Qt::AlignRight | Qt::AlignBottom);
}

// Paints one note as a floating pill in a corner of the view: Overlay fill, a hairline and Small text.
void WallFaceView::paintNote(QPainter& painter, const QString& text, Qt::Alignment corner)
{
    const Theme& t = Theme::instance();
    const QFont font = t.font(TextRole::Small);
    const QFontMetrics metrics(font);
    const int margin = t.gapTight();
    const int width = std::min(metrics.horizontalAdvance(text) + 2 * t.gap(), viewport()->width() - 2 * margin);
    const int height = t.controlHeight();
    if (width <= 2 * t.gap())
        return;
    const int x = corner.testFlag(Qt::AlignRight) ? viewport()->width() - margin - width : margin;
    const int y = corner.testFlag(Qt::AlignBottom) ? viewport()->height() - margin - height : margin;
    const QRectF pill(x, y, width, height);
    painter.save();
    painter.setPen(QPen(t.divider(), 1.0));
    painter.setBrush(t.overlay());
    painter.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), t.radiusPill(), t.radiusPill());
    painter.setFont(font);
    painter.setPen(t.text());
    painter.drawText(pill.adjusted(t.gap(), 0, -t.gap(), 0), Qt::AlignVCenter | Qt::AlignLeft,
                     metrics.elidedText(text, Qt::ElideRight, width - 2 * t.gap()));
    painter.restore();
}

// Zooms at the cursor. One notch is 1.25 times.
void WallFaceView::wheelEvent(QWheelEvent* event)
{
    const double delta = event->angleDelta().y();
    if (!data_.valid || delta == 0.0) {
        event->ignore();
        return;
    }
    const double next = std::clamp(scale_ * std::pow(kStep, delta / kNotch), kMinScale, kMaxScale);
    const QPointF anchor = event->position();
    origin_ = anchor + (origin_ - anchor) * (next / scale_);
    scale_ = next;
    fitMode_ = false;
    viewport()->update();
    event->accept();
}

// True when the project can be edited and there is a host to run commands through.
bool WallFaceView::editable() const
{
    return host_ != nullptr && !host_->document().isReadOnly();
}

// The selected opening of the wall shown, or null.
const WallViewOpening* WallFaceView::selectedOpening() const
{
    for (const WallViewOpening& opening : data_.openings)
        if (opening.id == data_.selectedOpening)
            return &opening;
    return nullptr;
}

// The selected cladding zone of the face shown, or null.
const WallViewCladding* WallFaceView::selectedCladding() const
{
    for (const WallViewCladding& zone : data_.cladding)
        if (zone.id == data_.selectedCladding)
            return &zone;
    return nullptr;
}

// The box of the selected opening or cladding zone. False when neither is selected on this face.
bool WallFaceView::selectedBox(Box& box) const
{
    if (const WallViewOpening* opening = selectedOpening()) {
        box = {opening->offset - opening->width / 2.0, opening->offset + opening->width / 2.0, opening->sill,
               opening->sill + opening->height};
        return true;
    }
    if (const WallViewCladding* zone = selectedCladding()) {
        box = {zone->start, zone->end, zone->bottom, zone->top};
        return true;
    }
    return false;
}

// The cladding zone whose box holds a place on the face, the later ones first. Null when there is none.
const WallViewCladding* WallFaceView::claddingAt(const QPointF& face) const
{
    for (qsizetype i = data_.cladding.size(); i-- > 0;) {
        const WallViewCladding& zone = data_.cladding[i];
        if (face.x() >= zone.start && face.x() <= zone.end && face.y() >= zone.bottom && face.y() <= zone.top)
            return &zone;
    }
    return nullptr;
}

// The opening whose outline holds a place on the face, the later ones first. Null when there is none.
const WallViewOpening* WallFaceView::openingAt(const QPointF& face) const
{
    for (qsizetype i = data_.openings.size(); i-- > 0;)
        if (data_.openings[i].outline.containsPoint(face, Qt::OddEvenFill))
            return &data_.openings[i];
    return nullptr;
}

// The item whose box holds a place on the face, the later ones first. Null when there is none.
const WallViewItem* WallFaceView::itemAt(const QPointF& face) const
{
    for (qsizetype i = data_.items.size(); i-- > 0;)
        if (data_.items[i].outline.containsPoint(face, Qt::OddEvenFill))
            return &data_.items[i];
    return nullptr;
}

// The side of the wall the face is seen from.
plynth::WallSide WallFaceView::shownSide() const
{
    return data_.seenFromRight ? plynth::WallSide::Right : plynth::WallSide::Left;
}

// Opens the furniture picker at a click on the face. It is filtered by the room on this side of the wall.
// Choosing an asset hangs it on the wall there, at the project's wall item centre.
void WallFaceView::openPickerAt(const QPoint& view, const QPointF& face)
{
    const plynth::Floor* floor = host_->floor();
    if (floor == nullptr || host_->catalog() == nullptr || face.x() < 0.0 || face.x() > data_.length)
        return;
    const plynth::Wall* wall = plynth::findWall(*floor, data_.wallId.toStdString());
    if (wall == nullptr)
        return;
    QString roomType;
    const plynth::WallCurve curve = plynth::wallCurve(*floor, *wall);
    if (curve.valid) {
        const plynth::Vec2 at = plynth::pointAlong(curve, face.x());
        const plynth::Vec2 tangent = plynth::tangentAlong(curve, face.x());
        const double sign = data_.seenFromRight ? 1.0 : -1.0;
        const double reach = wall->thickness / 2.0 + 0.3;
        const plynth::Id roomId =
            plynth::roomAt(*floor, plynth::Vec2{at.x - tangent.y * sign * reach, at.y + tangent.x * sign * reach});
        for (const plynth::Room& room : floor->rooms)
            if (!roomId.empty() && room.id == roomId && room.type.has_value())
                roomType = QString::fromStdString(*room.type);
    }
    double offset = face.x();
    offset = std::round(offset / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
    const plynth::Id wallId = wall->id;
    const plynth::WallSide side = shownSide();
    host_->pickAsset(this, view, roomType, [this, wallId, side, offset](const QString& assetId) {
        host_->placeWallAsset(assetId, wallId, side, offset);
    });
}

// Accepts an asset tile dragged from the Assets window.
void WallFaceView::dragEnterEvent(QDragEnterEvent* event)
{
    if (data_.valid && editable() && event->mimeData()->hasFormat(QStringLiteral("application/x-plynth-asset")))
        event->acceptProposedAction();
    else
        event->ignore();
}

// Keeps accepting the tile while it moves over the face.
void WallFaceView::dragMoveEvent(QDragMoveEvent* event)
{
    if (data_.valid && editable() && event->mimeData()->hasFormat(QStringLiteral("application/x-plynth-asset")))
        event->acceptProposedAction();
    else
        event->ignore();
}

// Hangs the dropped asset on the wall at the drop place, in 5 cm steps unless Ctrl is held.
void WallFaceView::dropEvent(QDropEvent* event)
{
    if (!data_.valid || !editable() || !event->mimeData()->hasFormat(QStringLiteral("application/x-plynth-asset"))) {
        event->ignore();
        return;
    }
    const QString id = QString::fromUtf8(event->mimeData()->data(QStringLiteral("application/x-plynth-asset")));
    event->acceptProposedAction();
    double offset = std::clamp(toFace(event->position()).x(), 0.0, data_.length);
    if (!(event->modifiers() & Qt::ControlModifier))
        offset = std::round(offset / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
    host_->placeWallAsset(id, data_.wallId.toStdString(), shownSide(), offset);
}

// Where a handle is, in canvas pixels. Handles run around the box as seen: 0 top left, 1 top, 2 top right,
// 3 right, 4 bottom right, 5 bottom, 6 bottom left, 7 left.
QPointF WallFaceView::handlePosition(const Box& box, int handle) const
{
    const QPointF a = toView(box.u0, box.v1);
    const QPointF b = toView(box.u1, box.v0);
    const double left = std::min(a.x(), b.x());
    const double right = std::max(a.x(), b.x());
    const double top = std::min(a.y(), b.y());
    const double bottom = std::max(a.y(), b.y());
    const double midX = (left + right) / 2.0;
    const double midY = (top + bottom) / 2.0;
    switch (handle) {
    case 0: return {left, top};
    case 1: return {midX, top};
    case 2: return {right, top};
    case 3: return {right, midY};
    case 4: return {right, bottom};
    case 5: return {midX, bottom};
    case 6: return {left, bottom};
    default: return {left, midY};
    }
}

// The handle of the selected opening or cladding zone under a canvas position, or -1.
int WallFaceView::handleAt(const QPoint& view) const
{
    Box box;
    if (!editable() || !selectedBox(box))
        return -1;
    const double reach = Theme::instance().handleSize() / 2.0 + 3.0;
    for (int handle = 0; handle < 8; ++handle) {
        const QPointF d = QPointF(view) - handlePosition(box, handle);
        if (std::abs(d.x()) <= reach && std::abs(d.y()) <= reach)
            return handle;
    }
    return -1;
}

// Sets the cursor and the hovered handle for a pointer position. The handle's colour fades in and out.
void WallFaceView::updateHover(const QPoint& view)
{
    const int handle = handleAt(view);
    if (handle != hoverHandle_) {
        hoverHandle_ = handle;
        if (handle >= 0)
            fadeHandle_ = handle;
        handleFade_->setHover(handle >= 0);
        viewport()->update();
    }
    Qt::CursorShape shape = Qt::ArrowCursor;
    if (handle >= 0) {
        static const Qt::CursorShape shapes[8] = {Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor,
                                                  Qt::SizeHorCursor,   Qt::SizeFDiagCursor, Qt::SizeVerCursor,
                                                  Qt::SizeBDiagCursor, Qt::SizeHorCursor};
        shape = shapes[handle];
    } else if (editable() && host_->active() == ToolId::Opening) {
        shape = Qt::CrossCursor;
    } else if (editable() && host_->active() == ToolId::Furniture) {
        shape = Qt::CrossCursor;
    } else if (editable() && (openingAt(toFace(view)) != nullptr || itemAt(toFace(view)) != nullptr ||
                              claddingAt(toFace(view)) != nullptr)) {
        shape = Qt::SizeAllCursor;
    }
    viewport()->setCursor(shape);
}

// Adds an opening of the Opening tool at a place on the face, at the default sill, and selects it.
void WallFaceView::addOpeningAt(const QPointF& face, Qt::KeyboardModifiers modifiers)
{
    if (!data_.valid || face.x() < 0.0 || face.x() > data_.length)
        return;
    double offset = face.x();
    if (!(modifiers & Qt::ControlModifier))
        offset = std::round(offset / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
    plynth::Opening opening = host_->newOpening(data_.wallId.toStdString(), offset);
    if (const plynth::Floor* floor = host_->floor())
        opening = plynth::fitOpeningBox(*floor, opening);
    auto command = std::make_unique<plynth::AddOpeningCommand>(opening);
    const plynth::AddOpeningCommand* raw = command.get();
    if (host_->run(std::move(command)).ok())
        host_->selection().set(SelectionKind::Opening, QString::fromStdString(raw->openingId()));
}

// Moves or resizes the dragged opening to the pointer. Positions snap to 5 cm unless Ctrl is held, and the
// box stays inside the free part of the wall and under its top.
void WallFaceView::dragTo(const QPoint& view, Qt::KeyboardModifiers modifiers)
{
    const plynth::Floor* floor = host_->floor();
    if (drag_ == Drag::Cladding || drag_ == Drag::CladdingResize) {
        dragCladdingTo(view, modifiers);
        return;
    }
    if (drag_ == Drag::Item) {
        const plynth::Item* item = floor ? plynth::findItem(*floor, dragId_) : nullptr;
        if (item == nullptr)
            return;
        const bool freeItem = modifiers & Qt::ControlModifier;
        const auto snapItem = [freeItem](double value) {
            return freeItem ? value : std::round(value / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
        };
        const QPointF at = toFace(QPointF(view));
        double offset = at.x() - itemGrabU_;
        double z = at.y() - itemGrabV_;
        if (modifiers & Qt::ShiftModifier) {
            const QPoint moved = view - dragStartView_;
            if (std::abs(moved.x()) >= std::abs(moved.y()))
                z = dragStartFace_.y() - itemGrabV_;
            else
                offset = dragStartFace_.x() - itemGrabU_;
        }
        const double half = item->size.width / 2.0;
        offset = std::clamp(snapItem(offset), std::min(half, data_.length / 2.0), std::max(data_.length - half, data_.length / 2.0));
        z = std::clamp(snapItem(z), 0.0, std::max(0.0, data_.height - item->size.height));
        const plynth::WallItemSpot spot = plynth::wallItemSpot(*floor, *item);
        if (spot.valid && std::abs(spot.offset - offset) < 1e-9 && std::abs(item->z - z) < 1e-9)
            return;
        host_->run(std::make_unique<plynth::MoveItemOnWallCommand>(dragId_, offset, z, dragKey_));
        return;
    }
    const plynth::Opening* current = floor ? plynth::findOpening(*floor, dragId_) : nullptr;
    if (current == nullptr)
        return;
    const bool free = modifiers & Qt::ControlModifier;
    const auto snap = [free](double value) {
        return free ? value : std::round(value / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
    };
    const QPointF face = toFace(QPointF(view));
    Box box = dragStartBox_;

    if (drag_ == Drag::Move) {
        double du = face.x() - dragStartFace_.x();
        double dv = face.y() - dragStartFace_.y();
        if (modifiers & Qt::ShiftModifier) {
            const QPoint moved = view - dragStartView_;
            if (std::abs(moved.x()) >= std::abs(moved.y()))
                dv = 0.0;
            else
                du = 0.0;
        }
        const double centre = snap((dragStartBox_.u0 + dragStartBox_.u1) / 2.0 + du);
        const double sill = snap(dragStartBox_.v0 + dv);
        plynth::Opening moved = *current;
        moved.offset = centre;
        moved.sill = std::max(0.0, sill);
        moved = plynth::fitOpeningBox(*floor, moved);
        if (moved.offset == current->offset && moved.sill == current->sill)
            return;
        host_->run(std::make_unique<plynth::MoveOpeningCommand>(dragId_, current->wall, moved.offset, moved.sill,
                                                                dragKey_));
        return;
    }

    // Resize: handles are in the order of the view, so the left and right ones swap when the face is mirrored.
    const bool viewLeft = dragHandle_ == 0 || dragHandle_ == 6 || dragHandle_ == 7;
    const bool viewRight = dragHandle_ == 2 || dragHandle_ == 3 || dragHandle_ == 4;
    const bool top = dragHandle_ == 0 || dragHandle_ == 1 || dragHandle_ == 2;
    const bool bottom = dragHandle_ == 4 || dragHandle_ == 5 || dragHandle_ == 6;
    const bool lowU = data_.seenFromRight ? viewLeft : viewRight;
    const bool highU = data_.seenFromRight ? viewRight : viewLeft;
    const double spanLow = data_.hasSpan ? std::max(0.0, data_.spanStart) : 0.0;
    const double spanHigh = data_.hasSpan ? std::min(data_.length, data_.spanEnd) : data_.length;
    constexpr double kMinSize = 0.1;
    if (lowU)
        box.u0 = std::clamp(snap(face.x()), spanLow, box.u1 - kMinSize);
    if (highU)
        box.u1 = std::clamp(snap(face.x()), box.u0 + kMinSize, spanHigh);
    if (bottom)
        box.v0 = std::clamp(snap(face.y()), 0.0, box.v1 - kMinSize);
    if (top)
        box.v1 = std::clamp(snap(face.y()), box.v0 + kMinSize, data_.height);
    const double offset = (box.u0 + box.u1) / 2.0;
    const double width = box.u1 - box.u0;
    const double height = box.v1 - box.v0;
    if (offset == current->offset && width == current->width && box.v0 == current->sill && height == current->height)
        return;
    host_->run(std::make_unique<plynth::ResizeOpeningCommand>(dragId_, offset, width, box.v0, height, dragKey_));
}

// Moves or resizes the dragged cladding zone to the pointer, in 5 cm steps unless Ctrl is held. The zone stays on
// the face: from the wall's start to its end and from the floor to the wall's top.
void WallFaceView::dragCladdingTo(const QPoint& view, Qt::KeyboardModifiers modifiers)
{
    const plynth::Floor* floor = host_->floor();
    const plynth::CladdingZone* current = floor ? plynth::findCladding(*floor, dragId_) : nullptr;
    if (current == nullptr)
        return;
    const bool free = modifiers & Qt::ControlModifier;
    const auto snap = [free](double value) {
        return free ? value : std::round(value / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
    };
    const QPointF face = toFace(QPointF(view));
    Box box = dragStartBox_;
    constexpr double kMinSize = 0.1;
    if (drag_ == Drag::Cladding) {
        double du = face.x() - dragStartFace_.x();
        double dv = face.y() - dragStartFace_.y();
        if (modifiers & Qt::ShiftModifier) {
            const QPoint moved = view - dragStartView_;
            if (std::abs(moved.x()) >= std::abs(moved.y()))
                dv = 0.0;
            else
                du = 0.0;
        }
        const double width = box.u1 - box.u0;
        const double height = box.v1 - box.v0;
        box.u0 = std::clamp(snap(dragStartBox_.u0 + du), 0.0, std::max(0.0, data_.length - width));
        box.v0 = std::clamp(snap(dragStartBox_.v0 + dv), 0.0, std::max(0.0, data_.height - height));
        box.u1 = box.u0 + width;
        box.v1 = box.v0 + height;
    } else {
        const bool viewLeft = dragHandle_ == 0 || dragHandle_ == 6 || dragHandle_ == 7;
        const bool viewRight = dragHandle_ == 2 || dragHandle_ == 3 || dragHandle_ == 4;
        const bool top = dragHandle_ == 0 || dragHandle_ == 1 || dragHandle_ == 2;
        const bool bottom = dragHandle_ == 4 || dragHandle_ == 5 || dragHandle_ == 6;
        const bool lowU = data_.seenFromRight ? viewLeft : viewRight;
        const bool highU = data_.seenFromRight ? viewRight : viewLeft;
        if (lowU)
            box.u0 = std::clamp(snap(face.x()), 0.0, box.u1 - kMinSize);
        if (highU)
            box.u1 = std::clamp(snap(face.x()), box.u0 + kMinSize, data_.length);
        if (bottom)
            box.v0 = std::clamp(snap(face.y()), 0.0, box.v1 - kMinSize);
        if (top)
            box.v1 = std::clamp(snap(face.y()), box.v0 + kMinSize, data_.height);
    }
    if (box.u0 == current->start && box.u1 == current->end && box.v0 == current->bottom && box.v1 == current->top)
        return;
    plynth::CladdingZone values = *current;
    values.start = box.u0;
    values.end = box.u1;
    values.bottom = box.v0;
    values.top = box.v1;
    host_->run(std::make_unique<plynth::SetCladdingCommand>(dragId_, values, dragKey_));
}

// Draws the eight handles around the selected opening or cladding zone: paper squares with a plan line
// outline. The handle under the pointer fades to the plan selection colour; the one being dragged has it.
void WallFaceView::paintHandles(QPainter& painter)
{
    Box box;
    if (!editable() || !selectedBox(box))
        return;
    const Theme& t = Theme::instance();
    const double half = t.handleSize() / 2.0;
    for (int handle = 0; handle < 8; ++handle) {
        const QPointF at = handlePosition(box, handle);
        const bool dragged = (drag_ == Drag::Resize || drag_ == Drag::CladdingResize) && handle == dragHandle_;
        QColor edge = t.planLine();
        if (dragged)
            edge = t.planSelection();
        else if (handle == fadeHandle_)
            edge = HoverFade::mix(t.planLine(), t.planSelection(), handleFade_->hover());
        painter.setPen(QPen(edge, 1.5));
        painter.setBrush(t.sheet());
        painter.drawRect(QRectF(at.x() - half, at.y() - half, half * 2.0, half * 2.0));
    }
}

// Writes the size, the sill and the distance from the free end of the selected opening in mono. For a selected
// cladding zone it writes its size and, when it starts above the floor, its bottom height.
void WallFaceView::paintMeasures(QPainter& painter)
{
    const WallViewOpening* opening = selectedOpening();
    const WallViewCladding* zone = selectedCladding();
    if (opening == nullptr && zone == nullptr)
        return;
    const Theme& t = Theme::instance();
    painter.setFont(t.font(TextRole::Mono));
    const QFontMetrics metrics(painter.font());
    const auto label = [&](const QPointF& centre, const QString& text) {
        const QRectF box(centre.x() - metrics.horizontalAdvance(text) / 2.0 - t.unit(),
                         centre.y() - metrics.height() / 2.0 - 1.0, metrics.horizontalAdvance(text) + 2.0 * t.unit(),
                         metrics.height() + 2.0);
        QColor backing = t.sheet();
        backing.setAlpha(t.labelBackingAlpha());
        painter.setPen(Qt::NoPen);
        painter.setBrush(backing);
        painter.drawRoundedRect(box, t.radiusControl(), t.radiusControl());
        painter.setPen(t.sheetInk());
        painter.drawText(box, Qt::AlignCenter, text);
    };
    if (opening == nullptr) {
        const QPointF topMiddle = toView((zone->start + zone->end) / 2.0, zone->top);
        label(QPointF(topMiddle.x(), topMiddle.y() - metrics.height()),
              tr("%1 x %2 m").arg(zone->end - zone->start, 0, 'f', 2).arg(zone->top - zone->bottom, 0, 'f', 2));
        if (zone->bottom > 1e-6)
            label(toView((zone->start + zone->end) / 2.0, zone->bottom / 2.0), tr("bottom %1 m").arg(zone->bottom, 0, 'f', 2));
        return;
    }
    const double u0 = opening->offset - opening->width / 2.0;
    const double u1 = opening->offset + opening->width / 2.0;
    const double v1 = opening->sill + opening->height;
    const QPointF topMiddle = toView(opening->offset, v1);
    label(QPointF(topMiddle.x(), topMiddle.y() - metrics.height()),
          tr("%1 x %2 m").arg(opening->width, 0, 'f', 2).arg(opening->height, 0, 'f', 2));

    if (opening->sill > 1e-6) {
        const QPointF at = toView(opening->offset, opening->sill / 2.0);
        painter.setPen(QPen(t.sheetInk(), 1.0, Qt::DashLine));
        painter.drawLine(toView(opening->offset, 0.0), toView(opening->offset, opening->sill));
        label(at, tr("sill %1 m").arg(opening->sill, 0, 'f', 2));
    }

    if (data_.hasSpan) {
        // Distance from the left end of the free part, as seen, to the left edge of the opening.
        const double freeLeft = data_.seenFromRight ? data_.spanStart : data_.length - data_.spanEnd;
        const double openLeft = data_.seenFromRight ? u0 : data_.length - u1;
        const double y = origin_.y() + 12.0;
        const QPointF a(origin_.x() + freeLeft * scale_, y);
        const QPointF b(origin_.x() + openLeft * scale_, y);
        painter.setPen(QPen(t.sheetInk(), 1.0));
        painter.drawLine(a, b);
        painter.drawLine(QPointF(a.x(), y - 3.0), QPointF(a.x(), y + 3.0));
        painter.drawLine(QPointF(b.x(), y - 3.0), QPointF(b.x(), y + 3.0));
        label(QPointF((a.x() + b.x()) / 2.0, y), tr("%1 m").arg(std::abs(openLeft - freeLeft), 0, 'f', 2));
    }
}

// Starts a pan on the middle button. The left button starts a resize on a handle, a move on an opening, or
// adds an opening while the Opening tool is active.
void WallFaceView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::MiddleButton) {
        panning_ = true;
        lastPan_ = event->pos();
        viewport()->setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && data_.valid && host_ != nullptr) {
        const QPoint view = event->pos();
        const QPointF face = toFace(QPointF(view));
        const int handle = handleAt(view);
        if (handle >= 0) {
            if (const WallViewOpening* opening = selectedOpening()) {
                drag_ = Drag::Resize;
                dragHandle_ = handle;
                dragId_ = opening->id.toStdString();
                dragStartBox_ = {opening->offset - opening->width / 2.0, opening->offset + opening->width / 2.0,
                                 opening->sill, opening->sill + opening->height};
                dragKey_ = host_->nextMergeKey();
            } else if (const WallViewCladding* zone = selectedCladding()) {
                drag_ = Drag::CladdingResize;
                dragHandle_ = handle;
                dragId_ = zone->id.toStdString();
                dragStartBox_ = {zone->start, zone->end, zone->bottom, zone->top};
                dragKey_ = host_->nextMergeKey();
            }
        } else if (editable() && host_->active() == ToolId::Opening) {
            addOpeningAt(face, event->modifiers());
        } else if (editable() && host_->active() == ToolId::Furniture) {
            openPickerAt(view, face);
        } else if (const WallViewItem* item = itemAt(face)) {
            host_->selection().set(SelectionKind::Item, item->id);
            if (editable()) {
                drag_ = Drag::Item;
                dragId_ = item->id.toStdString();
                itemGrabU_ = face.x() - item->offset;
                itemGrabV_ = face.y() - item->z;
                dragStartFace_ = face;
                dragStartView_ = view;
                dragKey_ = host_->nextMergeKey();
            }
        } else if (const WallViewOpening* opening = openingAt(face)) {
            host_->selection().set(SelectionKind::Opening, opening->id);
            if (editable()) {
                drag_ = Drag::Move;
                dragId_ = opening->id.toStdString();
                dragStartBox_ = {opening->offset - opening->width / 2.0, opening->offset + opening->width / 2.0,
                                 opening->sill, opening->sill + opening->height};
                dragStartFace_ = face;
                dragStartView_ = view;
                dragKey_ = host_->nextMergeKey();
            }
        } else if (const WallViewCladding* zone = claddingAt(face)) {
            host_->selection().set(SelectionKind::Cladding, zone->id);
            if (editable()) {
                drag_ = Drag::Cladding;
                dragId_ = zone->id.toStdString();
                dragStartBox_ = {zone->start, zone->end, zone->bottom, zone->top};
                dragStartFace_ = face;
                dragStartView_ = view;
                dragKey_ = host_->nextMergeKey();
            }
        }
        viewport()->update();
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

// Moves the face while a pan is in progress, drags the opening while the left button is held, and otherwise
// updates the hover.
void WallFaceView::mouseMoveEvent(QMouseEvent* event)
{
    if (panning_) {
        const QPoint d = event->pos() - lastPan_;
        lastPan_ = event->pos();
        if (!d.isNull()) {
            fitMode_ = false;
            origin_ += QPointF(d);
            viewport()->update();
        }
        event->accept();
        return;
    }
    if (drag_ != Drag::None && (event->buttons() & Qt::LeftButton)) {
        dragTo(event->pos(), event->modifiers());
        event->accept();
        return;
    }
    if (data_.valid && host_ != nullptr)
        updateHover(event->pos());
    QGraphicsView::mouseMoveEvent(event);
}

// Ends a pan or a drag. The merge key already made the drag one undo step.
void WallFaceView::mouseReleaseEvent(QMouseEvent* event)
{
    if (panning_ && event->button() == Qt::MiddleButton) {
        panning_ = false;
        viewport()->unsetCursor();
        event->accept();
        return;
    }
    if (drag_ != Drag::None && event->button() == Qt::LeftButton) {
        drag_ = Drag::None;
        dragHandle_ = -1;
        updateHover(event->pos());
        viewport()->update();
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}

// Home fits the whole face.
void WallFaceView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Home) {
        fit();
        event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}

// Keeps the face fitted after a resize while the user has not zoomed or panned.
void WallFaceView::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    if (fitMode_) {
        applyFit();
        viewport()->update();
    }
}

// Fits once the real size is known.
void WallFaceView::showEvent(QShowEvent* event)
{
    QGraphicsView::showEvent(event);
    if (fitMode_)
        applyFit();
}

// Takes keyboard focus when the mouse comes in, so Home works without a click.
void WallFaceView::enterEvent(QEnterEvent* event)
{
    QGraphicsView::enterEvent(event);
    if (host_ != nullptr && data_.valid)
        host_->showNotice(tr("Drag an opening or a cladding zone to move it, drag its edges to resize. Shift keeps it level. "
                             "Ctrl moves freely."));
    if (qobject_cast<QLineEdit*>(QApplication::focusWidget()) == nullptr)
        setFocus(Qt::MouseFocusReason);
}

// Drops the hover state when the pointer leaves.
void WallFaceView::leaveEvent(QEvent* event)
{
    QGraphicsView::leaveEvent(event);
    if (hoverHandle_ != -1) {
        hoverHandle_ = -1;
        handleFade_->setHover(false);
        viewport()->update();
    }
}

}
