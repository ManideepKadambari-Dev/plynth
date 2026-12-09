#include "SiteTool.h"

#include "canvas/PlanCanvas.h"
#include "canvas/SitePaint.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Railings.h>
#include <plynth/core/Site.h>
#include <plynth/core/commands/SiteCommands.h>

#include <QAction>
#include <QCursor>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QObject>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>

#include <algorithm>
#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

constexpr int kDragStartPixels = 3;
constexpr double kFinishPixels = 6.0;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The plan the site lives in.
const plynth::Plan& planOf(ToolController& host)
{
    return host.document().plan();
}

// True when the shown floor is the one at ground level, the only floor that shows the site.
bool onGroundFloor(ToolController& host)
{
    const plynth::Floor* floor = host.floor();
    const plynth::Plan& plan = planOf(host);
    return floor != nullptr && !plan.floors.empty() && plynth::groundLevelFloor(plan).id == floor->id;
}

}

// The names of the modes.
QString siteModeName(SiteMode mode)
{
    switch (mode) {
    case SiteMode::Path: return QObject::tr("Path");
    case SiteMode::Fence: return QObject::tr("Fence");
    case SiteMode::Wall: return QObject::tr("Wall");
    case SiteMode::Gate: return QObject::tr("Gate");
    case SiteMode::Ground: return QObject::tr("Ground");
    }
    return QString();
}

// One sentence on each mode.
QString siteModeTip(SiteMode mode)
{
    switch (mode) {
    case SiteMode::Path:
        return QObject::tr("Draw the outline of a path, driveway, paving or lawn, corner by corner");
    case SiteMode::Fence:
        return QObject::tr("Draw a fence along a line, in one of the railing styles");
    case SiteMode::Wall:
        return QObject::tr("Draw a solid boundary wall with a coping along a line");
    case SiteMode::Gate:
        return QObject::tr("Click on a fence or boundary wall to put a swinging or sliding gate in it");
    case SiteMode::Ground:
        return QObject::tr("Turn on the ground plane round the building and show its settings");
    }
    return QString();
}

// Selects the element under the press and prepares a drag of it or of one of its points.
bool SiteEditor::start(const ToolMouse& mouse, const QString& id, int point)
{
    const plynth::Plan& plan = planOf(host_);
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return false;
    host_.selection().set(SelectionKind::Site, id);
    const std::string key = id.toStdString();
    const plynth::SiteBoundary* owner = nullptr;
    if (const plynth::Gate* gate = plynth::findGate(plan, key, &owner)) {
        target_ = Target::Gate;
        id_ = gate->id;
        const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
        gateGrab_ = plynth::placeOnLine(plynth::boundaryLine(*owner), at).offset - gate->offset;
    } else if (const plynth::SiteBoundary* boundary = plynth::findBoundary(plan, key)) {
        target_ = Target::Boundary;
        id_ = boundary->id;
        startPoints_ = boundary->points;
    } else if (const plynth::SiteSurface* surface = plynth::findSiteSurface(plan, key)) {
        target_ = Target::Surface;
        id_ = surface->id;
        startPoints_ = surface->outline;
    } else {
        return true;
    }
    if (host_.document().isReadOnly())
        return true;
    point_ = point;
    key_ = host_.nextMergeKey();
    pressView_ = mouse.view;
    pressMetres_ = QPointF(mouse.scene.x() / *ppm, mouse.scene.y() / *ppm);
    mode_ = Mode::MovePending;
    return true;
}

// Prefers a point handle of the selected element, then a gate or a line.
bool SiteEditor::pressLine(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton || !onGroundFloor(host_))
        return false;
    if (host_.selection().kind() == SelectionKind::Site) {
        const int point = host_.canvas().sitePointAt(host_.selection().id(), mouse.scene);
        if (point >= 0)
            return start(mouse, host_.selection().id(), point);
    }
    const QString id = host_.canvas().siteLineAt(mouse.scene);
    return !id.isEmpty() && start(mouse, id, -1);
}

// Selects the surface under the press.
bool SiteEditor::pressSurface(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton || !onGroundFloor(host_))
        return false;
    const QString id = host_.canvas().siteSurfaceAt(mouse.scene);
    return !id.isEmpty() && start(mouse, id, -1);
}

// Moves the pressed point, gate or whole element once the mouse has travelled a few pixels. Points snap to the
// grid unless Ctrl is held; a whole element moves so its first point lands on the grid.
void SiteEditor::moved(const ToolMouse& mouse)
{
    if (mode_ == Mode::None || !(mouse.buttons & Qt::LeftButton))
        return;
    if (mode_ == Mode::MovePending) {
        const QPoint d = mouse.view - pressView_;
        if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
            return;
        mode_ = Mode::Move;
    }
    const plynth::Plan& plan = planOf(host_);
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value()) {
        mode_ = Mode::None;
        return;
    }
    const bool free = (mouse.modifiers & Qt::ControlModifier) != 0;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const auto movedPoints = [&]() {
        std::vector<plynth::PlanXY> points = startPoints_;
        if (point_ >= 0 && point_ < static_cast<int>(points.size())) {
            const plynth::Vec2 snapped = host_.snapLight(at, free);
            points[static_cast<std::size_t>(point_)] = plynth::PlanXY{snapped.x, snapped.y};
            return points;
        }
        const plynth::PlanXY first = startPoints_.front();
        const plynth::Vec2 snapped = host_.snapLight(
            plynth::Vec2{first.x + at.x - pressMetres_.x(), first.y + at.y - pressMetres_.y()}, free);
        for (plynth::PlanXY& p : points) {
            p.x += snapped.x - first.x;
            p.y += snapped.y - first.y;
        }
        return points;
    };

    std::unique_ptr<plynth::Command> command;
    if (target_ == Target::Gate) {
        const plynth::SiteBoundary* owner = nullptr;
        const plynth::Gate* gate = plynth::findGate(plan, id_, &owner);
        if (gate == nullptr) {
            mode_ = Mode::None;
            return;
        }
        const double length = plynth::boundaryLength(*owner);
        const double half = std::min(gate->width / 2.0, length / 2.0);
        plynth::SiteBoundary values = *owner;
        for (plynth::Gate& entry : values.gates)
            if (entry.id == id_)
                entry.offset = std::clamp(plynth::placeOnLine(plynth::boundaryLine(*owner), at).offset - gateGrab_, half, length - half);
        if (values == *owner)
            return;
        command = std::make_unique<plynth::SetBoundaryCommand>(owner->id, values, key_);
    } else if (target_ == Target::Boundary) {
        const plynth::SiteBoundary* boundary = plynth::findBoundary(plan, id_);
        if (boundary == nullptr || startPoints_.empty()) {
            mode_ = Mode::None;
            return;
        }
        plynth::SiteBoundary values = *boundary;
        values.points = movedPoints();
        if (values == *boundary)
            return;
        command = std::make_unique<plynth::SetBoundaryCommand>(boundary->id, values, key_);
    } else {
        const plynth::SiteSurface* surface = plynth::findSiteSurface(plan, id_);
        if (surface == nullptr || startPoints_.empty()) {
            mode_ = Mode::None;
            return;
        }
        plynth::SiteSurface values = *surface;
        values.outline = movedPoints();
        if (values == *surface)
            return;
        command = std::make_unique<plynth::SetSiteSurfaceCommand>(surface->id, values, key_);
    }
    if (!host_.run(std::move(command)).ok())
        mode_ = Mode::None;
}

// Ends the drag. The merge key already made it one undo step.
void SiteEditor::released()
{
    mode_ = Mode::None;
}

// Forgets a drag in progress.
void SiteEditor::reset()
{
    mode_ = Mode::None;
    id_.clear();
    point_ = -1;
    startPoints_.clear();
}

// Builds one checkable button for each mode, styled from the theme.
SiteModeBar::SiteModeBar(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(t.unit(), t.unit(), t.unit(), t.unit());
    row->setSpacing(t.unit());
    const QString style = QStringLiteral(
                              "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: %4px; "
                              "padding: %5px %6px; }"
                              "QPushButton:hover { border-color: %7; }"
                              "QPushButton:checked { background: %8; color: %9; border-color: %8; }")
                              .arg(t.raised().name(), t.text().name(), t.divider().name())
                              .arg(t.radius())
                              .arg(t.unit())
                              .arg(t.unit() * 3)
                              .arg(t.muted().name(), t.signalAmber().name(), t.ground().name());
    for (std::size_t i = 0; i < kSiteModes.size(); ++i) {
        const SiteMode mode = kSiteModes[i];
        auto* button = new QPushButton(siteModeName(mode), this);
        button->setCheckable(true);
        button->setAutoDefault(false);
        button->setFocusPolicy(Qt::NoFocus);
        button->setFont(t.uiFont(t.sizeSmall()));
        button->setStyleSheet(style);
        button->setToolTip(siteModeTip(mode));
        connect(button, &QPushButton::clicked, this, [this, mode]() {
            setMode(mode);
            emit modeChosen(mode);
        });
        row->addWidget(button);
        buttons_[i] = button;
    }
    setToolTip(tr("What the Site tool draws. A right click on the plan opens the same choice."));
    adjustSize();
}

// Checks only the button of the mode.
void SiteModeBar::setMode(SiteMode mode)
{
    for (std::size_t i = 0; i < kSiteModes.size(); ++i)
        buttons_[i]->setChecked(kSiteModes[i] == mode);
}

// Paints a Panel background with a Line border behind the buttons.
void SiteModeBar::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(t.divider(), 1.0));
    p.setBrush(t.panel());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), t.radius(), t.radius());
}

// The status bar hint for this tool, which follows the mode and changes once a line is started.
QString SiteTool::hint() const
{
    if (!draft_.empty()) {
        if (mode_ == SiteMode::Path)
            return QObject::tr("Click the next corner. A click on the first corner, Enter or a right click closes the "
                               "outline. Ctrl places freely. Esc stops.");
        return QObject::tr("Click the next point. Enter, a right click or a click on the last point ends the line, a "
                           "click on the first point closes it. Ctrl places freely. Esc stops.");
    }
    switch (mode_) {
    case SiteMode::Path:
        return QObject::tr("Site, Path: click the corners of a path, driveway, paving or lawn. Right click for another "
                           "mode. Drag a site element to move it, Delete removes it.");
    case SiteMode::Fence:
        return QObject::tr("Site, Fence: click along the line of a fence. Right click for another mode. Drag a site "
                           "element to move it, Delete removes it.");
    case SiteMode::Wall:
        return QObject::tr("Site, Wall: click along the line of a boundary wall. Right click for another mode. Drag a "
                           "site element to move it, Delete removes it.");
    case SiteMode::Gate:
        return QObject::tr("Site, Gate: click on a fence or boundary wall to put a gate there. Drag a gate along its "
                           "line to move it, Delete removes it.");
    case SiteMode::Ground:
        return QObject::tr("Site, Ground: click on the plan to turn on the ground plane and show its settings.");
    }
    return QString();
}

// Shows the mode bar over the plan.
void SiteTool::activate()
{
    if (bar_ == nullptr) {
        bar_ = new SiteModeBar(host_.canvas().viewport());
        QObject::connect(bar_, &SiteModeBar::modeChosen, bar_, [this](SiteMode mode) { setMode(mode); });
    }
    bar_->setMode(mode_);
    placeBar();
    bar_->show();
    bar_->raise();
}

// Hides the mode bar and drops the line and any drag when another tool takes over.
void SiteTool::deactivate()
{
    cancel();
    editor_.reset();
    hoverLine_.clear();
    if (bar_ != nullptr)
        bar_->hide();
}

// Starts, extends, ends or closes a line, puts a gate in a fence, or turns the ground on. With no line started, a
// press on a site element selects it instead. A right click with no line started opens the mode menu.
void SiteTool::mousePressed(const ToolMouse& mouse)
{
    if (menuOpen_)
        return;
    if (mouse.button == Qt::RightButton) {
        if (!draft_.empty())
            finish(mouse.global, mode_ == SiteMode::Path);
        else
            chooseMode(mouse.global);
        return;
    }
    if (mouse.button != Qt::LeftButton)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value() || host_.document().isReadOnly() || !onGroundFloor(host_))
        return;
    if (mode_ == SiteMode::Ground) {
        if (!editor_.pressLine(mouse))
            host_.showGround();
        return;
    }
    if (mode_ == SiteMode::Gate) {
        placeGate(mouse);
        return;
    }
    const auto onPoint = [&](const plynth::Vec2& p) {
        const QPointF at = host_.canvas().sceneToView(QPointF(p.x * *ppm, p.y * *ppm));
        return std::hypot(at.x() - mouse.view.x(), at.y() - mouse.view.y()) <= kFinishPixels;
    };
    if (draft_.empty()) {
        if (editor_.pressLine(mouse) || editor_.pressSurface(mouse))
            return;
    } else if (draft_.size() >= 3 && onPoint(draft_.front())) {
        finish(mouse.global, true);
        return;
    } else if (onPoint(draft_.back())) {
        finish(mouse.global, mode_ == SiteMode::Path);
        return;
    }
    const plynth::Vec2 at = snapPoint(mouse);
    draft_.push_back(at);
    hover_ = at;
    if (draft_.size() == 1)
        host_.hintChanged();
    host_.canvas().viewport()->update();
}

// Moves the pressed element, follows the mouse with the next piece of the line, or marks the line a gate would go in.
void SiteTool::mouseMoved(const ToolMouse& mouse)
{
    if (editor_.busy()) {
        editor_.moved(mouse);
        return;
    }
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    if (mode_ == SiteMode::Gate) {
        const QString line = host_.canvas().siteLineAt(mouse.scene);
        hoverLine_ = plynth::findBoundary(planOf(host_), line.toStdString()) != nullptr ? line : QString();
        hover_ = plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
        host_.canvas().viewport()->update();
        return;
    }
    if (draft_.empty())
        return;
    hover_ = snapPoint(mouse);
    host_.canvas().viewport()->update();
}

// Ends a drag.
void SiteTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button == Qt::LeftButton)
        editor_.released();
}

// Hides the piece that follows the mouse and the gate mark while the mouse is off the plan.
void SiteTool::mouseLeft()
{
    hover_.reset();
    hoverLine_.clear();
    host_.canvas().viewport()->update();
}

// Enter ends the line. Esc drops the line, or clears the selection when no line is started.
bool SiteTool::keyPressed(QKeyEvent* event)
{
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !draft_.empty()) {
        finish(QCursor::pos(), mode_ == SiteMode::Path);
        return true;
    }
    if (event->key() != Qt::Key_Escape)
        return false;
    if (!draft_.empty()) {
        cancel();
        return true;
    }
    editor_.reset();
    host_.selection().clear();
    return true;
}

// A line on the old floor is dropped when another floor is shown.
void SiteTool::floorChanged()
{
    cancel();
    editor_.reset();
    hoverLine_.clear();
}

// Draws the line or outline being drawn with the piece that follows the mouse, or in Gate mode the place a gate
// would go on the line under the mouse.
void SiteTool::paint(QPainter& painter)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    const Theme& t = Theme::instance();
    const auto viewOf = [&](const plynth::Vec2& p) { return host_.canvas().sceneToView(QPointF(p.x * *ppm, p.y * *ppm)); };
    if (mode_ == SiteMode::Gate) {
        const plynth::SiteBoundary* boundary = plynth::findBoundary(planOf(host_), hoverLine_.toStdString());
        if (boundary == nullptr || !hover_.has_value())
            return;
        const plynth::BoundaryLine line = plynth::boundaryLine(*boundary);
        const plynth::LinePlace place = plynth::placeOnLine(line, *hover_);
        const double half = std::min(0.5, (place.pieceEnd - place.pieceStart) / 2.0);
        const double centre = std::clamp(place.offset, place.pieceStart + half, place.pieceEnd - half);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(t.signalAmber(), t.siteWallLine(), Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(viewOf(plynth::linePointAt(line, centre - half)), viewOf(plynth::linePointAt(line, centre + half)));
        painter.restore();
        return;
    }
    if (draft_.empty())
        return;
    QPolygonF points;
    for (const plynth::Vec2& p : draft_)
        points << viewOf(p);
    QPolygonF line = points;
    if (hover_.has_value())
        line << viewOf(*hover_);
    if (mode_ == SiteMode::Path) {
        paintSiteSurface(painter, line.size() >= 3 ? line : QPolygonF(), 0, QString(), true, false);
        if (line.size() < 3) {
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(QPen(t.signalAmber(), t.siteLine()));
            painter.drawPolyline(line);
            painter.restore();
        }
        return;
    }
    paintSiteBoundary(painter, QVector<QPolygonF>{line}, points, QVector<OverlayGate>(), mode_ == SiteMode::Wall, QString(), true, QString(), false);
}

// Changes what the next clicks draw.
void SiteTool::setMode(SiteMode mode)
{
    cancel();
    mode_ = mode;
    hoverLine_.clear();
    if (bar_ != nullptr)
        bar_->setMode(mode);
    host_.hintChanged();
    host_.canvas().viewport()->update();
}

// For checks: puts the tool in the middle of drawing through these points.
void SiteTool::showDraft(const std::vector<plynth::Vec2>& points)
{
    cancel();
    draft_ = points;
    if (!draft_.empty())
        hover_ = draft_.back();
    host_.hintChanged();
    host_.canvas().viewport()->update();
}

// The mouse place in metres, on the first point of the line when near, else on the grid. Ctrl places freely.
plynth::Vec2 SiteTool::snapPoint(const ToolMouse& mouse) const
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return plynth::Vec2{};
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const bool free = (mouse.modifiers & Qt::ControlModifier) != 0;
    if (!free && draft_.size() >= 3 &&
        std::hypot(draft_.front().x - at.x, draft_.front().y - at.y) <= host_.snapRadiusMetres())
        return draft_.front();
    return host_.snapLight(at, free);
}

// Adds what was drawn: a surface after asking its kind, a fence after asking its style, or a wall at once. Closing
// a menu without a choice drops the line.
void SiteTool::finish(const QPoint& global, bool closed)
{
    const std::vector<plynth::Vec2> points = draft_;
    if (points.size() < (mode_ == SiteMode::Path ? 3u : 2u)) {
        cancel();
        return;
    }
    if (mode_ == SiteMode::Wall) {
        cancel();
        host_.placeBoundary(plynth::BoundaryKind::Wall, std::string(), points, closed);
        return;
    }
    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    if (mode_ == SiteMode::Path) {
        for (plynth::SiteSurfaceKind kind : {plynth::SiteSurfaceKind::Path, plynth::SiteSurfaceKind::Driveway,
                                             plynth::SiteSurfaceKind::Paving, plynth::SiteSurfaceKind::Lawn}) {
            QAction* action = menu.addAction(siteSurfaceKindText(kind));
            action->setToolTip(kind == plynth::SiteSurfaceKind::Lawn
                                   ? QObject::tr("Grass laid on the ground, in the ground material")
                                   : QObject::tr("A hard surface a little above the ground, in the paving material"));
            QObject::connect(action, &QAction::triggered, &menu,
                             [this, kind, points]() { host_.placeSiteSurface(kind, points); });
        }
    } else {
        for (const plynth::RailingStyle* style : plynth::allRailingStyles()) {
            const std::string id(style->id());
            QAction* action = menu.addAction(fromCore(style->name()));
            action->setToolTip(QObject::tr("%1, from %2 m to %3 m tall")
                                   .arg(fromCore(style->name()))
                                   .arg(style->minHeight(), 0, 'f', 2)
                                   .arg(style->maxHeight(), 0, 'f', 2));
            QObject::connect(action, &QAction::triggered, &menu, [this, id, points, closed]() {
                host_.placeBoundary(plynth::BoundaryKind::Fence, id, points, closed);
            });
        }
    }
    menuOpen_ = true;
    menu.exec(global);
    menuOpen_ = false;
    cancel();
}

// Opens the small menu of modes beside the mouse.
void SiteTool::chooseMode(const QPoint& global)
{
    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    for (SiteMode mode : kSiteModes) {
        QAction* action = menu.addAction(siteModeName(mode));
        action->setCheckable(true);
        action->setChecked(mode == mode_);
        action->setToolTip(siteModeTip(mode));
        QObject::connect(action, &QAction::triggered, &menu, [this, mode]() { setMode(mode); });
    }
    menuOpen_ = true;
    menu.exec(global);
    menuOpen_ = false;
}

// Asks whether the gate swings or slides and puts it where the click was. A click on a gate selects it instead.
void SiteTool::placeGate(const ToolMouse& mouse)
{
    const QString id = host_.canvas().siteLineAt(mouse.scene);
    const plynth::SiteBoundary* boundary = plynth::findBoundary(planOf(host_), id.toStdString());
    if (boundary == nullptr) {
        if (!editor_.pressLine(mouse))
            host_.showMessage(QObject::tr("Click on a fence or boundary wall to put a gate in it."));
        return;
    }
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const plynth::Id boundaryId = boundary->id;
    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    QAction* swing = menu.addAction(QObject::tr("Swinging gate"));
    swing->setToolTip(QObject::tr("A gate leaf hung on one side that swings open"));
    QObject::connect(swing, &QAction::triggered, &menu, [this, boundaryId, at]() { host_.placeGate(boundaryId, at, false); });
    QAction* slide = menu.addAction(QObject::tr("Sliding gate"));
    slide->setToolTip(QObject::tr("A gate leaf that slides along a track beside the line"));
    QObject::connect(slide, &QAction::triggered, &menu, [this, boundaryId, at]() { host_.placeGate(boundaryId, at, true); });
    menuOpen_ = true;
    menu.exec(mouse.global);
    menuOpen_ = false;
}

// Drops the line being drawn.
void SiteTool::cancel()
{
    const bool had = !draft_.empty();
    draft_.clear();
    hover_.reset();
    if (had) {
        host_.hintChanged();
        host_.canvas().viewport()->update();
    }
}

// Puts the mode bar in the top left corner of the plan.
void SiteTool::placeBar()
{
    if (bar_ == nullptr)
        return;
    const int margin = Theme::instance().unit() * 3;
    bar_->adjustSize();
    bar_->move(margin, margin);
}

}
