#include "PlanCanvas.h"

#include "canvas/OpeningPaint.h"
#include "canvas/LightPaint.h"
#include "canvas/RailingPaint.h"
#include "canvas/StairPaint.h"
#include "building/ProblemMark.h"
#include "canvas/Compass.h"
#include "canvas/ZoomPill.h"
#include "theme/Theme.h"
#include "tools/Tool.h"

#include <plynth/core/PlanImage.h>

#include <QApplication>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QMimeData>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>
#include <QPixmap>
#include <QFontMetrics>
#include <QPolygonF>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
#include <filesystem>
#include <cmath>
#include <numbers>

namespace plynth::app {

namespace {

// The distance from a point to the segment between two others.
double distanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const QPointF ab = b - a;
    const double lengthSquared = ab.x() * ab.x() + ab.y() * ab.y();
    double t = 0.0;
    if (lengthSquared > 1e-12)
        t = std::clamp(((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / lengthSquared, 0.0, 1.0);
    const QPointF d = p - (a + ab * t);
    return std::hypot(d.x(), d.y());
}

// Finds a spot close to a wanted box where it fits inside the region and touches none of the obstacles. The wanted
// spot is tried first, then rings of growing size. A fine pass covers the near surroundings and a coarse pass,
// sized from the region, covers the rest, so the work has a fixed upper bound at any zoom.
// Returns false when there is no such spot.
bool findFreeSpot(const QRectF& want, const QPainterPath& region, const QVector<QPainterPath>& obstacles,
                  QRectF* result)
{
    constexpr double kFineStep = 6.0;
    constexpr int kMaxRings = 40;
    const QRectF regionBox = region.isEmpty() ? want.adjusted(-200, -200, 200, 200) : region.boundingRect();
    const double coarseStep = std::max(kFineStep, std::max(regionBox.width(), regionBox.height()) / kMaxRings);
    const double reach = coarseStep * kMaxRings;
    QVector<const QPainterPath*> near;
    for (const QPainterPath& obstacle : obstacles)
        if (obstacle.boundingRect().intersects(want.adjusted(-reach, -reach, reach, reach)))
            near.append(&obstacle);
    const auto fits = [&](const QRectF& box) {
        if (!region.isEmpty() && (!regionBox.contains(box) || !region.contains(box)))
            return false;
        for (const QPainterPath* obstacle : near)
            if (obstacle->intersects(box))
                return false;
        return true;
    };
    if (fits(want)) {
        *result = want;
        return true;
    }
    for (const double step : {kFineStep, coarseStep}) {
        for (int ring = 1; ring <= kMaxRings; ++ring) {
            QRectF best;
            double bestDistance = 1e300;
            for (int ix = -ring; ix <= ring; ++ix) {
                const bool edgeColumn = ix == -ring || ix == ring;
                for (int iy = -ring; iy <= ring; iy += edgeColumn ? 1 : 2 * ring) {
                    const double distance = std::hypot(ix * step, iy * step);
                    if (distance >= bestDistance)
                        continue;
                    const QRectF box = want.translated(ix * step, iy * step);
                    if (!fits(box))
                        continue;
                    best = box;
                    bestDistance = distance;
                }
            }
            if (bestDistance < 1e300) {
                *result = best;
                return true;
            }
        }
        if (coarseStep <= kFineStep)
            break;
    }
    return false;
}

constexpr double kMinZoom = 0.02;
constexpr double kMaxZoom = 32.0;
constexpr double kStep = 1.25;
constexpr double kNotch = 120.0;
constexpr double kSmoothBelow = 4.0;

}

// Sets up the scene, hides the scroll bars and lets the view take keyboard focus.
PlanCanvas::PlanCanvas(QWidget* parent)
    : QGraphicsView(parent), scene_(new QGraphicsScene(this))
{
    setScene(scene_);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTransformationAnchor(QGraphicsView::NoAnchor);
    setResizeAnchor(QGraphicsView::NoAnchor);
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setDragMode(QGraphicsView::NoDrag);
    setMouseTracking(true);
    compass_ = new Compass(viewport());
    compass_->resize(compass_->sizeHint());
    zoomPill_ = new ZoomPill(viewport());
    zoomPill_->resize(zoomPill_->sizeHint());
    zoomPill_->hide();
    connect(zoomPill_, &ZoomPill::zoomOutRequested, this, &PlanCanvas::zoomOut);
    connect(zoomPill_, &ZoomPill::zoomInRequested, this, &PlanCanvas::zoomIn);
    connect(zoomPill_, &ZoomPill::fitRequested, this, &PlanCanvas::fitToWindow);
    connect(this, &PlanCanvas::zoomChanged, zoomPill_, &ZoomPill::setZoom);
    placeCompass();
    viewport()->setMouseTracking(true);
    setToolTip(tr("Plan sheet. Wheel zooms at the cursor. Middle drag or Space and drag pans."));
    emptyText_ = defaultEmptyText();
    updateCursor();
}

// Shows a new image on the sheet and fits it to the window.
void PlanCanvas::setImage(const QImage& image)
{
    blankSheet_ = false;
    if (pixmapItem_ != nullptr) {
        scene_->removeItem(pixmapItem_);
        delete pixmapItem_;
        pixmapItem_ = nullptr;
    }
    if (image.isNull()) {
        zoomPill_->hide();
        updateSceneRect();
        viewport()->update();
        return;
    }
    pixmapItem_ = scene_->addPixmap(QPixmap::fromImage(image));
    pixmapItem_->setPos(imageOffset_);
    pixmapItem_->setZValue(1);
    fitToWindow();
    zoomPill_->show();
    placeCompass();
}

// Shows a blank sheet in place of a plan image, for a floor without one. The rectangle is in scene units and
// gridStep is the length of one metre in scene units, for the faint grid. The view keeps its place when the
// sheet only grows, and fits again when it was fitted before.
void PlanCanvas::setBlankSheet(const QRectF& rect, double gridStep)
{
    const bool wasBlank = blankSheet_ && pixmapItem_ == nullptr;
    const bool same = wasBlank && rect == blankRect_ && gridStep == blankGridStep_;
    if (pixmapItem_ != nullptr) {
        scene_->removeItem(pixmapItem_);
        delete pixmapItem_;
        pixmapItem_ = nullptr;
    }
    blankSheet_ = true;
    blankRect_ = rect;
    blankGridStep_ = gridStep;
    if (same)
        return;
    zoomPill_->show();
    placeCompass();
    if (!wasBlank || fitMode_) {
        fitToWindow();
        return;
    }
    updateSceneRect();
    viewport()->update();
}

// The hint shown on an empty sheet when nothing else needs saying.
QString PlanCanvas::defaultEmptyText()
{
    return tr("Set a plan image with Ctrl+Shift+O or drop one here");
}

// Greys the sheet while the project is read only. The overlay stays on top at full strength.
void PlanCanvas::setDimmed(bool dimmed)
{
    dimmed_ = dimmed;
    viewport()->update();
}

// Replaces what is drawn over the plan image. Positions are in scene units. Where an opening cuts a wall the
// band is cut away, so the plan image shows through the gap.
void PlanCanvas::setOverlay(const OverlayData& overlay)
{
    overlay_ = overlay;
    if (overlay.blankSheet && !hasImage())
        setBlankSheet(overlay.blankSheetRect, overlay.blankGridStep);
    setImageOffset(overlay.imageOffset);
    QPainterPath gaps;
    for (const OverlayOpening& opening : overlay_.openings) {
        QPainterPath cut;
        cut.addPolygon(opening.footprint);
        cut.closeSubpath();
        gaps.addPath(cut);
    }
    if (!gaps.isEmpty())
        for (OverlayWall& wall : overlay_.walls) {
            wall.band = wall.band.subtracted(gaps);
            wall.outline = wall.outline.subtracted(gaps);
        }
    viewport()->update();
}

// Puts the plan image at an offset, keeping what the view shows where it is.
void PlanCanvas::setImageOffset(const QPointF& offset)
{
    if (offset == imageOffset_)
        return;
    imageOffset_ = offset;
    if (pixmapItem_ == nullptr)
        return;
    const QPointF centre = mapToScene(viewport()->rect().center());
    pixmapItem_->setPos(imageOffset_);
    updateSceneRect();
    centerOn(centre);
}

// Turns image alignment on or off.
void PlanCanvas::setAlignMode(bool on)
{
    if (alignMode_ == on)
        return;
    alignMode_ = on;
    aligning_ = false;
    updateCursor();
    viewport()->update();
}

// Replaces the detection preview. Positions are in scene units.
void PlanCanvas::setProposals(const ProposalOverlay& proposals)
{
    proposals_ = proposals;
    viewport()->update();
}

// Replaces the build problem markers.
void PlanCanvas::setProblems(const QVector<ProblemMarker>& markers)
{
    problems_ = markers;
    viewport()->update();
}

// Shows or hides the build problem markers.
void PlanCanvas::setProblemsShown(bool shown)
{
    problemsShown_ = shown;
    viewport()->update();
}

// Keeps the top view of the building and where it goes on the plan.
void PlanCanvas::setBuilding3d(const QImage& image, const QRectF& sceneRect)
{
    building3d_ = image;
    building3dRect_ = sceneRect;
    viewport()->update();
}

// Shows or hides the top view of the building.
void PlanCanvas::setBuilding3dShown(bool shown)
{
    building3dShown_ = shown;
    viewport()->update();
}

// Says which item is drawn in the selection color.
void PlanCanvas::setSelection(SelectionKind kind, const QString& id)
{
    selectionKind_ = kind;
    selectionId_ = id;
    viewport()->update();
}

// Sets which objects are drawn selected, the whole set of a many selection.
void PlanCanvas::setSelectionSet(const QList<SelectionEntry>& entries)
{
    selectionSet_ = entries;
    viewport()->update();
}

// Says whether an object is the primary selection or in the selected set.
bool PlanCanvas::isSelected(SelectionKind kind, const QString& id) const
{
    if (kind == SelectionKind::None || id.isEmpty()) {
        return false;
    }
    if (kind == selectionKind_ && id == selectionId_) {
        return true;
    }
    return selectionSet_.contains(SelectionEntry{kind, id});
}

// Sets the grid step in scene units. 0 hides the grid.
void PlanCanvas::setGridStep(double scenePixels)
{
    gridStep_ = scenePixels;
    viewport()->update();
}

// Gives the mouse, keys and previews to a tool.
void PlanCanvas::setTool(Tool* tool)
{
    tool_ = tool;
    updateCursor();
    viewport()->update();
}

// Where a scene position is in the pixels of the canvas.
QPointF PlanCanvas::sceneToView(const QPointF& scene) const
{
    return mapFromScene(scene);
}

// Sets the line shown in the middle of the empty sheet. Empty text brings back the hint.
void PlanCanvas::setEmptyText(const QString& text)
{
    emptyText_ = text.isEmpty() ? defaultEmptyText() : text;
    viewport()->update();
}

// Removes the image and shows the empty state.
void PlanCanvas::clearImage()
{
    setImage(QImage());
    blankSheet_ = false;
    emit zoomChanged(zoom_);
}

// Zooms in one step around the centre of the view.
void PlanCanvas::zoomIn()
{
    if (!hasSheet())
        return;
    fitMode_ = false;
    setZoomAt(zoom_ * kStep, viewport()->rect().center());
}

// Zooms out one step around the centre of the view.
void PlanCanvas::zoomOut()
{
    if (!hasSheet())
        return;
    fitMode_ = false;
    setZoomAt(zoom_ / kStep, viewport()->rect().center());
}

// Fits the whole sheet in the window and keeps it fitted while the window is resized.
void PlanCanvas::fitToWindow()
{
    if (!hasSheet())
        return;
    fitMode_ = true;
    applyFit();
}

// Shows the image at 100 percent around the centre of the view.
void PlanCanvas::actualSize()
{
    if (!hasSheet())
        return;
    fitMode_ = false;
    setZoomAt(1.0, viewport()->rect().center());
}

// Works out the zoom that shows the image and its padding, and centres it.
void PlanCanvas::applyFit()
{
    const int pad = Theme::instance().sheetPadding();
    const QRectF img = imageRect();
    const double availW = std::max(1, viewport()->width() - 2 * pad);
    const double availH = std::max(1, viewport()->height() - 2 * pad);
    const double z = std::clamp(std::min(availW / img.width(), availH / img.height()), kMinZoom, kMaxZoom);
    zoom_ = z;
    resetTransform();
    scale(zoom_, zoom_);
    updateSceneRect();
    centerOn(img.center());
    if (pixmapItem_ != nullptr)
        pixmapItem_->setTransformationMode(zoom_ >= kSmoothBelow ? Qt::FastTransformation
                                                                 : Qt::SmoothTransformation);
    viewport()->update();
    emit zoomChanged(zoom_);
}

// Changes the zoom so the scene point under the anchor stays under the anchor.
void PlanCanvas::setZoomAt(double zoom, const QPoint& viewportAnchor)
{
    const double z = std::clamp(zoom, kMinZoom, kMaxZoom);
    const QPointF scenePoint = mapToScene(viewportAnchor);
    zoom_ = z;
    resetTransform();
    scale(zoom_, zoom_);
    updateSceneRect();
    const QPoint now = mapFromScene(scenePoint);
    const QPoint delta = now - viewportAnchor;
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() + delta.y());
    if (pixmapItem_ != nullptr)
        pixmapItem_->setTransformationMode(zoom_ >= kSmoothBelow ? Qt::FastTransformation
                                                                 : Qt::SmoothTransformation);
    viewport()->update();
    emit zoomChanged(zoom_);
}

// The image rectangle in scene units, or an empty rectangle with no image.
QRectF PlanCanvas::imageRect() const
{
    if (pixmapItem_ == nullptr)
        return blankSheet_ ? blankRect_ : QRectF();
    return QRectF(imageOffset_, QSizeF(pixmapItem_->pixmap().size()));
}

// Grows the scene around the image so it can be pushed partly off screen but never lost.
void PlanCanvas::updateSceneRect()
{
    if (!hasSheet()) {
        setSceneRect(QRectF());
        return;
    }
    const double margin = std::max(viewport()->width(), viewport()->height()) / zoom_;
    setSceneRect(imageRect().adjusted(-margin, -margin, margin, margin));
}

// Paints the canvas with its faint dots and the paper sheet with its shadow and hairline border.
void PlanCanvas::drawBackground(QPainter* painter, const QRectF& rect)
{
    const Theme& t = Theme::instance();
    painter->fillRect(rect, t.canvas());
    if (!hasSheet())
        return;

    const QRect img = mapFromScene(imageRect()).boundingRect();
    const int pad = t.sheetPadding();
    const QRect sheet = img.adjusted(-pad, -pad, pad, pad);
    painter->save();
    painter->resetTransform();

    const int step = std::max(1, t.canvasDotStep());
    const QRect visible = viewport()->rect();
    painter->setPen(QPen(t.canvasDot(), 1));
    for (int y = visible.top() - visible.top() % step; y <= visible.bottom(); y += step)
        for (int x = visible.left() - visible.left() % step; x <= visible.right(); x += step)
            if (!sheet.contains(x, y))
                painter->drawPoint(x, y);

    const plynth::app::Shadow shadow = t.shadow(Elevation::Sheet);
    const int spread = shadow.blur / 2;
    const int layers = std::max(1, spread / 2);
    painter->setPen(Qt::NoPen);
    for (int i = layers; i >= 1; --i) {
        QColor layer = shadow.color;
        layer.setAlphaF(shadow.color.alphaF() / (layers * 2.0));
        const int grow = spread * i / layers;
        painter->setBrush(layer);
        painter->drawRoundedRect(sheet.adjusted(-grow, -grow, grow, grow).translated(0, shadow.offsetY / 2),
                                 grow, grow);
    }

    painter->fillRect(sheet, t.sheet());
    if (pixmapItem_ == nullptr && blankGridStep_ > 0.0 && blankGridStep_ * zoom_ >= 8.0) {
        QColor line = t.sheetInk();
        line.setAlpha(t.roomFillAlpha());
        painter->setPen(QPen(line, 1));
        const QRectF area = imageRect();
        for (double x = std::ceil(area.left() / blankGridStep_) * blankGridStep_; x <= area.right(); x += blankGridStep_) {
            const int vx = mapFromScene(QPointF(x, area.top())).x();
            painter->drawLine(vx, img.top(), vx, img.bottom());
        }
        for (double y = std::ceil(area.top() / blankGridStep_) * blankGridStep_; y <= area.bottom(); y += blankGridStep_) {
            const int vy = mapFromScene(QPointF(area.left(), y)).y();
            painter->drawLine(img.left(), vy, img.right(), vy);
        }
    }
    painter->restore();
}

// Paints the hint line in the middle of the view when no image is loaded.
void PlanCanvas::drawForeground(QPainter* painter, const QRectF& rect)
{
    Q_UNUSED(rect);
    const Theme& t = Theme::instance();
    if (hasSheet()) {
        if (dimmed_) {
            QColor dim = t.canvas();
            dim.setAlpha(t.readOnlyDim());
            const int pad = t.sheetPadding();
            painter->save();
            painter->resetTransform();
            painter->fillRect(mapFromScene(imageRect()).boundingRect().adjusted(-pad, -pad, pad, pad), dim);
            painter->restore();
        }
        paintOverlay(painter);
        return;
    }
    painter->save();
    painter->resetTransform();
    painter->setPen(t.muted());
    painter->setFont(t.uiFont(t.sizeNormal()));
    painter->drawText(viewport()->rect(), Qt::AlignCenter,
                      emptyText_);
    painter->restore();
}

// Paints grid, rooms, walls, points, labels, the selection and the tool previews, in that order.
void PlanCanvas::paintOverlay(QPainter* painter)
{
    const Theme& t = Theme::instance();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (building3dShown_ && !building3d_.isNull()) {
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->setOpacity(t.overlay3dOpacity());
        painter->drawImage(building3dRect_, building3d_);
        painter->restore();
    }

    if (gridStep_ > 0.0 && gridStep_ * zoom_ >= 8.0) {
        const QRectF img = imageRect();
        painter->setRenderHint(QPainter::Antialiasing, false);
        QColor gridColor = t.sheetInk();
        gridColor.setAlpha(t.roomFillAlpha());
        painter->setPen(QPen(gridColor, 0));
        for (double x = std::ceil(img.left() / gridStep_) * gridStep_; x <= img.right(); x += gridStep_)
            painter->drawLine(QPointF(x, img.top()), QPointF(x, img.bottom()));
        for (double y = std::ceil(img.top() / gridStep_) * gridStep_; y <= img.bottom(); y += gridStep_)
            painter->drawLine(QPointF(img.left(), y), QPointF(img.right(), y));
        painter->setRenderHint(QPainter::Antialiasing, true);
    }

    if (!overlay_.below.isEmpty()) {
        painter->setPen(Qt::NoPen);
        QColor faint = t.sheetInk();
        faint.setAlphaF(t.floorBelowOpacity());
        painter->setBrush(faint);
        painter->drawPath(overlay_.below);
    }

    paintRoofHatch(painter);
    paintDecks(painter);
    paintStairCores(painter);
    paintCanopies(painter);
    paintSiteSurfaces(painter);

    QColor roomFill = t.planRoom();
    roomFill.setAlpha(t.overlayAlpha());
    painter->setPen(Qt::NoPen);
    painter->setBrush(roomFill);
    for (const OverlayRoom& room : overlay_.rooms)
        if (!(selectionKind_ == SelectionKind::Room && room.id == selectionId_))
            painter->drawPath(room.floor);

    QColor blue = t.planLine();
    blue.setAlpha(t.overlayAlpha());
    painter->setBrush(blue);
    for (const OverlayWall& wall : overlay_.walls)
        painter->drawPath(wall.outline);
    {
        QPen topPen(t.planLine(), 1.0, Qt::DashLine);
        topPen.setCosmetic(true);
        painter->setPen(topPen);
        painter->setBrush(Qt::NoBrush);
        for (const OverlayWall& wall : overlay_.walls)
            if (!wall.top.isEmpty())
                painter->drawPath(wall.top);
        painter->setPen(Qt::NoPen);
    }

    if (selectionKind_ == SelectionKind::Room) {
        QColor amberFill = t.planSelection();
        amberFill.setAlpha(t.roomFillAlpha());
        QPen outline(t.planSelection());
        outline.setCosmetic(true);
        outline.setWidth(2);
        for (const OverlayRoom& room : overlay_.rooms) {
            if (room.id != selectionId_)
                continue;
            painter->setPen(Qt::NoPen);
            painter->setBrush(amberFill);
            painter->drawPath(room.floor);
            painter->setPen(outline);
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(room.floor);
        }
    }
    if (selectionKind_ == SelectionKind::Wall) {
        QColor amber = t.planSelection();
        amber.setAlpha(230);
        painter->setPen(Qt::NoPen);
        painter->setBrush(amber);
        for (const OverlayWall& wall : overlay_.walls)
            if (wall.id == selectionId_)
                painter->drawPath(wall.outline);
    }
    paintOverhang(painter);
    paintGalleryOpening(painter);

    painter->resetTransform();
    paintSiteLines(painter);
    {
        const QTransform view = viewportTransform();
        for (const OverlayStair& stair : overlay_.arriving)
            paintArrivingStair(*painter, stair, view);
        for (const OverlayStair& stair : overlay_.stairs)
            if (!(selectionKind_ == SelectionKind::Stair && stair.id == selectionId_))
                paintStair(*painter, stair, view, StairLook::Normal);
        for (const OverlayStair& stair : overlay_.stairs)
            if (selectionKind_ == SelectionKind::Stair && stair.id == selectionId_)
                paintStair(*painter, stair, view, StairLook::Selected);
    }
    paintItems(painter);
    {
        const QTransform view = viewportTransform();
        OpeningPaintStyle style;
        style.gap = false;
        style.outlineColor = t.planSelection();
        for (const OverlayOpening& opening : overlay_.openings) {
            const bool selected = selectionKind_ == SelectionKind::Opening && opening.id == selectionId_;
            style.line = selected ? t.planSelection() : t.planLine();
            style.dashedFootprint = opening.problem;
            paintOpening(*painter, opening, view, style);
        }
    }
    painter->setPen(Qt::NoPen);
    painter->setBrush(t.planLine());
    const double radius = t.pointDot() / 2.0;
    for (const OverlayPoint& point : overlay_.points)
        painter->drawEllipse(QPointF(mapFromScene(point.position)), radius, radius);

    paintLightStrips(painter);
    paintRailings(painter);
    paintPergolas(painter);
    paintSlatScreens(painter);
    paintDecals(painter);
    paintShells(painter);
    paintColumns(painter);
    paintAwnings(painter);
    paintBands(painter);
    paintBayWindows(painter);
    paintDormers(painter);
    paintLights(painter);
    paintDeckLabels(painter);
    paintLabels(painter);
    paintRoofLabels(painter);
    paintCanopyMarks(painter);

    if (selectionKind_ == SelectionKind::Point) {
        for (const OverlayPoint& point : overlay_.points) {
            if (point.id != selectionId_)
                continue;
            const QPointF at = mapFromScene(point.position);
            painter->setPen(Qt::NoPen);
            painter->setBrush(t.planSelection());
            painter->drawEllipse(at, radius, radius);
            painter->setPen(QPen(t.planSelection(), 2));
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(at, radius + 4, radius + 4);
        }
    }

    paintProposals(painter);
    paintProblems(painter);

    if (tool_ != nullptr)
        tool_->paint(*painter);
    painter->restore();
}

// The box of a problem marker in canvas pixels: the triangle stands on the object's position.
static QRectF markerBox(const QPointF& at, int side)
{
    return QRectF(at.x() - side / 2.0, at.y() - side - 2.0, side, side);
}

// Paints one amber triangle on every problem of the last build: filled for an error, an outline for a warning.
void PlanCanvas::paintProblems(QPainter* painter)
{
    if (!problemsShown_)
        return;
    const Theme& t = Theme::instance();
    for (const ProblemMarker& marker : problems_)
        paintProblemMark(*painter, markerBox(mapFromScene(marker.position), t.problemMarker()), marker.error,
                         t.planSelection(), 1.6);
}

// Shows or hides the roof sections.
void PlanCanvas::setRoofSectionsShown(bool shown)
{
    if (roofsShown_ == shown)
        return;
    roofsShown_ = shown;
    viewport()->update();
}

// The id of the roof section holding a scene point.
QString PlanCanvas::roofAt(const QPointF& scene) const
{
    for (const OverlayRoof& roof : overlay_.roofs)
        if (roof.area.contains(scene))
            return roof.id;
    return QString();
}

// Whether a scene point is over something the Select tool picks before a roof section: a wall, an opening, an
// item, a stair, a light, a dormer or a point.
bool PlanCanvas::overRoofCover(const QPointF& scene) const
{
    for (const OverlayWall& wall : overlay_.walls)
        if (wall.band.contains(scene))
            return true;
    for (const OverlayOpening& opening : overlay_.openings)
        if (opening.footprint.containsPoint(scene, Qt::OddEvenFill))
            return true;
    for (const OverlayItem& item : overlay_.items)
        if (item.footprint.containsPoint(scene, Qt::OddEvenFill))
            return true;
    if (!stairAt(scene).isEmpty() || !lightAt(scene).isEmpty() || !lightStripAt(scene).isEmpty() ||
        !canopyAt(scene).isEmpty() || !deckAt(scene).isEmpty() || !railingAt(scene).isEmpty() ||
        !dormerAt(scene).isEmpty() || !siteLineAt(scene).isEmpty() || !slatScreenAt(scene).isEmpty() ||
        !shellAt(scene).isEmpty() || !columnAt(scene).isEmpty() ||
        !awningAt(scene).isEmpty() || !bayWindowAt(scene).isEmpty())
        return true;
    const double radius = Theme::instance().pointDot() / zoom_;
    for (const OverlayPoint& point : overlay_.points)
        if (std::hypot(point.position.x() - scene.x(), point.position.y() - scene.y()) <= radius)
            return true;
    return false;
}

// Paints the fill, hatch and outline of every roof section, amber for the selected one. Drawn under the rooms
// and walls.
void PlanCanvas::paintRoofHatch(QPainter* painter)
{
    if (!roofsVisible() || overlay_.roofs.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const double step = t.unit() * 2.0;
    painter->save();
    painter->resetTransform();
    for (const OverlayRoof& roof : overlay_.roofs) {
        const bool selected = selectionKind_ == SelectionKind::RoofSection && roof.id == selectionId_;
        const QColor accent = selected ? t.planSelection() : t.planLine();
        const QPainterPath area = view.map(roof.area);
        QColor fill = accent;
        fill.setAlpha(static_cast<int>(std::lround(t.roofAreaOpacity() * 255.0 * (selected ? 2.0 : 1.0))));
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawPath(area);
        const QRectF box = area.boundingRect();
        QColor line = accent;
        line.setAlpha(selected ? 200 : t.overlayAlpha());
        painter->save();
        painter->setClipPath(area);
        painter->setPen(QPen(line, 1.0));
        for (double x = box.left() - box.height(); x < box.right(); x += step)
            painter->drawLine(QPointF(x, box.bottom()), QPointF(x + box.height(), box.top()));
        painter->restore();
        painter->setPen(QPen(accent, selected ? 2.0 : 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(area);
    }
    painter->restore();
}

// Paints the label chip and the direction arrow of every roof section.
void PlanCanvas::paintRoofLabels(QPainter* painter)
{
    if (!roofsVisible())
        return;
    const Theme& t = Theme::instance();
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetrics metrics(font);
    QVector<QPainterPath> walls;
    bool wallsBuilt = false;
    for (const OverlayRoof& roof : overlay_.roofs) {
        const bool selected = selectionKind_ == SelectionKind::RoofSection && roof.id == selectionId_;
        const QColor accent = selected ? t.planSelection() : t.planLine();
        if (roof.arrow) {
            const QPointF from = mapFromScene(roof.arrowFrom);
            const QPointF to = mapFromScene(roof.arrowTo);
            const double length = std::hypot(to.x() - from.x(), to.y() - from.y());
            if (length > 1.0) {
                const QPointF direction = (to - from) / length;
                const QPointF side(-direction.y(), direction.x());
                const double head = t.unit() * 3.0;
                painter->setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap));
                painter->drawLine(from, to);
                painter->setPen(Qt::NoPen);
                painter->setBrush(accent);
                QPolygonF tip;
                tip << to << to - direction * head + side * (head / 2.0) << to - direction * head - side * (head / 2.0);
                painter->drawPolygon(tip);
                if (roof.ridge) {
                    QPolygonF tail;
                    tail << from << from + direction * head + side * (head / 2.0)
                         << from + direction * head - side * (head / 2.0);
                    painter->drawPolygon(tail);
                }
            }
        }
        if (roof.label.isEmpty())
            continue;
        const int pad = t.unit();
        QRectF pill(0, 0, metrics.horizontalAdvance(roof.label) + pad * 2.0, metrics.height() + pad);
        pill.moveCenter(mapFromScene(roof.labelPoint));
        if (!QRectF(viewport()->rect().adjusted(-200, -200, 200, 200)).intersects(pill))
            continue;
        if (!wallsBuilt) {
            for (const OverlayWall& wall : overlay_.walls)
                walls.append(mapFromScene(wall.band));
            wallsBuilt = true;
        }
        QRectF clear;
        if (findFreeSpot(pill, mapFromScene(roof.area), walls, &clear))
            pill = clear;
        QColor backing = t.sheet();
        backing.setAlpha(230);
        painter->setPen(QPen(accent, 1.0));
        painter->setBrush(backing);
        painter->drawRoundedRect(pill, t.radius(), t.radius());
        painter->setFont(font);
        painter->setPen(t.sheetInk());
        painter->drawText(pill, Qt::AlignCenter, roof.label);
    }
}

// The id of the light marker under a scene point. The one drawn last wins.
QString PlanCanvas::lightAt(const QPointF& scene) const
{
    const QPointF view = mapFromScene(scene);
    const double reach = Theme::instance().lightMarker() / 2.0 + 3.0;
    for (int i = static_cast<int>(overlay_.lights.size()) - 1; i >= 0; --i) {
        const QPointF d = QPointF(mapFromScene(overlay_.lights[i].position)) - view;
        if (std::hypot(d.x(), d.y()) <= reach)
            return overlay_.lights[i].id;
    }
    return QString();
}

// Paints every light marker of the shown floor in canvas pixels, the selected one amber.
void PlanCanvas::paintLights(QPainter* painter)
{
    const Theme& t = Theme::instance();
    for (const OverlayLight& light : overlay_.lights) {
        const bool selected = selectionKind_ == SelectionKind::Light && light.id == selectionId_;
        paintLightMarker(*painter, QPointF(mapFromScene(light.position)), light.kind,
                         selected ? t.planSelection() : t.planLine(), t.sheet(), selected);
    }
}

// The id of the light strip whose line passes within its glow of a scene point. The one drawn last wins.
QString PlanCanvas::lightStripAt(const QPointF& scene) const
{
    const QPointF view = mapFromScene(scene);
    const double reach = Theme::instance().stripGlow() / 2.0 + 3.0;
    for (int i = static_cast<int>(overlay_.lightStrips.size()) - 1; i >= 0; --i)
        for (const QPolygonF& piece : overlay_.lightStrips[i].pieces)
            for (qsizetype k = 1; k < piece.size(); ++k)
                if (distanceToSegment(view, QPointF(mapFromScene(piece[k - 1])), QPointF(mapFromScene(piece[k]))) <= reach)
                    return overlay_.lightStrips[i].id;
    return QString();
}

// The index of the point of a light strip whose handle holds a scene point.
int PlanCanvas::lightStripPointAt(const QString& id, const QPointF& scene) const
{
    const QPointF view = mapFromScene(scene);
    const double reach = Theme::instance().handleSize() / 2.0 + 3.0;
    for (const OverlayLightStrip& strip : overlay_.lightStrips) {
        if (strip.id != id)
            continue;
        for (qsizetype k = strip.points.size() - 1; k >= 0; --k) {
            const QPointF d = QPointF(mapFromScene(strip.points[k])) - view;
            if (std::abs(d.x()) <= reach && std::abs(d.y()) <= reach)
                return static_cast<int>(k);
        }
    }
    return -1;
}

// Paints every light strip of the shown floor in canvas pixels, the selected one last and amber.
void PlanCanvas::paintLightStrips(QPainter* painter)
{
    const auto paintOne = [this, painter](const OverlayLightStrip& strip, bool selected) {
        QVector<QPolygonF> pieces;
        for (const QPolygonF& piece : strip.pieces) {
            QPolygonF view;
            for (const QPointF& point : piece)
                view << QPointF(mapFromScene(point));
            pieces.append(view);
        }
        QPolygonF points;
        for (const QPointF& point : strip.points)
            points << QPointF(mapFromScene(point));
        paintLightStrip(*painter, pieces, points, strip.id, selected, strip.problem);
    };
    for (const OverlayLightStrip& strip : overlay_.lightStrips)
        if (!(selectionKind_ == SelectionKind::LightStrip && strip.id == selectionId_))
            paintOne(strip, false);
    for (const OverlayLightStrip& strip : overlay_.lightStrips)
        if (selectionKind_ == SelectionKind::LightStrip && strip.id == selectionId_)
            paintOne(strip, true);
}

// The id of the deck whose outline holds a scene point. The one drawn last wins.
QString PlanCanvas::deckAt(const QPointF& scene) const
{
    for (int i = static_cast<int>(overlay_.decks.size()) - 1; i >= 0; --i)
        if (overlay_.decks[i].outline.containsPoint(scene, Qt::OddEvenFill))
            return overlay_.decks[i].id;
    return QString();
}

// Paints the stair cores that run through the shown floor: a faint fill, a solid outline and the edge that has the
// door drawn as a gap.
void PlanCanvas::paintStairCores(QPainter* painter)
{
    if (overlay_.stairCores.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    painter->save();
    painter->resetTransform();
    for (const OverlayStairCore& core : overlay_.stairCores) {
        const QPolygonF outline = view.map(core.outline);
        QPainterPath area;
        area.addPolygon(outline);
        area.closeSubpath();
        QColor fill = t.planLine();
        fill.setAlpha(36);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawPath(area);
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(t.planLine(), 2.0));
        for (int i = 0; i < outline.size(); ++i) {
            if (i == core.doorEdge)
                continue;
            painter->drawLine(outline[i], outline[(i + 1) % outline.size()]);
        }
        if (core.doorEdge >= 0 && core.doorEdge < outline.size()) {
            painter->setPen(QPen(t.planLine(), 1.0, Qt::DashLine));
            painter->drawLine(outline[core.doorEdge], outline[(core.doorEdge + 1) % outline.size()]);
        }
        painter->setPen(t.planLine());
        painter->setFont(t.uiFont(t.sizeSmall()));
        painter->drawText(outline.boundingRect().center() - QPointF(8.0, 0.0), core.id);
    }
    painter->restore();
}

// Paints every deck of the shown floor as a faint fill with board lines along its longest edge and an outline,
// the selected one amber and one with a problem dashed. Drawn under the rooms and walls.
void PlanCanvas::paintDecks(QPainter* painter)
{
    if (overlay_.decks.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const double step = std::max(2, t.deckBoardStep());
    painter->save();
    painter->resetTransform();
    for (const OverlayDeck& deck : overlay_.decks) {
        const bool selected = selectionKind_ == SelectionKind::Deck && deck.id == selectionId_;
        const QColor accent = selected ? t.planSelection() : t.planLine();
        const QPolygonF outline = view.map(deck.outline);
        QPainterPath area;
        area.addPolygon(outline);
        area.closeSubpath();
        QColor fill = accent;
        const double opacity = std::min(1.0, t.deckAreaOpacity() * (selected ? 2.0 : 1.0));
        fill.setAlpha(static_cast<int>(std::lround(opacity * 255.0)));
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawPath(area);

        QPointF along = view.map(deck.boards) - view.map(QPointF(0.0, 0.0));
        const double length = std::hypot(along.x(), along.y());
        along = length > 1e-9 ? along / length : QPointF(1.0, 0.0);
        const QPointF across(-along.y(), along.x());
        const QRectF box = outline.boundingRect();
        const QPointF centre = box.center();
        const double reach = std::hypot(box.width(), box.height()) / 2.0 + step;
        QColor line = accent;
        line.setAlpha(selected ? 200 : t.overlayAlpha());
        painter->save();
        painter->setClipPath(area);
        painter->setPen(QPen(line, 1.0));
        for (double d = -reach; d <= reach; d += step) {
            const QPointF mid = centre + across * d;
            painter->drawLine(mid - along * reach, mid + along * reach);
        }
        painter->restore();

        QPen edge(accent, selected ? 2.0 : 1.0);
        if (deck.problem)
            edge.setDashPattern({static_cast<qreal>(t.proposalDash()), static_cast<qreal>(t.proposalDash())});
        painter->setPen(edge);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(area);
    }
    painter->restore();
}

// Paints the id of every deck in a small chip inside it, in canvas pixels.
void PlanCanvas::paintDeckLabels(QPainter* painter)
{
    const Theme& t = Theme::instance();
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetrics metrics(font);
    const int pad = t.unit();
    for (const OverlayDeck& deck : overlay_.decks) {
        const bool selected = selectionKind_ == SelectionKind::Deck && deck.id == selectionId_;
        QRectF pill(0, 0, metrics.horizontalAdvance(deck.id) + pad * 2.0, metrics.height() + pad);
        pill.moveCenter(mapFromScene(deck.labelPoint));
        const QRectF shown = mapFromScene(deck.outline).boundingRect();
        if (pill.width() > shown.width() || pill.height() > shown.height())
            continue;
        QColor backing = t.sheet();
        backing.setAlpha(230);
        painter->setPen(QPen(selected ? t.planSelection() : t.planLine(), 1.0));
        painter->setBrush(backing);
        painter->drawRoundedRect(pill, t.radius(), t.radius());
        painter->setFont(font);
        painter->setPen(t.sheetInk());
        painter->drawText(pill, Qt::AlignCenter, deck.id);
    }
}

// The id of the railing whose line passes within a few pixels of a scene point. The one drawn last wins.
QString PlanCanvas::railingAt(const QPointF& scene) const
{
    const QPointF view = mapFromScene(scene);
    const Theme& t = Theme::instance();
    const double reach = std::max<double>(t.railingPost(), t.railingGlassGap() + t.railingLine()) / 2.0 + 3.0;
    const auto closeTo = [&](const QPointF& a, const QPointF& b) {
        const QPointF ab = b - a;
        const double lengthSquared = ab.x() * ab.x() + ab.y() * ab.y();
        double along = 0.0;
        if (lengthSquared > 1e-12)
            along = std::clamp(((view.x() - a.x()) * ab.x() + (view.y() - a.y()) * ab.y()) / lengthSquared, 0.0, 1.0);
        const QPointF d = view - (a + ab * along);
        return std::hypot(d.x(), d.y()) <= reach;
    };
    for (int i = static_cast<int>(overlay_.railings.size()) - 1; i >= 0; --i) {
        const QPolygonF& line = overlay_.railings[i].line;
        for (qsizetype k = 1; k < line.size(); ++k)
            if (closeTo(QPointF(mapFromScene(line[k - 1])), QPointF(mapFromScene(line[k]))))
                return overlay_.railings[i].id;
    }
    return QString();
}

// The index of the point of a railing whose handle holds a scene point.
int PlanCanvas::railingPointAt(const QString& id, const QPointF& scene) const
{
    const QPointF view = mapFromScene(scene);
    const double reach = Theme::instance().handleSize() / 2.0 + 3.0;
    for (const OverlayRailing& railing : overlay_.railings) {
        if (railing.id != id)
            continue;
        for (qsizetype k = railing.points.size() - 1; k >= 0; --k) {
            const QPointF d = QPointF(mapFromScene(railing.points[k])) - view;
            if (std::abs(d.x()) <= reach && std::abs(d.y()) <= reach)
                return static_cast<int>(k);
        }
    }
    return -1;
}

// Paints every railing of the shown floor in canvas pixels, the selected one last and amber.
void PlanCanvas::paintRailings(QPainter* painter)
{
    const auto paintOne = [this, painter](const OverlayRailing& railing, bool selected) {
        QPolygonF line;
        for (const QPointF& point : railing.line)
            line << QPointF(mapFromScene(point));
        QPolygonF points;
        for (const QPointF& point : railing.points)
            points << QPointF(mapFromScene(point));
        QVector<QPointF> posts;
        for (const QPointF& post : railing.posts)
            posts << QPointF(mapFromScene(post));
        QVector<QLineF> joints;
        for (const QLineF& joint : railing.joints)
            joints << QLineF(QPointF(mapFromScene(joint.p1())), QPointF(mapFromScene(joint.p2())));
        paintRailing(*painter, line, points, posts, joints, railing.glass, railing.id, selected, railing.problem);
    };
    const auto isSelected = [this](const OverlayRailing& railing) {
        return selectionKind_ == SelectionKind::Railing && railing.id == selectionId_;
    };
    for (const OverlayRailing& railing : overlay_.railings)
        if (!isSelected(railing))
            paintOne(railing, false);
    for (const OverlayRailing& railing : overlay_.railings)
        if (isSelected(railing))
            paintOne(railing, true);
}

// True when the roof sections are drawn: when they are turned on, and while the Dormer tool is in use.
bool PlanCanvas::roofsVisible() const
{
    return roofsShown_ || (tool_ != nullptr && tool_->id() == ToolId::Dormer);
}

// The id of the dormer under a scene point: inside its cut, or near its front when it stands on no roof.
QString PlanCanvas::dormerAt(const QPointF& scene) const
{
    const QPointF view = mapFromScene(scene);
    const double reach = Theme::instance().lightMarker() / 2.0 + 3.0;
    for (int i = static_cast<int>(overlay_.dormers.size()) - 1; i >= 0; --i) {
        const OverlayDormer& entry = overlay_.dormers[i];
        if (!entry.footprint.isEmpty()) {
            if (entry.footprint.containsPoint(scene, Qt::OddEvenFill))
                return entry.id;
            continue;
        }
        const QPointF d = QPointF(mapFromScene(entry.front)) - view;
        if (std::hypot(d.x(), d.y()) <= reach)
            return entry.id;
    }
    return QString();
}

// The id of the slat screen whose footprint holds a scene point, within a few pixels. The one drawn last wins.
QString PlanCanvas::slatScreenAt(const QPointF& scene) const
{
    const double reach = 3.0 / zoom_;
    for (int i = static_cast<int>(overlay_.slatScreens.size()) - 1; i >= 0; --i) {
        const OverlaySlatScreen& entry = overlay_.slatScreens[i];
        if (!entry.area.boundingRect().adjusted(-reach, -reach, reach, reach).contains(scene))
            continue;
        if (entry.area.containsPoint(scene, Qt::OddEvenFill))
            return entry.id;
        for (const QPolygonF& slat : entry.slats)
            if (slat.boundingRect().adjusted(-reach, -reach, reach, reach).contains(scene))
                return entry.id;
    }
    return QString();
}

// The id of the shell whose outline edge lies under a scene point, within a few pixels. The one drawn last wins.
QString PlanCanvas::shellEdgeAt(const QPointF& scene) const
{
    const double reach = 4.0 / zoom_;
    for (int i = static_cast<int>(overlay_.shells.size()) - 1; i >= 0; --i) {
        const QPolygonF& ring = overlay_.shells[i].outline;
        if (ring.size() < 2 || !ring.boundingRect().adjusted(-reach, -reach, reach, reach).contains(scene))
            continue;
        for (int k = 0; k < ring.size(); ++k) {
            const QPointF a = ring[k];
            const QPointF b = ring[(k + 1) % ring.size()];
            const double dx = b.x() - a.x();
            const double dy = b.y() - a.y();
            const double len2 = dx * dx + dy * dy;
            const double along =
                len2 > 0.0 ? std::clamp(((scene.x() - a.x()) * dx + (scene.y() - a.y()) * dy) / len2, 0.0, 1.0) : 0.0;
            if (std::hypot(a.x() + dx * along - scene.x(), a.y() + dy * along - scene.y()) <= reach)
                return overlay_.shells[i].id;
        }
    }
    return QString();
}

// The id of the shell whose outline holds a scene point or whose edge is under it. The one drawn last wins.
QString PlanCanvas::shellAt(const QPointF& scene) const
{
    for (int i = static_cast<int>(overlay_.shells.size()) - 1; i >= 0; --i)
        if (overlay_.shells[i].outline.containsPoint(scene, Qt::OddEvenFill))
            return overlay_.shells[i].id;
    return shellEdgeAt(scene);
}

// The id of the pergola whose outline edge or post lies under a scene point, within a few pixels. The one drawn last
// wins. The inside of the outline is not a hit, so rooms and items under a pergola stay selectable.
QString PlanCanvas::pergolaAt(const QPointF& scene) const
{
    const double reach = 4.0 / zoom_;
    for (int i = static_cast<int>(overlay_.pergolas.size()) - 1; i >= 0; --i) {
        const OverlayPergola& entry = overlay_.pergolas[i];
        for (const QPointF& post : entry.posts)
            if (std::hypot(post.x() - scene.x(), post.y() - scene.y()) <= reach)
                return entry.id;
        const int count = static_cast<int>(entry.outline.size());
        for (int k = 0; k < count; ++k) {
            const QPointF a = entry.outline[k];
            const QPointF b = entry.outline[(k + 1) % count];
            const double dx = b.x() - a.x();
            const double dy = b.y() - a.y();
            const double len2 = dx * dx + dy * dy;
            double t = len2 > 1e-12 ? ((scene.x() - a.x()) * dx + (scene.y() - a.y()) * dy) / len2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            if (std::hypot(scene.x() - (a.x() + dx * t), scene.y() - (a.y() + dy * t)) <= reach)
                return entry.id;
        }
    }
    return QString();
}

// The id of the column whose foot holds a scene point, within a few pixels. The one drawn last wins.
QString PlanCanvas::columnAt(const QPointF& scene) const
{
    const double reach = 3.0 / zoom_;
    for (int i = static_cast<int>(overlay_.columns.size()) - 1; i >= 0; --i) {
        const OverlayColumn& entry = overlay_.columns[i];
        const QRectF box = entry.outline.isEmpty() ? QRectF(entry.centre, QSizeF(0, 0)) : entry.outline.boundingRect();
        if (box.adjusted(-reach, -reach, reach, reach).contains(scene))
            return entry.id;
    }
    return QString();
}

// The id of the band whose line passes within a few pixels of a scene point. The one drawn last wins.
QString PlanCanvas::bandAt(const QPointF& scene) const
{
    const double reach = 4.0 / zoom_;
    for (int i = static_cast<int>(overlay_.bands.size()) - 1; i >= 0; --i) {
        for (const QPolygonF& line : overlay_.bands[i].lines) {
            for (int k = 0; k + 1 < line.size(); ++k) {
                const double dx = line[k + 1].x() - line[k].x();
                const double dy = line[k + 1].y() - line[k].y();
                const double len2 = dx * dx + dy * dy;
                const double along =
                    len2 > 0.0 ? std::clamp(((scene.x() - line[k].x()) * dx + (scene.y() - line[k].y()) * dy) / len2, 0.0, 1.0)
                               : 0.0;
                const double nx = line[k].x() + dx * along;
                const double ny = line[k].y() + dy * along;
                if (std::hypot(scene.x() - nx, scene.y() - ny) <= reach)
                    return overlay_.bands[i].id;
            }
        }
    }
    return QString();
}

// Paints every pergola of the shown floor: a dashed outline, thin lines for the rafters and a dot at each post. The
// selected pergola is amber, and one with a problem has an amber dashed outline.
void PlanCanvas::paintPergolas(QPainter* painter)
{
    if (overlay_.pergolas.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlayPergola& entry : overlay_.pergolas) {
        const bool selected = selectionKind_ == SelectionKind::Pergola && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QPen thin(accent, 0.75);
        painter->setPen(thin);
        painter->setBrush(Qt::NoBrush);
        for (const QLineF& rafter : entry.rafters)
            painter->drawLine(view.map(rafter));
        QPen outline(accent, selected ? 1.5 : 1.0);
        outline.setDashPattern({dash, dash});
        painter->setPen(outline);
        painter->drawPolygon(view.map(entry.outline));
        painter->setPen(Qt::NoPen);
        painter->setBrush(accent);
        const double radius = t.pointDot() / 2.0;
        for (const QPointF& post : entry.posts)
            painter->drawEllipse(view.map(post), radius, radius);
    }
}

// Paints every column of the shown floor as a filled foot, the selected one amber and one with a problem dashed.
void PlanCanvas::paintColumns(QPainter* painter)
{
    if (overlay_.columns.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlayColumn& entry : overlay_.columns) {
        const bool selected = selectionKind_ == SelectionKind::Column && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha() * (selected ? 3 : 2));
        QPen pen(accent, selected ? 1.5 : 1.0);
        if (entry.problem && !selected)
            pen.setDashPattern({dash, dash});
        painter->setPen(pen);
        painter->setBrush(fill);
        if (entry.outline.isEmpty())
            painter->drawEllipse(view.map(entry.centre), 4.0, 4.0);
        else
            painter->drawPolygon(view.map(entry.outline));
    }
}

// Paints every band of the shown floor as a line along the outside of its walls, a cornice dashed, the selected one amber.
void PlanCanvas::paintBands(QPainter* painter)
{
    if (overlay_.bands.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlayBand& entry : overlay_.bands) {
        const bool selected = selectionKind_ == SelectionKind::Band && entry.id == selectionId_;
        QPen pen(selected ? t.planSelection() : t.planLine(), selected ? 2.5 : 2.0);
        if (entry.cornice)
            pen.setDashPattern({dash, dash});
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        for (const QPolygonF& line : entry.lines)
            painter->drawPolyline(view.map(line));
    }
}

// Paints every slat screen of the shown floor: each slat as a small filled box, the selected screen amber.
void PlanCanvas::paintSlatScreens(QPainter* painter)
{
    if (overlay_.slatScreens.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlaySlatScreen& entry : overlay_.slatScreens) {
        const bool selected = selectionKind_ == SelectionKind::SlatScreen && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha() * (selected ? 3 : 2));
        QPen pen(accent, selected ? 1.5 : 1.0);
        if (entry.problem && !selected)
            pen.setDashPattern({dash, dash});
        painter->setPen(pen);
        painter->setBrush(fill);
        for (const QPolygonF& slat : entry.slats)
            painter->drawPolygon(view.map(slat));
    }
}

// Paints every decal of the shown floor as a small filled shape: a strip on the wall face, or the turned rectangle on the
// floor, dashed for a ceiling decal and amber when its wall is gone.
void PlanCanvas::paintDecals(QPainter* painter)
{
    if (overlay_.decals.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlayDecal& entry : overlay_.decals) {
        const QColor accent = entry.problem ? t.planSelection() : t.planLine();
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha() * 2);
        QPen pen(accent, 1.0);
        if (entry.ceiling || entry.problem)
            pen.setDashPattern({dash, dash});
        painter->setPen(pen);
        painter->setBrush(fill);
        painter->drawPolygon(view.map(entry.shape));
    }
}

// Paints every shell of the shown floor: the foot outline with a light fill, a mark at its centre and, on the outline,
// a gap with two ticks for each door, a double line for each window and a dashed line for each plain hole. The
// selected shell is amber, and so is one with a problem.
void PlanCanvas::paintShells(QPainter* painter)
{
    if (overlay_.shells.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    const double tick = t.gap();
    const double arm = t.pointDot();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    for (const OverlayShell& entry : overlay_.shells) {
        const bool selected = selectionKind_ == SelectionKind::Shell && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha() * (selected ? 2 : 1));
        QPen outlinePen(accent, selected ? 2.0 : 1.5);
        if (entry.problem && !selected)
            outlinePen.setDashPattern({dash, dash});
        painter->setPen(outlinePen);
        painter->setBrush(fill);
        painter->drawPolygon(view.map(entry.outline));

        const QPointF centre = view.map(entry.centre);
        painter->setPen(QPen(accent, 1.5));
        painter->setBrush(Qt::NoBrush);
        painter->drawLine(centre + QPointF(-arm, 0.0), centre + QPointF(arm, 0.0));
        painter->drawLine(centre + QPointF(0.0, -arm), centre + QPointF(0.0, arm));

        for (const OverlayShellOpening& opening : entry.openings) {
            const QPointF from = view.map(opening.span.p1());
            const QPointF to = view.map(opening.span.p2());
            const QPointF inward = view.map(opening.inward) - view.map(QPointF(0.0, 0.0));
            const double length = std::hypot(inward.x(), inward.y());
            const QPointF step = length > 0.0 ? inward / length * tick : QPointF();
            const QColor mark = opening.leftOut ? t.planSelection() : accent;
            if (opening.kind == 0) {
                painter->setPen(QPen(t.sheet(), outlinePen.widthF() + 2.0, Qt::SolidLine, Qt::FlatCap));
                painter->drawLine(from, to);
                painter->setPen(QPen(mark, 1.5));
                painter->drawLine(from, from + step);
                painter->drawLine(to, to + step);
            } else if (opening.kind == 1) {
                painter->setPen(QPen(mark, 1.5));
                painter->drawLine(from, to);
                painter->drawLine(from + step * 0.4, to + step * 0.4);
            } else {
                QPen plain(mark, 1.5);
                plain.setDashPattern({dash, dash});
                painter->setPen(plain);
                painter->drawLine(from, to);
            }
        }
    }
    painter->restore();
}

// The id of the awning whose footprint holds a scene point, within a few pixels. The one drawn last wins.
QString PlanCanvas::awningAt(const QPointF& scene) const
{
    const double reach = 3.0 / zoom_;
    for (int i = static_cast<int>(overlay_.awnings.size()) - 1; i >= 0; --i) {
        const OverlayAwning& entry = overlay_.awnings[i];
        if (!entry.area.boundingRect().adjusted(-reach, -reach, reach, reach).contains(scene))
            continue;
        if (entry.area.containsPoint(scene, Qt::OddEvenFill))
            return entry.id;
    }
    return QString();
}

// Paints every awning of the shown floor as a filled strip along its wall, the selected one amber.
void PlanCanvas::paintAwnings(QPainter* painter)
{
    if (overlay_.awnings.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlayAwning& entry : overlay_.awnings) {
        const bool selected = selectionKind_ == SelectionKind::Awning && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha() * (selected ? 3 : 2));
        QPen pen(accent, selected ? 1.5 : 1.0);
        if (entry.problem && !selected)
            pen.setDashPattern({dash, dash});
        painter->setPen(pen);
        painter->setBrush(fill);
        painter->drawPolygon(view.map(entry.area));
    }
}

// The drawn dormer with an id.
const OverlayDormer* PlanCanvas::dormer(const QString& id) const
{
    if (id.isEmpty())
        return nullptr;
    for (const OverlayDormer& entry : overlay_.dormers)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

// Paints every dormer of the shown floor over the roof: its cut, a thick line on its front, the ridge of a gable
// one, and its id in a chip. The selected one is amber, one with a problem has a dashed amber outline, and one on
// no roof is a dashed ring at its front.
void PlanCanvas::paintDormers(QPainter* painter)
{
    if (overlay_.dormers.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetrics metrics(font);
    const int pad = t.unit();
    const qreal dash = t.proposalDash();
    for (const OverlayDormer& entry : overlay_.dormers) {
        const bool selected = selectionKind_ == SelectionKind::Dormer && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QPen outline(accent, selected ? 2.0 : 1.5);
        if (entry.problem && !selected)
            outline.setDashPattern({dash, dash});
        const QPointF front = view.map(entry.front);
        QPointF centre = front;
        if (!entry.footprint.isEmpty()) {
            const QPolygonF cut = view.map(entry.footprint);
            QColor fill = accent;
            fill.setAlpha(t.roomFillAlpha() * (selected ? 2 : 1));
            painter->setPen(outline);
            painter->setBrush(fill);
            painter->drawPolygon(cut);
            const QPointF along = QPointF(-entry.facing.y(), entry.facing.x()) * (entry.width / 2.0);
            painter->setPen(QPen(accent, 3.0, Qt::SolidLine, Qt::FlatCap));
            painter->drawLine(view.map(entry.front - along), view.map(entry.front + along));
            if (!entry.shed) {
                double reach = 0.0;
                for (const QPointF& corner : entry.footprint) {
                    const QPointF d = entry.front - corner;
                    reach = std::max(reach, d.x() * entry.facing.x() + d.y() * entry.facing.y());
                }
                painter->setPen(QPen(accent, 1.0));
                painter->drawLine(front, view.map(entry.front - entry.facing * reach));
            }
            centre = cut.boundingRect().center();
        } else {
            const double radius = t.lightMarker() / 2.0;
            painter->setPen(outline);
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(front, radius, radius);
            centre = front + QPointF(0.0, -(radius + metrics.height()));
        }
        QRectF pill(0, 0, metrics.horizontalAdvance(entry.id) + pad * 2.0, metrics.height() + pad);
        pill.moveCenter(centre);
        QColor backing = t.sheet();
        backing.setAlpha(230);
        painter->setPen(QPen(accent, 1.0));
        painter->setBrush(backing);
        painter->drawRoundedRect(pill, t.radius(), t.radius());
        painter->setFont(font);
        painter->setPen(t.sheetInk());
        painter->drawText(pill, Qt::AlignCenter, entry.id);
    }
}

// The id of the stair whose footprint holds a scene point. The one drawn last wins.
QString PlanCanvas::stairAt(const QPointF& scene) const
{
    for (int i = static_cast<int>(overlay_.stairs.size()) - 1; i >= 0; --i)
        if (overlay_.stairs[i].footprint.containsPoint(scene, Qt::OddEvenFill))
            return overlay_.stairs[i].id;
    return QString();
}

// The id of the canopy whose outline holds a scene point. The one drawn last wins.
QString PlanCanvas::canopyAt(const QPointF& scene) const
{
    for (int i = static_cast<int>(overlay_.canopies.size()) - 1; i >= 0; --i)
        if (overlay_.canopies[i].area.contains(scene))
            return overlay_.canopies[i].id;
    return QString();
}

// Paints the outline of the upper floor where it reaches past the shown floor, as a dashed ink line.
void PlanCanvas::paintOverhang(QPainter* painter)
{
    if (overlay_.overhang.isEmpty())
        return;
    const Theme& t = Theme::instance();
    painter->save();
    const QPainterPath path = viewportTransform().map(overlay_.overhang);
    painter->resetTransform();
    QPen dashed(t.sheetInk(), t.markStroke(), Qt::CustomDashLine);
    dashed.setDashPattern({static_cast<qreal>(t.proposalDash()), static_cast<qreal>(t.proposalDash())});
    painter->setPen(dashed);
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

// Paints the opening a double height room of the floor below makes in this floor: a dashed ink outline over a light hatch.
void PlanCanvas::paintGalleryOpening(QPainter* painter)
{
    if (overlay_.gallery.isEmpty())
        return;
    const Theme& t = Theme::instance();
    painter->save();
    const QPainterPath path = viewportTransform().map(overlay_.gallery);
    painter->resetTransform();
    QColor hatch = t.sheetInk();
    hatch.setAlpha(45);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QBrush(hatch, Qt::BDiagPattern));
    painter->drawPath(path);
    QPen dashed(t.sheetInk(), t.markStroke(), Qt::CustomDashLine);
    dashed.setDashPattern({static_cast<qreal>(t.proposalDash()), static_cast<qreal>(t.proposalDash())});
    painter->setPen(dashed);
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

// Paints every canopy as a light fill with a sparse hatch and a thin outline, amber for the selected one. Drawn
// under the rooms and walls, like the roof sections.
void PlanCanvas::paintCanopies(QPainter* painter)
{
    if (overlay_.canopies.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const double step = t.unit() * 3.0;
    painter->save();
    painter->resetTransform();
    for (const OverlayCanopy& canopy : overlay_.canopies) {
        const bool selected = selectionKind_ == SelectionKind::Canopy && canopy.id == selectionId_;
        const QColor accent = selected ? t.planSelection() : t.planLine();
        const QPainterPath area = view.map(canopy.area);
        QColor fill = accent;
        fill.setAlpha(static_cast<int>(std::lround(t.roofAreaOpacity() * 255.0 * (selected ? 1.5 : 0.75))));
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawPath(area);
        const QRectF box = area.boundingRect();
        QColor line = accent;
        line.setAlpha(selected ? t.overlayAlpha() : t.overlayAlpha() / 2);
        painter->save();
        painter->setClipPath(area);
        painter->setPen(QPen(line, 1.0));
        for (double x = box.left() - box.height(); x < box.right(); x += step)
            painter->drawLine(QPointF(x, box.top()), QPointF(x + box.height(), box.bottom()));
        painter->restore();
        painter->setPen(QPen(accent, selected ? 2.0 : 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(area);
    }
    painter->restore();
}

// Paints the posts of every canopy as a ring with a cross over the item, then the canopy's id in a chip. The
// painter works in canvas pixels here.
void PlanCanvas::paintCanopyMarks(QPainter* painter)
{
    if (overlay_.canopies.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetrics metrics(font);
    for (const OverlayCanopy& canopy : overlay_.canopies) {
        const bool selected = selectionKind_ == SelectionKind::Canopy && canopy.id == selectionId_;
        const QColor accent = selected ? t.planSelection() : t.planLine();
        for (const QPolygonF& post : canopy.posts) {
            const QPolygonF shown = mapFromScene(post);
            const QRectF box = shown.boundingRect();
            const double r = std::max(t.handleSize() / 2.0, std::min(box.width(), box.height()) / 2.0);
            const QPointF centre = box.center();
            painter->setPen(QPen(accent, 1.5));
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(centre, r, r);
            const double d = r / std::sqrt(2.0);
            painter->drawLine(centre + QPointF(-d, -d), centre + QPointF(d, d));
            painter->drawLine(centre + QPointF(-d, d), centre + QPointF(d, -d));
        }
        if (canopy.label.isEmpty())
            continue;
        const int pad = t.unit();
        QRectF pill(0, 0, metrics.horizontalAdvance(canopy.label) + pad * 2.0, metrics.height() + pad);
        pill.moveCenter(mapFromScene(canopy.labelPoint));
        if (!QRectF(viewport()->rect().adjusted(-200, -200, 200, 200)).intersects(pill))
            continue;
        QRectF clear;
        if (findFreeSpot(pill, mapFromScene(canopy.area), {}, &clear))
            pill = clear;
        QColor backing = t.sheet();
        backing.setAlpha(230);
        painter->setPen(QPen(accent, 1.0));
        painter->setBrush(backing);
        painter->drawRoundedRect(pill, t.radius(), t.radius());
        painter->setFont(font);
        painter->setPen(t.sheetInk());
        painter->drawText(pill, Qt::AlignCenter, canopy.label);
    }
}

// Shows the sentence of the problem marker, or of the stair, under the cursor as a tooltip.
bool PlanCanvas::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QPointF scene = mapToScene(viewport()->mapFrom(this, help->pos()));
        QString text;
        if (roofsVisible())
            for (const OverlayRoof& roof : overlay_.roofs)
                if (roof.area.contains(scene))
                    text = roof.tip;
        if (!overlay_.overhang.isEmpty() && overlay_.overhang.contains(scene))
            text = overlay_.overhangTip;
        if (!overlay_.gallery.isEmpty() && overlay_.gallery.contains(scene))
            text = overlay_.galleryTip;
        const QString canopy = canopyAt(scene);
        for (const OverlayCanopy& entry : overlay_.canopies)
            if (!canopy.isEmpty() && entry.id == canopy)
                text = entry.tip;
        for (const OverlayStair& stair : overlay_.arriving)
            if (stair.footprint.containsPoint(scene, Qt::OddEvenFill))
                text = tr("Stair %1 from %2. Edit it on %2.").arg(stair.id, stair.from);
        if (text.isEmpty())
            for (const OverlayStair& stair : overlay_.stairs)
                if (stair.footprint.containsPoint(scene, Qt::OddEvenFill))
                    text = !stair.tip.isEmpty() ? stair.tip
                           : stair.ramp         ? tr("Ramp %1, slope %2").arg(stair.id, stair.slope)
                                                : tr("Stair %1").arg(stair.id);
        if (text.isEmpty())
            text = siteTip(scene);
        if (text.isEmpty())
            for (const OverlayDeck& deck : overlay_.decks)
                if (deck.outline.containsPoint(scene, Qt::OddEvenFill))
                    text = deck.tip;
        const QString strip = lightStripAt(scene);
        for (const OverlayLightStrip& entry : overlay_.lightStrips)
            if (!strip.isEmpty() && entry.id == strip)
                text = entry.tip;
        const QString railing = railingAt(scene);
        for (const OverlayRailing& entry : overlay_.railings)
            if (!railing.isEmpty() && entry.id == railing)
                text = entry.tip;
        if (const OverlayDormer* over = dormer(dormerAt(scene)))
            text = over->tip;
        const QString screen = slatScreenAt(scene);
        for (const OverlaySlatScreen& entry : overlay_.slatScreens)
            if (!screen.isEmpty() && entry.id == screen)
                text = entry.tip;
        const QString shell = text.isEmpty() ? shellAt(scene) : QString();
        for (const OverlayShell& entry : overlay_.shells)
            if (!shell.isEmpty() && entry.id == shell)
                text = entry.tip;
        const QString pergola = pergolaAt(scene);
        for (const OverlayPergola& entry : overlay_.pergolas)
            if (!pergola.isEmpty() && entry.id == pergola)
                text = entry.tip;
        const QString column = columnAt(scene);
        for (const OverlayColumn& entry : overlay_.columns)
            if (!column.isEmpty() && entry.id == column)
                text = entry.tip;
        const QString awning = awningAt(scene);
        for (const OverlayAwning& entry : overlay_.awnings)
            if (!awning.isEmpty() && entry.id == awning)
                text = entry.tip;
        const QString bay = bayWindowAt(scene);
        for (const OverlayBayWindow& entry : overlay_.bayWindows)
            if (!bay.isEmpty() && entry.id == bay)
                text = entry.tip;
        const QString light = lightAt(scene);
        for (const OverlayLight& entry : overlay_.lights)
            if (!light.isEmpty() && entry.id == light)
                text = entry.tip;
        if (!text.isEmpty()) {
            const int side = Theme::instance().problemMarker();
            bool overMarker = false;
            if (problemsShown_)
                for (const ProblemMarker& marker : problems_)
                    overMarker = overMarker || markerBox(mapFromScene(marker.position), side)
                                                   .adjusted(-2, -2, 2, 2)
                                                   .contains(viewport()->mapFrom(this, help->pos()));
            if (!overMarker) {
                QToolTip::showText(help->globalPos(), text, this);
                return true;
            }
        }
    }
    if (event->type() == QEvent::ToolTip && problemsShown_) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QPoint at = viewport()->mapFrom(this, help->pos());
        const int side = Theme::instance().problemMarker();
        for (const ProblemMarker& marker : problems_)
            if (markerBox(mapFromScene(marker.position), side).adjusted(-2, -2, 2, 2).contains(at)) {
                QToolTip::showText(help->globalPos(), marker.tip, this);
                return true;
            }
    }
    return QGraphicsView::event(event);
}

// Paints every placed item as its footprint at true size: paper fill, ink outline, a tick on the front
// edge, a line on the back of a wall item, and the name when it fits. The selected one is amber, one with a
// problem has a dashed amber outline, and a missing asset reads "Missing asset" with its id in mono. A
// generator that needs an add-on has a solid amber outline and reads "Needs" and the add-on.
void PlanCanvas::paintItems(QPainter* painter)
{
    if (overlay_.items.isEmpty())
        return;
    const Theme& t = Theme::instance();
    QColor fill = t.sheet();
    fill.setAlpha(t.itemFillAlpha());
    const QFont nameFont = t.uiFont(t.sizeNormal());
    const QFont idFont = t.monoFont(t.sizeSmall());
    const QVector<RoomChip> chips = roomChips();
    const QFontMetrics nameMetrics(nameFont);
    const QFontMetrics idMetrics(idFont);
    for (const OverlayItem& item : overlay_.items) {
        if (item.footprint.size() != 4)
            continue;
        const bool selected = selectionKind_ == SelectionKind::Item && item.id == selectionId_;
        QPolygonF shape;
        for (const QPointF& corner : item.footprint)
            shape << mapFromScene(corner);
        painter->setBrush(fill);
        QPen outline(selected ? t.planSelection() : item.problem ? t.planSelection() : t.sheetInk(), selected ? 2.0 : 1.5);
        if (item.problem && !selected && (!item.unavailable || item.otherProblem))
            outline.setDashPattern({4.0, 3.0});
        painter->setPen(outline);
        if (item.outline.size() >= 3) {
            // A tilted item is drawn as the outline of its box seen from above, with its upright footprint dashed behind.
            QPen faint = outline;
            faint.setDashPattern({3.0, 3.0});
            painter->setPen(faint);
            painter->drawPolygon(shape);
            QPolygonF tilted;
            for (const QPointF& corner : item.outline)
                tilted << mapFromScene(corner);
            painter->setPen(outline);
            painter->drawPolygon(tilted);
        } else {
            painter->drawPolygon(shape);
        }

        const QPointF frontMid = (shape[2] + shape[3]) / 2.0;
        const QPointF centre = (shape[0] + shape[2]) / 2.0;
        const QPointF toFront = frontMid - centre;
        const double reach = std::hypot(toFront.x(), toFront.y());
        if (reach > 1.0) {
            const QPointF direction = toFront / reach;
            const double tick = std::min(reach / 3.0, double(t.unit() * 3));
            painter->setPen(QPen(selected ? t.planSelection() : t.sheetInk(), 2.0, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(frontMid, frontMid - direction * tick);
        }
        if (item.wall) {
            painter->setPen(QPen(t.sheetInk(), 2.0, Qt::SolidLine, Qt::FlatCap));
            painter->drawLine(shape[0], shape[1]);
        }

        const QRectF box = shape.boundingRect();
        if (std::min(box.width(), box.height()) < t.itemLabelMinPixels())
            continue;
        const int lineHeight = nameMetrics.height();
        const int textWidth = std::max(nameMetrics.horizontalAdvance(item.label),
                                       item.detail.isEmpty() ? 0 : idMetrics.horizontalAdvance(item.detail));
        const int textHeight = item.detail.isEmpty() ? lineHeight : lineHeight + idMetrics.height();
        // The label goes in the middle, or just above or below it when a room chip is there. It is hidden
        // when it fits nowhere inside the footprint, like a room label in a small room.
        const double steps[] = {0.0, -1.0, 1.0, -2.0, 2.0};
        bool placed = false;
        QRectF text;
        QRectF padded;
        for (const double step : steps) {
            text = QRectF(centre.x() - textWidth / 2.0, centre.y() - textHeight / 2.0 + step * (textHeight + t.unit() * 2),
                          textWidth, textHeight);
            padded = text.adjusted(-t.unit(), -t.unit() / 2.0, t.unit(), t.unit() / 2.0);
            const QPointF corners[4] = {padded.topLeft(), padded.topRight(), padded.bottomRight(), padded.bottomLeft()};
            bool fits = true;
            for (const QPointF& corner : corners)
                fits = fits && shape.containsPoint(corner, Qt::OddEvenFill);
            for (const RoomChip& chip : chips)
                fits = fits && !chip.pill.intersects(padded);
            if (fits) {
                placed = true;
                break;
            }
        }
        if (!placed)
            continue;
        QColor backing = t.sheet();
        backing.setAlpha(230);
        painter->setPen(Qt::NoPen);
        painter->setBrush(backing);
        painter->drawRoundedRect(padded, t.radius(), t.radius());
        painter->setFont(nameFont);
        painter->setPen(t.sheetInk());
        painter->drawText(QRectF(text.left(), text.top(), text.width(), lineHeight), Qt::AlignCenter, item.label);
        if (!item.detail.isEmpty()) {
            painter->setFont(idFont);
            painter->setPen(t.planLine());
            painter->drawText(QRectF(text.left(), text.top() + lineHeight, text.width(), idMetrics.height()),
                              Qt::AlignCenter, item.detail);
        }
    }
}

// Paints the detection preview in canvas pixels: dashed blue wall bands, room outlines, point rings and
// opening marks. It is never amber, because amber is for what the user picked.
void PlanCanvas::paintProposals(QPainter* painter)
{
    if (proposals_.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    QColor line = t.planLine();
    line.setAlpha(t.proposalLineAlpha());
    QColor fill = t.planLine();
    fill.setAlpha(t.proposalFillAlpha());
    QPen dashed(line, 1.5);
    dashed.setDashPattern({double(t.proposalDash()), double(t.proposalDash())});
    dashed.setCapStyle(Qt::FlatCap);
    const QPen solid(line, 1.5);

    painter->setBrush(fill);
    painter->setPen(dashed);
    for (const ProposalWall& wall : proposals_.walls) {
        const QPointF delta = wall.to - wall.from;
        const double length = std::hypot(delta.x(), delta.y());
        if (length <= 0.0)
            continue;
        const QPointF dir = delta / length;
        const QPointF normal(-dir.y(), dir.x());
        const double half = wall.thickness / 2.0;
        const QPointF a = wall.from - dir * half;
        const QPointF b = wall.to + dir * half;
        painter->drawPolygon(view.map(QPolygonF({a + normal * half, b + normal * half, b - normal * half,
                                                     a - normal * half})));
    }

    painter->setBrush(Qt::NoBrush);
    painter->setPen(dashed);
    for (const QVector<QPolygonF>& rings : proposals_.rooms)
        for (const QPolygonF& ring : rings)
            painter->drawPolygon(view.map(ring));

    painter->setPen(solid);
    for (const ProposalOpening& opening : proposals_.openings) {
        const QPointF dir = opening.direction;
        const QPointF normal(-dir.y(), dir.x());
        const double half = opening.thickness / 2.0;
        const QPointF a = opening.centre - dir * (opening.width / 2.0);
        const QPointF b = opening.centre + dir * (opening.width / 2.0);
        const auto tick = [&](const QPointF& at) {
            painter->drawLine(view.map(at + normal * half), view.map(at - normal * half));
        };
        tick(a);
        tick(b);
        if (opening.kind == 1) {
            const QPointF hinge = opening.hingeAtEnd ? b : a;
            const QPointF other = opening.hingeAtEnd ? a : b;
            const QPointF side = opening.swingRight ? normal : -normal;
            QPolygonF arc;
            constexpr int kSteps = 16;
            for (int i = 0; i <= kSteps; ++i) {
                const double angle = (std::numbers::pi / 2.0) * i / kSteps;
                arc << hinge + (other - hinge) * std::cos(angle) + side * (opening.width * std::sin(angle));
            }
            painter->drawPolyline(view.map(arc));
            painter->drawLine(view.map(hinge), view.map(hinge + side * opening.width));
        } else if (opening.kind == 2) {
            const QPointF shift = normal * (opening.thickness / 6.0);
            painter->drawLine(view.map(a + shift), view.map(b + shift));
            painter->drawLine(view.map(a - shift), view.map(b - shift));
        }
    }

    // Furniture, railings and stairs. Unticked ones are faint, furniture with no asset is amber, the selected
    // one is thicker.
    const auto symbolPen = [&](bool ticked, bool selected, bool amber) {
        QColor color = amber ? t.planSelection() : t.planLine();
        color.setAlpha(ticked ? t.proposalLineAlpha() : t.proposalLineAlpha() / 3);
        QPen pen(color, selected ? 3.0 : 1.5);
        pen.setDashPattern({double(t.proposalDash()), double(t.proposalDash())});
        pen.setCapStyle(Qt::FlatCap);
        return pen;
    };
    QColor symbolFill = t.planLine();
    symbolFill.setAlpha(t.proposalFillAlpha());
    for (const ProposalFurniture& piece : proposals_.furniture) {
        if (piece.footprint.size() < 4)
            continue;
        painter->setPen(symbolPen(piece.ticked, piece.selected, piece.needsAsset));
        painter->setBrush(piece.ticked ? QBrush(symbolFill) : QBrush(Qt::NoBrush));
        painter->drawPolygon(view.map(piece.footprint));
        // A line from the middle to the front edge shows which way it faces.
        const QPointF middle = (piece.footprint[0] + piece.footprint[2]) / 2.0;
        const QPointF frontMiddle = (piece.footprint[2] + piece.footprint[3]) / 2.0;
        painter->drawLine(view.map(middle), view.map(frontMiddle));
    }
    painter->setBrush(Qt::NoBrush);
    for (const ProposalRailing& railing : proposals_.railings) {
        if (railing.line.size() < 2)
            continue;
        painter->setPen(symbolPen(railing.ticked, railing.selected, false));
        QPolygonF line = railing.line;
        if (railing.closed)
            line << railing.line.first();
        painter->drawPolyline(view.map(line));
    }
    for (const ProposalStair& stair : proposals_.stairs) {
        if (stair.footprint.size() < 4)
            continue;
        painter->setPen(symbolPen(stair.ticked, stair.selected, false));
        painter->setBrush(stair.ticked ? QBrush(symbolFill) : QBrush(Qt::NoBrush));
        painter->drawPolygon(view.map(stair.footprint));
        const QPointF bottom = (stair.footprint[0] + stair.footprint[1]) / 2.0;
        const QPointF top = (stair.footprint[2] + stair.footprint[3]) / 2.0;
        painter->drawLine(view.map(bottom), view.map(top));
        painter->setBrush(Qt::NoBrush);
    }

    painter->setPen(solid);
    const double radius = t.pointDot() / 2.0 + 1.0;
    for (const QPointF& point : proposals_.points)
        painter->drawEllipse(view.map(point), radius, radius);
}

// Works out where each room's name and area chip goes at the current zoom. Rooms too small for it get none.
QVector<PlanCanvas::RoomChip> PlanCanvas::roomChips() const
{
    const Theme& t = Theme::instance();
    const QFontMetrics nameMetrics(t.uiFont(t.sizeNormal()));
    const QFontMetrics areaMetrics(t.monoFont(t.sizeSmall()));
    QVector<QPainterPath> stairs;
    for (const OverlayStair& stair : overlay_.stairs) {
        QPainterPath footprint;
        footprint.addPolygon(mapFromScene(stair.footprint));
        footprint.closeSubpath();
        stairs.append(footprint);
    }
    QVector<RoomChip> chips;
    for (const OverlayRoom& room : overlay_.rooms) {
        const int nameWidth = nameMetrics.horizontalAdvance(room.name);
        const int areaWidth = areaMetrics.horizontalAdvance(room.area);
        const double width = std::max(nameWidth, areaWidth);
        const QRectF roomBox = mapFromScene(room.floor.boundingRect()).boundingRect();
        if (!QRectF(viewport()->rect().adjusted(-200, -200, 200, 200)).intersects(roomBox))
            continue;
        if (width + t.unit() * 2 > roomBox.width())
            continue;
        const int height = nameMetrics.height() + areaMetrics.height();
        if (height > roomBox.height())
            continue;
        const QPointF at = mapFromScene(room.label);
        RoomChip chip;
        chip.room = &room;
        chip.nameBox = QRectF(at.x() - width / 2.0, at.y() - height / 2.0, width, nameMetrics.height());
        chip.areaBox = QRectF(at.x() - width / 2.0, chip.nameBox.bottom(), width, areaMetrics.height());
        chip.pill = QRectF(at.x() - width / 2.0, at.y() - height / 2.0, width, height)
                        .adjusted(-t.unit(), -t.unit() / 2.0, t.unit(), t.unit() / 2.0);
        // A chip that would sit on a stair moves to the nearest clear spot in its room, or is left out.
        bool onStair = false;
        for (const QPainterPath& stair : stairs)
            onStair = onStair || stair.intersects(chip.pill);
        if (onStair) {
            QRectF clear;
            if (!findFreeSpot(chip.pill, mapFromScene(room.floor), stairs, &clear))
                continue;
            const QPointF shift = clear.center() - chip.pill.center();
            chip.pill = clear;
            chip.nameBox.translate(shift);
            chip.areaBox.translate(shift);
        }
        chips.append(chip);
    }
    return chips;
}

// Paints each room's name and area at constant screen size, unless the room is too small for them.
void PlanCanvas::paintLabels(QPainter* painter)
{
    const Theme& t = Theme::instance();
    const QFont nameFont = t.uiFont(t.sizeNormal());
    const QFont areaFont = t.monoFont(t.sizeSmall());
    for (const RoomChip& chip : roomChips()) {
        QColor backing = t.sheet();
        backing.setAlpha(230);
        painter->setPen(Qt::NoPen);
        painter->setBrush(backing);
        painter->drawRoundedRect(chip.pill, t.radius(), t.radius());
        painter->setFont(nameFont);
        painter->setPen(t.sheetInk());
        painter->drawText(chip.nameBox, Qt::AlignCenter, chip.room->name);
        painter->setFont(areaFont);
        painter->setPen(t.planLine());
        painter->drawText(chip.areaBox, Qt::AlignCenter, chip.room->area);
    }
}

// Zooms at the cursor. One notch is 1.25 times, touchpad deltas count in proportion.
void PlanCanvas::wheelEvent(QWheelEvent* event)
{
    if (!hasSheet()) {
        event->ignore();
        return;
    }
    const double delta = event->angleDelta().y();
    if (delta == 0.0) {
        event->ignore();
        return;
    }
    fitMode_ = false;
    setZoomAt(zoom_ * std::pow(kStep, delta / kNotch), event->position().toPoint());
    event->accept();
}

namespace {

// Builds the tool event for a mouse event, in scene and canvas coordinates.
ToolMouse toolMouse(const PlanCanvas& canvas, const QMouseEvent* event)
{
    ToolMouse mouse;
    mouse.view = event->position().toPoint();
    mouse.scene = canvas.mapToScene(mouse.view);
    mouse.global = event->globalPosition().toPoint();
    mouse.button = event->button();
    mouse.buttons = event->buttons();
    mouse.modifiers = event->modifiers();
    return mouse;
}

}

// Starts a pan on middle button, or on left button while Space is held. Other clicks go to the tool.
void PlanCanvas::mousePressEvent(QMouseEvent* event)
{
    const bool middle = event->button() == Qt::MiddleButton;
    const bool spaceLeft = event->button() == Qt::LeftButton && spaceHeld_;
    if (hasSheet() && (middle || spaceLeft)) {
        panning_ = true;
        panButton_ = event->button();
        lastPanPos_ = event->pos();
        viewport()->setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (hasImage() && alignMode_ && event->button() == Qt::LeftButton) {
        aligning_ = true;
        alignStart_ = mapToScene(event->position().toPoint());
        viewport()->setCursor(Qt::ClosedHandCursor);
        emit alignDragStarted();
        event->accept();
        return;
    }
    if (hasSheet() && roofsShown_ && tool_ != nullptr && tool_->id() == ToolId::Select &&
        event->button() == Qt::LeftButton) {
        const ToolMouse mouse = toolMouse(*this, event);
        const QString roof = roofAt(mouse.scene);
        if (!roof.isEmpty() && !overRoofCover(mouse.scene)) {
            emit roofSectionClicked(roof);
            event->accept();
            return;
        }
    }
    if (hasSheet() && tool_ != nullptr) {
        tool_->mousePressed(toolMouse(*this, event));
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

// Moves the view while a pan is in progress, otherwise tells the tool and the status bar.
void PlanCanvas::mouseMoveEvent(QMouseEvent* event)
{
    if (panning_) {
        const QPoint d = event->pos() - lastPanPos_;
        lastPanPos_ = event->pos();
        if (!d.isNull())
            fitMode_ = false;
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - d.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - d.y());
        event->accept();
        return;
    }
    if (aligning_) {
        emit alignDragged(mapToScene(event->position().toPoint()) - alignStart_);
        event->accept();
        return;
    }
    if (hasSheet()) {
        const ToolMouse mouse = toolMouse(*this, event);
        emit cursorMoved(mouse.scene);
        if (tool_ != nullptr)
            tool_->mouseMoved(mouse);
        event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(event);
}

// Ends a pan, or tells the tool the button was released.
void PlanCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (panning_ && event->button() == panButton_) {
        panning_ = false;
        panButton_ = Qt::NoButton;
        updateCursor();
        event->accept();
        return;
    }
    if (aligning_ && event->button() == Qt::LeftButton) {
        aligning_ = false;
        updateCursor();
        emit alignDragFinished();
        event->accept();
        return;
    }
    if (hasSheet() && tool_ != nullptr) {
        tool_->mouseReleased(toolMouse(*this, event));
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}

// Tells the tool and the status bar that the cursor left the canvas.
void PlanCanvas::leaveEvent(QEvent* event)
{
    QGraphicsView::leaveEvent(event);
    emit cursorLeft();
    if (tool_ != nullptr)
        tool_->mouseLeft();
}

// Holding Space turns the left button into a pan button.
void PlanCanvas::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space) {
        if (!event->isAutoRepeat()) {
            spaceHeld_ = true;
            updateCursor();
        }
        event->accept();
        return;
    }
    if (alignMode_ && hasImage()) {
        QPoint direction;
        switch (event->key()) {
        case Qt::Key_Left: direction = QPoint(-1, 0); break;
        case Qt::Key_Right: direction = QPoint(1, 0); break;
        case Qt::Key_Up: direction = QPoint(0, -1); break;
        case Qt::Key_Down: direction = QPoint(0, 1); break;
        default: break;
        }
        if (!direction.isNull()) {
            emit alignNudged(direction, event->modifiers() & Qt::ShiftModifier);
            event->accept();
            return;
        }
    }
    if (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Control) {
        if (tool_ != nullptr)
            tool_->modifiersChanged();
    } else if (tool_ != nullptr && tool_->keyPressed(event)) {
        event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}

// Releasing Space returns the left button to normal.
void PlanCanvas::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space) {
        if (!event->isAutoRepeat()) {
            spaceHeld_ = false;
            updateCursor();
        }
        event->accept();
        return;
    }
    if ((event->key() == Qt::Key_Shift || event->key() == Qt::Key_Control) && tool_ != nullptr)
        tool_->modifiersChanged();
    QGraphicsView::keyReleaseEvent(event);
}

// Drops Space and pan state when focus leaves, since the release would go elsewhere.
void PlanCanvas::focusOutEvent(QFocusEvent* event)
{
    QGraphicsView::focusOutEvent(event);
    spaceHeld_ = false;
    panning_ = false;
    panButton_ = Qt::NoButton;
    updateCursor();
}

// Takes keyboard focus when the mouse comes in, so Space works without a click.
void PlanCanvas::enterEvent(QEnterEvent* event)
{
    QGraphicsView::enterEvent(event);
    if (qobject_cast<QLineEdit*>(QApplication::focusWidget()) == nullptr)
        setFocus(Qt::MouseFocusReason);
}

// Keeps the sheet fitted after a resize while the user has not zoomed or panned.
void PlanCanvas::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    placeCompass();
    if (!hasSheet())
        return;
    if (fitMode_)
        applyFit();
    else
        updateSceneRect();
}

// Turns the compass arrow.
void PlanCanvas::setNorth(double degrees)
{
    compass_->setNorth(degrees);
}

// Shows or hides the compass.
void PlanCanvas::setCompassShown(bool shown)
{
    compassShown_ = shown;
    compass_->setVisible(shown);
}

// Puts the compass in the top right corner of the view and the zoom pill in the bottom right corner.
void PlanCanvas::placeCompass()
{
    const int margin = Theme::instance().gapWide();
    compass_->move(viewport()->width() - compass_->width() - margin, margin);
    compass_->raise();
    zoomPill_->move(viewport()->width() - zoomPill_->width() - margin,
                    viewport()->height() - zoomPill_->height() - margin);
    zoomPill_->raise();
}

// Fits once the real size is known, in case the image was loaded before the first show.
void PlanCanvas::showEvent(QShowEvent* event)
{
    QGraphicsView::showEvent(event);
    if (hasSheet() && fitMode_)
        applyFit();
}

// Says whether a drag carries a local file with a plan image extension, the same test the window uses.
static bool hasImageFile(const QMimeData& mime)
{
    for (const QUrl& url : mime.urls())
        if (url.isLocalFile() && plynth::hasPlanImageExtension(std::filesystem::path(url.toLocalFile().toStdWString())))
            return true;
    return false;
}

// Accepts an asset tile dragged from the Assets window. Plan image files go on to the window, which sets them.
void PlanCanvas::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat(QStringLiteral("application/x-plynth-asset"))) {
        if (hasSheet())
            event->acceptProposedAction();
        else
            event->ignore();
        return;
    }
    QApplication::sendEvent(window(), event);
}

// Keeps accepting the tile, or the image file, while it moves over the plan.
void PlanCanvas::dragMoveEvent(QDragMoveEvent* event)
{
    if (event->mimeData()->hasFormat(QStringLiteral("application/x-plynth-asset")) && hasSheet())
        event->acceptProposedAction();
    else if (event->mimeData()->hasUrls() && hasImageFile(*event->mimeData()))
        event->acceptProposedAction();
    else
        event->ignore();
}

// Tells the window where an asset tile was dropped. The window places it with a command.
void PlanCanvas::dropEvent(QDropEvent* event)
{
    if (event->mimeData()->hasFormat(QStringLiteral("application/x-plynth-asset"))) {
        if (!hasSheet()) {
            event->ignore();
            return;
        }
        const QString id = QString::fromUtf8(event->mimeData()->data(QStringLiteral("application/x-plynth-asset")));
        event->acceptProposedAction();
        emit assetDropped(id, mapToScene(event->position().toPoint()), event->modifiers() & Qt::ControlModifier);
        return;
    }
    QApplication::sendEvent(window(), event);
}

// Shows an open hand while Space is held, otherwise the normal arrow.
void PlanCanvas::updateCursor()
{
    if (panning_)
        viewport()->setCursor(Qt::ClosedHandCursor);
    else if (spaceHeld_)
        viewport()->setCursor(Qt::OpenHandCursor);
    else if (alignMode_)
        viewport()->setCursor(Qt::SizeAllCursor);
    else
        viewport()->setCursor(tool_ != nullptr ? tool_->cursor() : Qt::ArrowCursor);
}

// The id of the bay window whose outline holds a scene point, within a few pixels. The one drawn last wins.
QString PlanCanvas::bayWindowAt(const QPointF& scene) const
{
    const double reach = 3.0 / zoom_;
    for (int i = static_cast<int>(overlay_.bayWindows.size()) - 1; i >= 0; --i) {
        const OverlayBayWindow& entry = overlay_.bayWindows[i];
        if (!entry.area.boundingRect().adjusted(-reach, -reach, reach, reach).contains(scene))
            continue;
        if (entry.area.containsPoint(scene, Qt::OddEvenFill))
            return entry.id;
    }
    return QString();
}

// Paints every bay window of the shown floor as a filled outline standing out from its wall, the selected one amber.
void PlanCanvas::paintBayWindows(QPainter* painter)
{
    if (overlay_.bayWindows.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const qreal dash = t.proposalDash();
    for (const OverlayBayWindow& entry : overlay_.bayWindows) {
        const bool selected = selectionKind_ == SelectionKind::BayWindow && entry.id == selectionId_;
        const QColor accent = selected || entry.problem ? t.planSelection() : t.planLine();
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha() * (selected ? 3 : 2));
        QPen pen(accent, selected ? 1.5 : 1.0);
        if (entry.problem && !selected)
            pen.setDashPattern({dash, dash});
        painter->setPen(pen);
        painter->setBrush(fill);
        painter->drawPolygon(view.map(entry.area));
    }
}

}
