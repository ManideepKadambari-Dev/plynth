#include "ToolController.h"

#include "canvas/PlanCanvas.h"
#include "catalog/LibraryHost.h"
#include "document/FloorFocus.h"
#include "canvas/OverlayBuilder.h"
#include "canvas/OverlayCut.h"
#include "canvas/SitePaint.h"
#include "document/Selection.h"
#include "detection/DetectionSession.h"
#include "theme/NumberDrag.h"
#include "theme/Theme.h"
#include "furniture/FurniturePicker.h"
#include "tools/AwningTool.h"
#include "tools/CanopyTool.h"
#include "tools/DeckTool.h"
#include "tools/DetectTool.h"
#include "tools/DormerTool.h"
#include "tools/FurnitureTool.h"
#include "tools/LightStripTool.h"
#include "tools/LightTool.h"
#include "tools/OpeningTool.h"
#include "tools/RailingTool.h"
#include "tools/ShellTool.h"
#include "tools/SlatScreenTool.h"
#include "tools/ColumnTool.h"
#include "tools/TowerTool.h"
#include "tools/RoomTool.h"
#include "tools/ScaleTool.h"
#include "tools/SelectTool.h"
#include "tools/SiteTool.h"
#include "tools/StairTool.h"
#include "tools/WallTool.h"
#include "tools/BayWindowTool.h"
#include "tools/CornerWindowTool.h"
#include "tools/FloorVoidTool.h"

#include <plynth/core/Generators.h>
#include <plynth/core/Items.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/Openings.h>
#include <plynth/core/PlanView.h>
#include <plynth/core/Railings.h>
#include <plynth/core/Site.h>
#include <plynth/core/Snapping.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/catalog/ItemAssets.h>
#include <plynth/core/commands/DormerCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/LightStrips.h>
#include <plynth/core/commands/LightCommands.h>
#include <plynth/core/commands/LightStripCommands.h>
#include <plynth/core/commands/RailingCommands.h>
#include <plynth/core/commands/StackCommands.h>
#include <plynth/core/Stacking.h>

#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

#include <plynth/core/commands/SiteCommands.h>

#include <algorithm>
#include <cmath>

namespace plynth::app {

namespace {

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Places a new item and stands the item it was dropped on onto it, as one undo step. The new item's id is only
// known once it is placed, so the second command is made on the first apply and kept for redo.
class PlaceUnderCommand : public plynth::Command {
public:
    PlaceUnderCommand(plynth::Id floorId, plynth::Item item, plynth::Id other)
        : place_(std::move(floorId), std::move(item)), other_(std::move(other))
    {
    }

    // The name in the Edit menu, the same as a plain placing.
    std::string name() const override { return place_.name(); }

    // Places the item, then puts the other item on it. Takes the placing back when the second step is refused.
    plynth::Status apply(plynth::Project& project) override
    {
        const plynth::Status placed = place_.apply(project);
        if (!placed.ok())
            return placed;
        if (under_ == nullptr)
            under_ = std::make_unique<plynth::PutItemUnderCommand>(place_.itemId(), other_);
        const plynth::Status under = under_->apply(project);
        if (!under.ok())
            place_.undo(project);
        return under;
    }

    // Takes both steps back, the last one first.
    void undo(plynth::Project& project) override
    {
        under_->undo(project);
        place_.undo(project);
    }

    // Both steps change items only.
    unsigned changes() const override { return place_.changes(); }
    plynth::Id floorId() const override { return place_.floorId(); }
    const plynth::Id& itemId() const { return place_.itemId(); }

private:
    plynth::PlaceItemCommand place_;
    plynth::Id other_;
    std::unique_ptr<plynth::PutItemUnderCommand> under_;
};

// How close to a deck's edge, in metres, a drawn railing must run to stand on that deck, at the least.
constexpr double kDeckEdgeReach = 0.05;

}

// Makes the tools and starts with the Select tool.
ToolController::ToolController(plynth::Document& document, PlanCanvas* canvas, Selection* selection,
                               QWidget* dialogParent, QObject* parent)
    : QObject(parent), document_(document), canvas_(canvas), selection_(selection), dialogParent_(dialogParent)
{
    NumberDrag::setDropStepHandler([self = QPointer<ToolController>(this)]() {
        if (self != nullptr)
            self->document_.dropLastUndo();
    });
    tools_[static_cast<size_t>(ToolId::Select)] = std::make_unique<SelectTool>(*this);
    tools_[static_cast<size_t>(ToolId::Scale)] = std::make_unique<ScaleTool>(*this);
    tools_[static_cast<size_t>(ToolId::Wall)] = std::make_unique<WallTool>(*this);
    tools_[static_cast<size_t>(ToolId::Opening)] = std::make_unique<OpeningTool>(*this);
    tools_[static_cast<size_t>(ToolId::Room)] = std::make_unique<RoomTool>(*this);
    tools_[static_cast<size_t>(ToolId::Furniture)] = std::make_unique<FurnitureTool>(*this);
    tools_[static_cast<size_t>(ToolId::Stair)] = std::make_unique<StairTool>(*this);
    tools_[static_cast<size_t>(ToolId::Light)] = std::make_unique<LightTool>(*this);
    tools_[static_cast<size_t>(ToolId::Canopy)] = std::make_unique<CanopyTool>(*this);
    tools_[static_cast<size_t>(ToolId::LightStrip)] = std::make_unique<LightStripTool>(*this);
    tools_[static_cast<size_t>(ToolId::Deck)] = std::make_unique<DeckTool>(*this);
    tools_[static_cast<size_t>(ToolId::Railing)] = std::make_unique<RailingTool>(*this);
    tools_[static_cast<size_t>(ToolId::SlatScreen)] = std::make_unique<SlatScreenTool>(*this);
    tools_[static_cast<size_t>(ToolId::Column)] = std::make_unique<ColumnTool>(*this);
    tools_[static_cast<size_t>(ToolId::Awning)] = std::make_unique<AwningTool>(*this);
    tools_[static_cast<size_t>(ToolId::Tower)] = std::make_unique<TowerTool>(*this);
    tools_[static_cast<size_t>(ToolId::Dormer)] = std::make_unique<DormerTool>(*this);
    tools_[static_cast<size_t>(ToolId::Site)] = std::make_unique<SiteTool>(*this);
    tools_[static_cast<size_t>(ToolId::BayWindow)] = std::make_unique<BayWindowTool>(*this);
    tools_[static_cast<size_t>(ToolId::CornerWindow)] = std::make_unique<CornerWindowTool>(*this);
    tools_[static_cast<size_t>(ToolId::FloorVoid)] = std::make_unique<FloorVoidTool>(*this);
    tools_[static_cast<size_t>(ToolId::Shell)] = std::make_unique<ShellTool>(*this);
    detection_ = new DetectionSession(*this, this);
    tools_[static_cast<size_t>(ToolId::Detect)] = std::make_unique<DetectTool>(*this);
    connect(detection_, &DetectionSession::changed, this, [this]() {
        if (canvas_ != nullptr)
            canvas_->setProposals(detection_->overlay());
    });
    canvas_->setTool(tool(active_));
    tool(active_)->activate();
    if (parent != nullptr)
        setFocus(parent->findChild<FloorFocus*>());
    connect(canvas_, &PlanCanvas::alignDragStarted, this, [this]() {
        if (const plynth::Floor* current = floor()) {
            alignFrom_ = current->imageOffset;
            alignKey_ = nextMergeKey();
        }
    });
    connect(canvas_, &PlanCanvas::alignDragged, this, [this](const QPointF& delta) {
        const std::optional<double> ppm = pixelsPerMetre();
        if (ppm.has_value() && *ppm > 0.0)
            moveImageTo(alignFrom_.x + delta.x() / *ppm, alignFrom_.y + delta.y() / *ppm);
    });
    connect(canvas_, &PlanCanvas::alignNudged, this, [this](const QPoint& direction, bool big) {
        nudgeImage(direction, big);
    });
}

// Stops detection and takes the tool away from the canvas, if the canvas is still there.
ToolController::~ToolController()
{
    detection_->blockSignals(true);
    detection_->setActive(false);
    if (canvas_ != nullptr)
        canvas_->setTool(nullptr);
}

// The tool object for an id, or null when that tool does not exist yet.
Tool* ToolController::tool(ToolId id) const
{
    return tools_[static_cast<size_t>(id)].get();
}

// Switches to another tool when it can be used now.
bool ToolController::setActive(ToolId id)
{
    if (id == active_)
        return true;
    if (!isAvailable(id))
        return false;
    tool(active_)->deactivate();
    active_ = id;
    canvas_->setTool(tool(active_));
    tool(active_)->activate();
    emit activeChanged(active_);
    emit gridChanged();
    hintChanged();
    return true;
}

// Select is always on. The others need a sheet, the drawing tools need a scale as well, and the Scale and
// Detect tools need a plan image.
bool ToolController::isAvailable(ToolId id) const
{
    return unavailableReason(id).isEmpty() && tool(id) != nullptr;
}

// Says why a tool cannot be used now, or an empty text when it can.
QString ToolController::unavailableReason(ToolId id) const
{
    if (id == ToolId::Select)
        return QString();
    if (tool(id) == nullptr)
        return tr("Not available yet");
    if (document_.isReadOnly())
        return tr("The project is read only");
    if ((id == ToolId::Scale || id == ToolId::Detect) && !canvas_->hasImage())
        return tr("Open a plan image first");
    if (!hasImage())
        return tr("Open a plan image first");
    if (id != ToolId::Scale && !pixelsPerMetre().has_value())
        return tr("Set the scale first (S)");
    if (id == ToolId::Furniture && catalog() == nullptr)
        return LibraryHost::noLibraryReason();
    if (id == ToolId::Stair) {
        const plynth::Floor* current = floor();
        if (current == nullptr || plynth::floorAbove(document_.plan(), current->id) == nullptr)
            return tr("Add a floor above first.");
    }
    if (id == ToolId::FloorVoid) {
        const plynth::Floor* current = floor();
        const std::optional<std::size_t> index = current ? plynth::floorIndex(document_.plan(), current->id) : std::nullopt;
        if (!index.has_value() || *index == 0)
            return tr("Show an upper floor first. A void opens that floor into the one below.");
    }
    if (id == ToolId::Site) {
        const plynth::Floor* current = floor();
        const plynth::Plan& plan = document_.plan();
        if (current == nullptr || plan.floors.empty() || plynth::groundLevelFloor(plan).id != current->id)
            return tr("Show the ground floor first. The site is drawn on its plan.");
    }
    return QString();
}

// Falls back to Select when the active tool is no longer allowed, then tells the views.
void ToolController::refreshAvailability()
{
    if (!isAvailable(active_)) {
        tool(active_)->deactivate();
        active_ = ToolId::Select;
        canvas_->setTool(tool(active_));
        tool(active_)->activate();
        emit activeChanged(active_);
        hintChanged();
    }
    emit availabilityChanged();
    emit gridChanged();
}

// Passes a document change to the active tool.
void ToolController::documentChanged(unsigned changes)
{
    if (!furnishRunning_)
        furnishedRoom_.clear();
    constexpr unsigned overlayChanges = plynth::Change::Content | plynth::Change::FloorImage |
                                        plynth::Change::Scale | plynth::Change::Floors | plynth::Change::Folder;
    if (changes & overlayChanges)
        refreshOverlay();
    tool(active_)->documentChanged(changes);
}

// Draws the shown floor over the plan: its marks, the faint floor below, and the image at its offset.
void ToolController::refreshOverlay()
{
    const std::string id = focus_ != nullptr ? focus_->floorId().toStdString() : std::string();
    if (prebuilt_.has_value() && prebuilt_->first == QString::fromStdString(id)) {
        canvas_->setOverlay(std::move(prebuilt_->second));
        prebuilt_.reset();
        canvas_->setGridStep(gridStepPixels());
        return;
    }
    prebuilt_.reset();
    const plynth::GeneratorLibrary* generators = library_ != nullptr ? &library_->generators() : nullptr;
    canvas_->setOverlay(id.empty() ? buildOverlay(document_.plan(), catalog(), generators)
                                   : buildOverlay(document_.plan(), id, catalog(), generators));
    canvas_->setGridStep(gridStepPixels());
}

// Gives a function that draws a floor's overlay on a worker thread.
std::function<OverlayData(const plynth::Plan&, const std::string&)> ToolController::overlayJob() const
{
    std::optional<plynth::LibraryPaths> paths;
    if (const plynth::AssetCatalog* open = catalog())
        paths = open->paths();
    const bool hasLibrary = library_ != nullptr;
    plynth::GeneratorLibrary generators;
    if (hasLibrary)
        generators = library_->generators();
    return [paths, hasLibrary, generators](const plynth::Plan& plan, const std::string& floorId) {
        std::unique_ptr<plynth::AssetCatalog> own;
        if (paths.has_value()) {
            plynth::Status status;
            own = plynth::AssetCatalog::open(*paths, status);
        }
        OverlayData overlay = buildOverlay(plan, floorId, own.get(), hasLibrary ? &generators : nullptr);
        cutOpenings(overlay);
        return overlay;
    };
}

// Keeps an overlay made ahead for the next refresh of that floor.
void ToolController::setPrebuiltOverlay(const QString& floorId, OverlayData overlay)
{
    prebuilt_ = std::make_pair(floorId, std::move(overlay));
}

// For checks: switches to the Stair tool and shows the preview of a drag between two places in metres. False
// when the tool is not available.
bool ToolController::showStairPreview(double fromX, double fromY, double toX, double toY)
{
    if (!setActive(ToolId::Stair))
        return false;
    static_cast<StairTool*>(tool(ToolId::Stair))->previewDrag(plynth::Vec2{fromX, fromY}, plynth::Vec2{toX, toY});
    return true;
}

// Switches to the Canopy tool and shows an outline being drawn, for checks.
bool ToolController::showCanopyDraft(const std::vector<plynth::Vec2>& corners)
{
    if (!setActive(ToolId::Canopy))
        return false;
    static_cast<CanopyTool*>(tool(ToolId::Canopy))->previewOutline(corners);
    return true;
}

// Adds a canopy as the Canopy tool does when its roof type is picked, for checks.
bool ToolController::placeCanopy(const std::vector<plynth::Vec2>& outline, const std::string& roofType)
{
    if (!isAvailable(ToolId::Canopy))
        return false;
    return static_cast<CanopyTool*>(tool(ToolId::Canopy))->placeOutline(outline, roofType);
}

// For checks: switches to the Deck tool and shows an outline being drawn, in metres, with the cursor at its last
// corner. False when the tool is not available.
bool ToolController::showDeckDraft(const std::vector<plynth::Vec2>& corners)
{
    if (!setActive(ToolId::Deck))
        return false;
    static_cast<DeckTool*>(tool(ToolId::Deck))->previewOutline(corners);
    return true;
}

// For checks: adds a deck with an outline in metres on the shown floor, as the Deck tool does, and selects it.
bool ToolController::placeDeck(const std::vector<plynth::Vec2>& corners)
{
    return static_cast<DeckTool*>(tool(ToolId::Deck))->placeDeck(corners);
}

// For checks: adds outside steps on the shown floor, as the Stair tool does, and selects them.
bool ToolController::placeOutsideSteps(plynth::Vec2 from, plynth::Vec2 toward, std::optional<double> rise)
{
    return static_cast<StairTool*>(tool(ToolId::Stair))->placeSteps(from, toward, rise);
}

// For checks: drags out a stair with the Stair tool and picks its type, as the mouse and the type menu do.
bool ToolController::placeStairForCheck(plynth::Vec2 from, plynth::Vec2 to, const std::string& type)
{
    if (!showStairPreview(from.x, from.y, to.x, to.y))
        return false;
    return static_cast<StairTool*>(tool(ToolId::Stair))->placeAs(type);
}

// Rounds a light position to the grid step of the project.
plynth::Vec2 ToolController::snapLight(plynth::Vec2 wanted, bool free) const
{
    const double step = document_.project().settings.gridSize;
    if (free || !snapToGrid_ || step <= 0.0)
        return wanted;
    return plynth::Vec2{std::round(wanted.x / step) * step, std::round(wanted.y / step) * step};
}

// Runs AddLightCommand on the shown floor and selects the new light.
bool ToolController::placeLight(plynth::Vec2 wanted, plynth::LightKind kind, bool free)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || document_.isReadOnly())
        return false;
    const plynth::Vec2 at = snapLight(wanted, free);
    plynth::LightMarker light;
    light.kind = kind;
    light.x = at.x;
    light.y = at.y;
    light.z = plynth::defaultLightHeight(kind, current->ceilingHeight);
    auto command = std::make_unique<plynth::AddLightCommand>(current->id, light);
    plynth::AddLightCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::Light, QString::fromStdString(raw->newLightId()));
    return true;
}

// Runs AddLightStripCommand with a line on the shown floor and selects the new strip.
bool ToolController::placeLightStrip(plynth::LightStripKind kind, const std::vector<plynth::Vec2>& points)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || document_.isReadOnly())
        return false;
    plynth::LightStrip strip;
    strip.kind = kind;
    for (const plynth::Vec2& point : points)
        strip.points.push_back(plynth::PlanXY{point.x, point.y});
    strip.z = plynth::defaultStripHeight(kind, current->ceilingHeight);
    auto command = std::make_unique<plynth::AddLightStripCommand>(current->id, strip);
    plynth::AddLightStripCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::LightStrip, QString::fromStdString(raw->newStripId()));
    return true;
}

// Runs AddLightStripCommand with step lights for a stair of the shown floor and selects them.
bool ToolController::placeStepStrip(const plynth::Id& stairId)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || document_.isReadOnly())
        return false;
    plynth::LightStrip strip;
    strip.kind = plynth::LightStripKind::Step;
    strip.stair = stairId;
    strip.z = plynth::defaultStripHeight(strip.kind, current->ceilingHeight);
    auto command = std::make_unique<plynth::AddLightStripCommand>(current->id, strip);
    plynth::AddLightStripCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::LightStrip, QString::fromStdString(raw->newStripId()));
    return true;
}

// For checks: switches to the Light strip tool and shows a line being drawn.
bool ToolController::showLightStripDraft(const std::vector<plynth::Vec2>& points)
{
    if (!setActive(ToolId::LightStrip))
        return false;
    static_cast<LightStripTool*>(tool(ToolId::LightStrip))->showDraft(points);
    return true;
}

// Runs AddRailingCommand with a line on the shown floor, standing on the deck it runs along, and selects it.
bool ToolController::placeRailing(const std::string& style, const std::vector<plynth::Vec2>& points, bool closed)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || document_.isReadOnly())
        return false;
    plynth::Railing railing;
    railing.style = style;
    railing.closed = closed;
    for (const plynth::Vec2& point : points)
        railing.points.push_back(plynth::PlanXY{point.x, point.y});
    if (const plynth::RailingStyle* found = plynth::findRailingStyle(style))
        railing.height = std::clamp(railing.height, found->minHeight(), found->maxHeight());
    railing.host = deckUnder(*current, points, std::max(snapRadiusMetres(), kDeckEdgeReach));
    auto command = std::make_unique<plynth::AddRailingCommand>(current->id, railing);
    plynth::AddRailingCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::Railing, QString::fromStdString(raw->newRailingId()));
    return true;
}

// Runs one AddRailingCommand for each open stretch of a deck's edge, grouped into one undo step.
bool ToolController::placeDeckRailings(const plynth::Id& deckId, const std::string& style)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || document_.isReadOnly())
        return false;
    const plynth::Deck* deck = plynth::findDeck(*current, deckId);
    if (deck == nullptr) {
        showMessage(tr("There is no deck %1 on this floor.").arg(fromCore(deckId)));
        return false;
    }
    const std::vector<std::vector<plynth::PlanXY>> lines = plynth::openDeckEdges(*current, *deck);
    if (lines.empty()) {
        showMessage(tr("Every edge of deck %1 is along a wall, so there is no open edge for a railing.").arg(fromCore(deckId)));
        return false;
    }
    plynth::Railing railing;
    railing.style = style;
    railing.host = deckId;
    if (const plynth::RailingStyle* found = plynth::findRailingStyle(style))
        railing.height = std::clamp(railing.height, found->minHeight(), found->maxHeight());
    auto group = std::make_unique<plynth::CommandGroup>(lines.size() == 1 ? "Add railing" : "Add railings");
    const plynth::AddRailingCommand* first = nullptr;
    for (const std::vector<plynth::PlanXY>& line : lines) {
        plynth::Railing one = railing;
        one.points = line;
        auto add = std::make_unique<plynth::AddRailingCommand>(current->id, one);
        if (first == nullptr)
            first = add.get();
        group->add(std::move(add));
    }
    if (!run(std::move(group)).ok())
        return false;
    selection_->set(SelectionKind::Railing, QString::fromStdString(first->newRailingId()));
    return true;
}

// Adds an awning on a wall face as the Awning tool does when it is clicked, for checks.
bool ToolController::placeAwning(const plynth::Id& wall, plynth::WallSide side)
{
    if (!isAvailable(ToolId::Awning))
        return false;
    return static_cast<AwningTool*>(tool(ToolId::Awning))->place(wall, side);
}

// Adds a bay window on a wall face as the Bay window tool does when it is clicked, for checks.
bool ToolController::placeBayWindow(const plynth::Id& wall, plynth::WallSide side, double offset)
{
    if (!isAvailable(ToolId::BayWindow))
        return false;
    return static_cast<BayWindowTool*>(tool(ToolId::BayWindow))->place(wall, side, offset);
}

// Adds a corner window at a point as the Corner window tool does when it is clicked, for checks.
bool ToolController::placeCornerWindow(const plynth::Id& point)
{
    if (!isAvailable(ToolId::CornerWindow))
        return false;
    return static_cast<CornerWindowTool*>(tool(ToolId::CornerWindow))->place(point);
}

// Adds a round shell as the Shell tool does when a drag ends, for checks.
bool ToolController::placeShell(plynth::Vec2 centre, double radius)
{
    if (!isAvailable(ToolId::Shell))
        return false;
    return static_cast<ShellTool*>(tool(ToolId::Shell))->place(centre, radius);
}

// Adds a slat screen on a wall face as the Slat screen tool does when it is clicked, for checks.
bool ToolController::placeSlatScreen(const plynth::Id& wall, plynth::WallSide side)
{
    if (!isAvailable(ToolId::SlatScreen))
        return false;
    return static_cast<SlatScreenTool*>(tool(ToolId::SlatScreen))->place(wall, side);
}

// For checks: switches to the Railing tool and shows a line being drawn.
bool ToolController::showRailingDraft(const std::vector<plynth::Vec2>& points)
{
    if (!setActive(ToolId::Railing))
        return false;
    static_cast<RailingTool*>(tool(ToolId::Railing))->showDraft(points);
    return true;
}

// Runs AddDormerCommand on the shown floor and selects the new dormer.
bool ToolController::placeDormer(const plynth::Dormer& values)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || document_.isReadOnly())
        return false;
    auto command = std::make_unique<plynth::AddDormerCommand>(current->id, values);
    plynth::AddDormerCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::Dormer, QString::fromStdString(raw->newDormerId()));
    return true;
}

// For checks: switches to the Dormer tool and shows the outline of a new dormer at a place in metres.
bool ToolController::showDormerPreview(double x, double y)
{
    if (!setActive(ToolId::Dormer))
        return false;
    static_cast<DormerTool*>(tool(ToolId::Dormer))->previewAt(plynth::Vec2{x, y});
    return true;
}

// Runs AddBoundaryCommand with a line on the plan of the ground floor and selects the new boundary.
bool ToolController::placeBoundary(plynth::BoundaryKind kind, const std::string& style,
                                   const std::vector<plynth::Vec2>& points, bool closed)
{
    if (document_.isReadOnly())
        return false;
    plynth::SiteBoundary boundary;
    boundary.kind = kind;
    boundary.closed = closed;
    if (kind == plynth::BoundaryKind::Fence && !style.empty())
        boundary.style = style;
    for (const plynth::Vec2& point : points)
        boundary.points.push_back(plynth::PlanXY{point.x, point.y});
    if (kind == plynth::BoundaryKind::Fence)
        if (const plynth::RailingStyle* found = plynth::findRailingStyle(boundary.style))
            boundary.height = std::clamp(boundary.height, found->minHeight(), found->maxHeight());
    auto command = std::make_unique<plynth::AddBoundaryCommand>(boundary);
    plynth::AddBoundaryCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::Site, QString::fromStdString(raw->newBoundaryId()));
    return true;
}

// Runs AddSiteSurfaceCommand with an outline and selects the new surface.
bool ToolController::placeSiteSurface(plynth::SiteSurfaceKind kind, const std::vector<plynth::Vec2>& outline)
{
    if (document_.isReadOnly())
        return false;
    plynth::SiteSurface surface;
    surface.kind = kind;
    for (const plynth::Vec2& point : outline)
        surface.outline.push_back(plynth::PlanXY{point.x, point.y});
    auto command = std::make_unique<plynth::AddSiteSurfaceCommand>(surface);
    plynth::AddSiteSurfaceCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::Site, QString::fromStdString(raw->newSurfaceId()));
    return true;
}

// Runs SetBoundaryCommand with one more gate and selects the gate the command named.
bool ToolController::placeGate(const plynth::Id& boundaryId, plynth::Vec2 near, bool sliding)
{
    if (document_.isReadOnly())
        return false;
    const plynth::SiteBoundary* boundary = plynth::findBoundary(document_.plan(), boundaryId);
    if (boundary == nullptr) {
        showMessage(tr("There is no fence or boundary wall %1.").arg(fromCore(boundaryId)));
        return false;
    }
    const plynth::LinePlace place = plynth::placeOnLine(plynth::boundaryLine(*boundary), near);
    plynth::Gate gate;
    gate.sliding = sliding;
    gate.width = std::min(gate.width, place.pieceEnd - place.pieceStart);
    gate.offset = std::clamp(place.offset, place.pieceStart + gate.width / 2.0, place.pieceEnd - gate.width / 2.0);
    const std::vector<plynth::Gate> before = boundary->gates;
    plynth::SiteBoundary values = *boundary;
    values.gates.push_back(gate);
    if (!run(std::make_unique<plynth::SetBoundaryCommand>(boundaryId, values)).ok())
        return false;
    const plynth::SiteBoundary* changed = plynth::findBoundary(document_.plan(), boundaryId);
    if (changed == nullptr)
        return true;
    for (const plynth::Gate& added : changed->gates) {
        const bool old = std::any_of(before.begin(), before.end(),
                                     [&](const plynth::Gate& entry) { return entry.id == added.id; });
        if (!old && !added.id.empty())
            selection_->set(SelectionKind::Site, QString::fromStdString(added.id));
    }
    return true;
}

// Runs SetSiteGroundCommand when the ground is off, then selects the ground.
bool ToolController::showGround()
{
    if (document_.isReadOnly())
        return false;
    plynth::SiteGround ground = document_.plan().site.ground;
    if (!ground.enabled) {
        ground.enabled = true;
        if (!run(std::make_unique<plynth::SetSiteGroundCommand>(ground)).ok())
            return false;
    }
    selection_->set(SelectionKind::Site, QString::fromLatin1(kGroundSelection));
    return true;
}

// For checks: switches to the Site tool, picks the mode and shows the line.
bool ToolController::showSiteTool(SiteMode mode, const std::vector<plynth::Vec2>& points)
{
    if (!setActive(ToolId::Site))
        return false;
    auto* site = static_cast<SiteTool*>(tool(ToolId::Site));
    site->setMode(mode);
    if (!points.empty())
        site->showDraft(points);
    return true;
}

// The one line hint of the active tool.
QString ToolController::hint() const
{
    return tool(active_)->hint();
}

// The longer help of a tool, for its tooltip.
QString ToolController::tooltip(ToolId id) const
{
    return tool(id)->tooltip();
}

// Tells the status bar the hint text may have changed.
void ToolController::hintChanged()
{
    emit hintTextChanged(hint());
}

// Follows the shown floor. Tools and detection start fresh when it changes.
void ToolController::setFocus(FloorFocus* focus)
{
    if (focus_ != nullptr)
        disconnect(focus_, nullptr, this, nullptr);
    focus_ = focus;
    if (focus_ != nullptr)
        connect(focus_, &FloorFocus::changed, this, [this]() { floorChanged(); });
}

// The shown floor, or the first one when no focus was given.
const plynth::Floor* ToolController::floor() const
{
    if (focus_ != nullptr)
        return focus_->floor();
    const plynth::Plan& plan = document_.plan();
    return plan.floors.empty() ? nullptr : &plan.floors.front();
}

// Another floor is shown: alignment ends, the active tool and detection drop their state.
void ToolController::floorChanged()
{
    setAlignImage(false);
    tool(active_)->floorChanged();
    detection_->floorChanged();
    refreshOverlay();
    refreshAvailability();
}

// True when the image cannot be aligned now: read only, no image on this floor, or no scale.
bool ToolController::alignRefusal() const
{
    return document_.isReadOnly() || floor() == nullptr || !floor()->image.has_value() || !canvas_->hasImage() ||
           !pixelsPerMetre().has_value();
}

// Turns alignment on or off. Turning on is refused without an image, a scale or write access.
void ToolController::setAlignImage(bool on)
{
    if (on && alignRefusal()) {
        if (document_.isReadOnly())
            showMessage(tr("The project is read only"));
        else if (!pixelsPerMetre().has_value())
            showMessage(tr("Set the scale first (S)"));
        else
            showMessage(tr("This floor has no plan image to align"));
        on = false;
    }
    if (on == alignImage_)
        return;
    alignImage_ = on;
    canvas_->setAlignMode(on);
    emit alignImageChanged(on);
    if (on)
        showNotice(tr("Drag the plan image to line it up. Arrow keys nudge it by 1 cm, Shift by 10 cm."));
}

// Moves the shown floor's image offset to a place. Moves in one drag share a merge key, so they undo as one.
void ToolController::moveImageTo(double dx, double dy)
{
    const plynth::Floor* current = floor();
    if (current == nullptr)
        return;
    run(std::make_unique<plynth::SetFloorImageOffsetCommand>(current->id, plynth::ImageOffset{dx, dy}, true,
                                                             alignKey_));
}

// Moves the image by 1 cm, or 10 cm when big. Each key press is its own undo step.
void ToolController::nudgeImage(const QPoint& direction, bool big)
{
    const plynth::Floor* current = floor();
    if (current == nullptr)
        return;
    const double step = big ? 0.10 : 0.01;
    run(std::make_unique<plynth::SetFloorImageOffsetCommand>(
        current->id,
        plynth::ImageOffset{current->imageOffset.x + direction.x() * step, current->imageOffset.y + direction.y() * step},
        true, nextMergeKey()));
}

// Pixels per metre the plan is drawn with: its scale, or the fixed blank sheet scale for a plan without an
// image. Empty while a plan image waits for its scale.
std::optional<double> ToolController::pixelsPerMetre() const
{
    return plynth::viewPixelsPerMetre(document_.plan());
}

// True when the shown floor has a sheet to draw on: its plan image or a blank sheet.
bool ToolController::hasImage() const
{
    return canvas_->hasSheet();
}

// Turns the pixel snap radius of the theme into metres with the zoom and the scale.
double ToolController::snapRadiusMetres() const
{
    const std::optional<double> ppm = pixelsPerMetre();
    if (!ppm.has_value() || canvas_->zoom() <= 0.0)
        return 0.0;
    return Theme::instance().snapRadius() / canvas_->zoom() / *ppm;
}

// Sets what the Furniture tool places: floor, wall or ceiling items.
void ToolController::setFurnitureMount(plynth::ItemMountKind mount)
{
    if (furnitureMount_ == mount)
        return;
    furnitureMount_ = mount;
    emit furnitureMountChanged();
}

// Turns snapping to the grid on or off.
void ToolController::setSnapToGrid(bool on)
{
    if (snapToGrid_ == on)
        return;
    snapToGrid_ = on;
    emit gridChanged();
}

// Keeps new tool settings and tells the panel and the tool.
void ToolController::setOpeningSettings(const OpeningToolSettings& settings)
{
    openingSettings_ = settings;
    emit openingSettingsChanged();
    if (active_ == ToolId::Opening)
        tool(ToolId::Opening)->documentChanged(0);
}

// Builds an opening from the tool settings and the project's default sizes for its type.
plynth::Opening ToolController::newOpening(const plynth::Id& wall, double offset) const
{
    plynth::Opening opening = plynth::defaultOpening(document_.project().settings.defaults, openingSettings_.type);
    opening.wall = wall;
    opening.offset = offset;
    opening.shape = openingSettings_.shape;
    opening.hinge = openingSettings_.hinge;
    opening.swing = openingSettings_.swing;
    return opening;
}

// Sets the thickness used for new walls.
void ToolController::setNewWallThickness(double metres)
{
    if (metres <= 0.0 || metres == newWallThickness_)
        return;
    newWallThickness_ = metres;
    emit newWallThicknessChanged(metres);
}

// The grid step on the plan image, shown only while the Wall tool is active and snapping to the grid.
double ToolController::gridStepPixels() const
{
    const std::optional<double> ppm = pixelsPerMetre();
    if (active_ != ToolId::Wall || !snapToGrid_ || !ppm.has_value())
        return 0.0;
    return document_.project().settings.gridSize * *ppm;
}

// The open catalog, or null when no library is open.
plynth::AssetCatalog* ToolController::catalog() const
{
    return library_ != nullptr ? library_->catalog() : nullptr;
}

// The furniture picker, a child of the canvas so it draws over the plan and in screenshots. It is given the
// shown floor's ceiling height each time it is asked for, so generator sizes match that floor.
FurniturePicker& ToolController::picker(QWidget* over)
{
    QWidget* parent = over != nullptr ? over : static_cast<QWidget*>(canvas_.data());
    if (picker_ == nullptr)
        picker_ = new FurniturePicker(*library_, parent);
    else if (picker_->parentWidget() != parent)
        picker_->setParent(parent);
    const plynth::Floor* current = floor();
    picker_->setCeilingHeight(current != nullptr ? current->ceilingHeight : plynth::kDefaultCeilingHeight);
    return *picker_;
}

// Opens the picker for one choice. The connections end when the choice is made or the picker closes.
void ToolController::pickAsset(QWidget* over, const QPoint& anchor, const QString& roomType,
                               std::function<void(const QString&)> chosen)
{
    if (library_ == nullptr || catalog() == nullptr)
        return;
    FurniturePicker& shown = picker(over);
    QObject::disconnect(pickChosen_);
    QObject::disconnect(pickDismissed_);
    pickChosen_ = connect(&shown, &FurniturePicker::assetChosen, this, [this, chosen](const QString& id) {
        QObject::disconnect(pickChosen_);
        QObject::disconnect(pickDismissed_);
        chosen(id);
    });
    pickDismissed_ = connect(&shown, &FurniturePicker::dismissed, this, [this]() {
        QObject::disconnect(pickChosen_);
        QObject::disconnect(pickDismissed_);
    });
    shown.openAt(anchor, roomType);
}

// Checks the asset, works out the flush pose on the wall face and runs PlaceItemCommand.
bool ToolController::placeWallAsset(const QString& assetId, const plynth::Id& wallId, plynth::WallSide side,
                                    double offset)
{
    const plynth::Floor* current = floor();
    plynth::AssetCatalog* assets = catalog();
    if (current == nullptr)
        return false;
    if (assets == nullptr) {
        showMessage(LibraryHost::noLibraryReason());
        return false;
    }
    const plynth::Wall* wall = plynth::findWall(*current, wallId);
    if (wall == nullptr)
        return false;
    const plynth::ItemAsset asset = plynth::itemAssetFor(*assets, assetId.toStdString());
    if (!asset.status.ok()) {
        showMessage(fromCore(asset.status.message));
        return false;
    }
    const plynth::ItemPose pose = plynth::wallItemPose(*current, *wall, side, offset, asset.size);
    if (!pose.status.ok()) {
        showMessage(fromCore(pose.status.message));
        return false;
    }
    plynth::Item item;
    item.asset = assetId.toStdString();
    item.size = asset.size;
    item.x = pose.position.x;
    item.y = pose.position.y;
    item.rotation = pose.rotation;
    item.wall = wallId;
    item.z = plynth::defaultWallItemZ(document_.project().settings.defaults, asset.size.height);
    auto command = std::make_unique<plynth::PlaceItemCommand>(current->id, item);
    const plynth::PlaceItemCommand* raw = command.get();
    if (!run(std::move(command)).ok())
        return false;
    selection_->set(SelectionKind::Item, QString::fromStdString(raw->itemId()));
    return true;
}

// True while the picker is showing.
bool ToolController::pickerOpen() const
{
    return picker_ != nullptr && picker_->isOpen();
}

// Rounds the wanted centre to the grid and slides the footprint flush to wall faces near it.
plynth::Vec2 ToolController::snapItem(const plynth::Item& item, plynth::Vec2 wanted, bool free) const
{
    const plynth::Floor* current = floor();
    if (current == nullptr)
        return wanted;
    plynth::ItemSnapOptions options;
    if (!free) {
        if (snapToGrid_)
            options.gridSize = document_.project().settings.gridSize;
        options.radius = snapRadiusMetres();
    }
    return plynth::snapItemPosition(*current, item, wanted, options).position;
}

// Checks the asset, snaps the place, runs PlaceItemCommand and selects the new item.
bool ToolController::placeAsset(const QString& assetId, plynth::Vec2 wanted, bool free, plynth::ItemMountKind mount)
{
    const plynth::Floor* current = floor();
    plynth::AssetCatalog* assets = catalog();
    if (current == nullptr)
        return false;
    if (assets == nullptr) {
        showMessage(LibraryHost::noLibraryReason());
        return false;
    }
    const plynth::ItemAsset asset = plynth::itemAssetFor(*assets, assetId.toStdString());
    if (!asset.status.ok()) {
        showMessage(fromCore(asset.status.message));
        return false;
    }
    plynth::Item item;
    item.asset = assetId.toStdString();
    item.size = asset.size;
    if (mount == plynth::ItemMountKind::Wall) {
        const plynth::Id wallId = plynth::nearestWallForMount(*current, wanted, std::max(snapRadiusMetres(), 0.5));
        if (wallId.empty()) {
            showMessage(tr("No wall is near the click. Click closer to a wall."));
            return false;
        }
        item.x = wanted.x;
        item.y = wanted.y;
        item.wall = wallId;
        const plynth::WallItemSpot spot = plynth::wallItemSpot(*current, item);
        if (!spot.valid) {
            showMessage(tr("That wall has no valid shape."));
            return false;
        }
        return placeWallAsset(assetId, wallId, spot.side, spot.offset);
    }
    const plynth::Vec2 at = snapItem(item, wanted, free);
    item.x = at.x;
    item.y = at.y;
    if (mount == plynth::ItemMountKind::Ceiling) {
        if (plynth::roomAt(*current, at).empty()) {
            showMessage(tr("The click is not in a room, so there is no ceiling to hang from."));
            return false;
        }
        item.onCeiling = true;
    }
    return placeFloorItem(std::move(item));
}

// Makes the item a generator item would be at the default values and the floor's ceiling height.
std::optional<plynth::Item> ToolController::generatorItem(const QString& generatorId) const
{
    const plynth::Floor* current = floor();
    if (current == nullptr || library_ == nullptr)
        return std::nullopt;
    const plynth::GeneratorInfo* info = library_->generators().find(generatorId.toStdString());
    if (info == nullptr)
        return std::nullopt;
    const plynth::GeneratorPlacement placement =
        plynth::makeGeneratorUse(*info, plynth::defaultGeneratorParams(*info, current->ceilingHeight));
    if (!placement.status.ok())
        return std::nullopt;
    plynth::Item item;
    item.generator = placement.use;
    item.size = placement.size;
    return item;
}

// Places a generator with its default values, snapped, through PlaceItemCommand, and selects it.
bool ToolController::placeGenerator(const QString& generatorId, plynth::Vec2 wanted, bool free)
{
    const plynth::Floor* current = floor();
    if (current == nullptr)
        return false;
    if (library_ == nullptr || library_->generators().find(generatorId.toStdString()) == nullptr) {
        showMessage(tr("That generator is not in the library."));
        return false;
    }
    std::optional<plynth::Item> made = generatorItem(generatorId);
    if (!made.has_value()) {
        showMessage(tr("This generator cannot be placed with its default values."));
        return false;
    }
    plynth::Item item = *made;
    const plynth::Vec2 at = snapItem(item, wanted, free);
    item.x = at.x;
    item.y = at.y;
    return placeFloorItem(std::move(item));
}

// Turns the selected floor item with RotateItemCommand. Each key press is its own undo step.
bool ToolController::turnSelectedItem(double degrees)
{
    const plynth::Floor* current = floor();
    if (current == nullptr || selection_->kind() != SelectionKind::Item || document_.isReadOnly())
        return false;
    const plynth::Item* item = plynth::findItem(*current, selection_->id().toStdString());
    if (item == nullptr)
        return false;
    return run(std::make_unique<plynth::RotateItemCommand>(item->id, plynth::normalizeRotation(item->rotation + degrees))).ok();
}

// Finds the name of an item's asset or generator in the library.
QString ToolController::itemName(const plynth::Item& item) const
{
    if (plynth::isGeneratorItem(item)) {
        const plynth::GeneratorInfo* info =
            library_ != nullptr ? library_->generators().find(item.generator->name) : nullptr;
        return fromCore(info != nullptr ? info->name : item.generator->name);
    }
    if (plynth::AssetCatalog* assets = catalog())
        if (const std::optional<plynth::AssetRecord> record = assets->asset(item.asset))
            return fromCore(record->name);
    return fromCore(item.asset);
}

// Shows the stacking question with its three answers. A flat dropped item, such as a rug, offers Under it first.
StackChoice ToolController::askStack(const plynth::Item& dropped, const plynth::Item& other)
{
    const QString droppedName = itemName(dropped);
    const QString otherName = itemName(other);
    QMessageBox box(dialogParent_.data());
    box.setIcon(QMessageBox::NoIcon);
    box.setWindowTitle(tr("Stack items"));
    box.setTextFormat(Qt::PlainText);
    box.setText(tr("%1 is over %2. Where should it go?").arg(droppedName, otherName));
    QPushButton* top = box.addButton(tr("On top"), QMessageBox::AcceptRole);
    QPushButton* under = box.addButton(tr("Under it"), QMessageBox::AcceptRole);
    QPushButton* both = box.addButton(tr("Both on the floor"), QMessageBox::RejectRole);
    top->setToolTip(tr("Stand %1 on top of %2").arg(droppedName, otherName));
    under->setToolTip(tr("Keep %1 on the floor and stand %2 on it").arg(droppedName, otherName));
    both->setToolTip(tr("Keep both items on the floor. Neither stands on the other"));
    box.setDefaultButton(dropped.size.height < plynth::kUnderlayHeight ? under : top);
    box.setEscapeButton(both);
    box.exec();
    if (box.clickedButton() == top)
        return StackChoice::OnTop;
    if (box.clickedButton() == under)
        return StackChoice::Under;
    return StackChoice::Floor;
}

// Picks the stacking command for a choice from how the two items stand now.
std::unique_ptr<plynth::Command> ToolController::stackCommand(const plynth::Id& item, const plynth::Id& other,
                                                              StackChoice choice) const
{
    const plynth::Floor* current = floor();
    const plynth::Item* moving = current != nullptr ? plynth::findItem(*current, item) : nullptr;
    if (moving == nullptr)
        return nullptr;
    const plynth::Item* lower = other.empty() ? nullptr : plynth::findItem(*current, other);
    switch (choice) {
    case StackChoice::OnTop:
        if (lower == nullptr || moving->on == other)
            return nullptr;
        return std::make_unique<plynth::SetItemOnCommand>(item, other);
    case StackChoice::Under:
        if (lower == nullptr || lower->on == item)
            return nullptr;
        return std::make_unique<plynth::PutItemUnderCommand>(item, other);
    case StackChoice::Floor:
        if (!moving->on.has_value())
            return nullptr;
        return std::make_unique<plynth::SetItemOnCommand>(item, std::nullopt);
    }
    return nullptr;
}

// Runs the command for a stack choice. Nothing runs when the items already stand that way.
bool ToolController::stackItem(const plynth::Id& item, const plynth::Id& other, StackChoice choice)
{
    if (document_.isReadOnly())
        return false;
    std::unique_ptr<plynth::Command> command = stackCommand(item, other, choice);
    if (command == nullptr)
        return false;
    return run(std::move(command)).ok();
}

// Looks at what is under a dragged item's centre once it is let go, and stacks it or asks.
void ToolController::settleDroppedItem(const plynth::Id& itemId, bool moved)
{
    const plynth::Floor* current = floor();
    const plynth::Item* found = current != nullptr ? plynth::findItem(*current, itemId) : nullptr;
    if (found == nullptr || found->wall.has_value() || document_.isReadOnly())
        return;
    const plynth::Item item = *found;
    std::unique_ptr<plynth::Command> stack;
    if (const std::optional<plynth::Id> underlay = plynth::automaticStackTarget(*current, item.x, item.y, item.id)) {
        if (item.on != *underlay)
            stack = std::make_unique<plynth::SetItemOnCommand>(item.id, *underlay);
    } else if (const std::optional<plynth::Id> other = plynth::stackTargetAt(*current, item.x, item.y, item.id)) {
        const plynth::Item* lower = plynth::findItem(*current, *other);
        if (lower == nullptr || item.on == *other)
            return;
        const plynth::Item below = *lower;
        stack = stackCommand(item.id, below.id, askStack(item, below));
    }
    if (stack == nullptr)
        return;
    const plynth::Vec2 at{item.x, item.y};
    if (moved && document_.canUndo() && document_.undoName() == plynth::MoveItemCommand(item.id, at).name()) {
        // The drag is already one undo step. It runs again in one group with the choice, so one undo takes both
        // back.
        document_.undo();
        auto group = std::make_unique<plynth::CommandGroup>(stack->name());
        group->add(std::make_unique<plynth::MoveItemCommand>(item.id, at));
        group->add(std::move(stack));
        if (!run(std::move(group)).ok())
            run(std::make_unique<plynth::MoveItemCommand>(item.id, at));
        return;
    }
    run(std::move(stack));
}

// Stands a new item on the underlay under its centre, or asks once the drop has finished when it lands on
// another item, so the question never opens inside a drag and drop.
bool ToolController::placeFloorItem(plynth::Item item)
{
    const plynth::Floor* current = floor();
    if (current == nullptr)
        return false;
    if (item.onCeiling)
        return placeStacked(current->id, std::move(item), {}, StackChoice::Floor);
    if (const std::optional<plynth::Id> underlay = plynth::automaticStackTarget(*current, item.x, item.y, {})) {
        item.on = *underlay;
    } else if (const std::optional<plynth::Id> other = plynth::stackTargetAt(*current, item.x, item.y, {})) {
        const plynth::Id floorId = current->id;
        const plynth::Id otherId = *other;
        QTimer::singleShot(0, this, [this, floorId, item, otherId]() {
            const plynth::Floor* shown = floor();
            const plynth::Item* lower =
                shown != nullptr && shown->id == floorId ? plynth::findItem(*shown, otherId) : nullptr;
            if (lower == nullptr) {
                placeStacked(floorId, item, {}, StackChoice::Floor);
                return;
            }
            const plynth::Item below = *lower;
            placeStacked(floorId, item, otherId, askStack(item, below));
        });
        return true;
    }
    return placeStacked(current->id, std::move(item), {}, StackChoice::Floor);
}

// Places the new item on top of the other one, under it, or on the floor beside it, as one undo step.
bool ToolController::placeStacked(const plynth::Id& floorId, plynth::Item item, const plynth::Id& other,
                                  StackChoice choice)
{
    plynth::Id placed;
    if (choice == StackChoice::Under && !other.empty()) {
        auto command = std::make_unique<PlaceUnderCommand>(floorId, std::move(item), other);
        const PlaceUnderCommand* raw = command.get();
        if (!run(std::move(command)).ok())
            return false;
        placed = raw->itemId();
    } else {
        if (choice == StackChoice::OnTop && !other.empty())
            item.on = other;
        auto command = std::make_unique<plynth::PlaceItemCommand>(floorId, std::move(item));
        const plynth::PlaceItemCommand* raw = command.get();
        if (!run(std::move(command)).ok())
            return false;
        placed = raw->itemId();
    }
    selection_->set(SelectionKind::Item, QString::fromStdString(placed));
    return true;
}

// True when the picker is not open or its preview has no model waiting.
bool ToolController::pickerPreviewReady() const
{
    return picker_ == nullptr || !picker_->isVisible() || picker_->previewReady();
}

// Switches to the Furniture tool and opens its picker at a place, anchored where that place is on screen.
bool ToolController::showFurniturePicker(double x, double y, const QString& hoverAsset)
{
    const std::optional<double> ppm = pixelsPerMetre();
    if (!ppm.has_value() || !setActive(ToolId::Furniture))
        return false;
    auto* furniture = static_cast<FurnitureTool*>(tool(ToolId::Furniture));
    const QPoint view = canvas_->viewport()->mapTo(canvas_, canvas_->sceneToView(QPointF(x * *ppm, y * *ppm)).toPoint());
    furniture->openAt(plynth::Vec2{x, y}, view);
    if (!hoverAsset.isEmpty())
        furniture->hover(hoverAsset);
    return true;
}

// Runs a command and shows its refusal as a message instead of a dialog.
plynth::Status ToolController::run(std::unique_ptr<plynth::Command> command)
{
    const plynth::Status status = document_.execute(NumberDrag::joinDrag(std::move(command)));
    if (!status.ok())
        showMessage(fromCore(status.message));
    return status;
}

// Shows a refusal in the status bar.
void ToolController::showMessage(const QString& text)
{
    emit message(text);
}

// Shows plain news in the status bar.
void ToolController::showNotice(const QString& text)
{
    emit notice(text);
}

}
