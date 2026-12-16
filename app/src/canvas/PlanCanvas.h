#pragma once

#include <QGraphicsView>
#include <QImage>
#include <QLineF>
#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QString>
#include <QVector>

#include "canvas/LabelPlacer.h"
#include "document/Selection.h"

class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QGraphicsPixmapItem;
class QGraphicsScene;

namespace plynth::app {

class Compass;
class ZoomPill;
class Tool;

// One wall of the overlay: its band as drawn, with curves and rounded corners, in scene units (image pixels).
struct OverlayWall {
    QString id;
    QPainterPath band;
    QPainterPath outline;
    QPainterPath top; // where the top of a leaning or battered wall lies, drawn dashed; empty for an upright wall
};

// One opening of the overlay, in scene units. The footprint is the cut through the wall band. A door has
// a leaf and the arc it sweeps, a window has two thin lines along the wall. type is 0 plain, 1 door, 2 window.
struct OverlayOpening {
    QString id;
    int type = 0;
    QPolygonF footprint;
    QLineF startJamb;
    QLineF endJamb;
    QLineF leaf;
    QPolygonF arc;
    QPolygonF glassA;
    QPolygonF glassB;
    bool problem = false;
    bool valid = false;
};

// One point of the overlay, in scene units.
struct OverlayPoint {
    QString id;
    QPointF position;
};

// One room of the overlay. floor is the floor area with its holes, label is where the name goes.
struct OverlayRoom {
    QString id;
    QPainterPath floor;
    QPointF label;
    QString name;
    QString area;
};

// One placed item of the overlay, in scene units. The footprint corners are in itemFootprint order: back
// right, back left, front left, front right. front is the unit direction the item faces.
struct OverlayItem {
    QString id;
    QPolygonF footprint;
    QPolygonF outline; // the outline seen from above when the item is tilted (itemTiltedOutline); empty when upright
    QPointF front;
    QString label;   // the asset or generator name, "Missing asset", "Missing generator" or "Needs <add-on>"
    QString detail;  // the words of a missing asset or generator id, or the name of a generator that needs an add-on, in mono
    QString tip;     // the problem sentences, one per line
    bool wall = false;
    bool problem = false;
    bool missing = false;
    bool unavailable = false;  // a generator item whose add-on is off
    bool otherProblem = false; // a problem other than an unavailable generator
    // Set when the asset carries lights: the item is drawn as a light fixture symbol, from the asset's own light data.
    bool lamp = false;
    int lampMount = 0;         // 0 standing, 1 wall, 2 ceiling
    bool lampRect = false;     // the asset's first light is a rect light
};

// One problem of the last build, drawn as an amber triangle over its object. position is in scene units.
struct ProblemMarker {
    QPointF position;
    bool error = false;
    QString tip;
};

// One piece of a stair on the plan, in scene units. part is 0 for a step, 1 for a landing and 2 for the
// column of a spiral stair.
struct OverlayStairStep {
    QPolygonF outline;
    int part = 0;
};

// One stair, in scene units: its steps, the outline of the whole footprint, the walk line with its arrow and
// the point where it reaches the floor above. For a stair of the shown floor id is its id; for one arriving from
// below id is its id too and from names the floor it starts on. A ramp is drawn as a sloped arrow with its slope.
struct OverlayStair {
    QString id;
    QString from;
    QVector<OverlayStairStep> steps;
    QPolygonF footprint;
    QPolygonF walkLine;
    QPointF origin;
    QPointF arrival;
    QString tip;     // the problem sentences, one per line
    bool problem = false;
    bool ramp = false;
    QString slope;   // a ramp's slope as text, such as "15.0 %"
    QString asset;   // the name of the asset an asset stair is built from, empty for steps
};

// One roof section of the shown floor, in scene units. id is "<floor id>:<index>", the way Selection holds it.
// The arrow is set when the type has a direction: a ridge line for a gable or sawtooth roof (ridge is true) and
// the way a shed falls.
struct OverlayRoof {
    QString id;
    QPainterPath area;
    QPointF labelPoint;
    QString label;
    QString tip;
    bool arrow = false;
    QPointF arrowFrom;
    QPointF arrowTo;
    bool ridge = false;
};

// One light marker of the shown floor, in scene units. kind is 0 ceiling, 1 wall and 2 standing. tip is its
// kind and height for the tooltip.
struct OverlayLight {
    QString id;
    QPointF position;
    int kind = 0;
    QPointF facing{0.0, -1.0}; // the unit direction a wall light faces into the room, from its rotation
    bool rect = false;         // its fixture's light is a long rect light
    QString tip;
};

// One canopy of the shown floor, in scene units: its outline as drawn, where its id goes, and the generator items
// standing inside it, which hold it up as posts. tip names it, its roof type and its height.
struct OverlayCanopy {
    QString id;
    QPainterPath area;
    QPointF labelPoint;
    QString label;
    QString tip;
    QVector<QPolygonF> posts;
};

// One light strip of the shown floor, in scene units. pieces are the lines it is drawn as: its own line, or for
// step lights the nose of every step of its stair. points are the points that can be dragged, empty for step
// lights. tip is its kind, height and power for the tooltip, then its problem when it has one.
struct OverlayLightStrip {
    QString id;
    QString label;
    QVector<QPolygonF> pieces;
    QPolygonF points;
    bool step = false;
    bool problem = false;
    QString tip;
};

// One dormer of the shown floor, in scene units. footprint is its cut in the roof, empty when it stands on no
// pitched roof. front is the middle of its front, facing the unit direction its front faces on the plan (zero
// without a roof under it) and width its width across the front. tip is its kind, id, width and problems.
struct OverlayDormer {
    QString id;
    QString label;
    QPolygonF footprint;
    QPointF front;
    QPointF facing;
    double width = 0.0;
    bool shed = false;
    bool problem = false;
    QString tip;
};

// One drawn railing of the shown floor, in scene units. line is the line it is drawn as, closed back to its first
// point when the railing is closed. points are its own points, the handles that can be dragged. posts are where its
// style stands posts. Each joint is where two glass panels meet, from that place a short way along the run. tip is
// its style, height and what it stands on for the tooltip, then its problems.
struct OverlayRailing {
    QString id;
    QString label;
    QPolygonF line;
    QPolygonF points;
    QVector<QPointF> posts;
    QVector<QLineF> joints;
    bool glass = false;
    bool problem = false;
    QString tip;
};

// One slat screen of the shown floor, in scene units. slats are the plan footprints of its vertical slats, or the one
// band of a horizontal screen, and area is the whole footprint. tip is its size and what is wrong with it.
struct OverlaySlatScreen {
    QString id;
    QVector<QPolygonF> slats;
    QPolygonF area;
    bool problem = false;
    QString tip;
};

// One decal of the shown floor, in scene units: its footprint on the plan, a thin strip on the wall face for a wall decal
// and the turned rectangle for a floor or ceiling decal. ceiling marks one on the ceiling, drawn dashed.
struct OverlayDecal {
    QString id;
    QPolygonF shape;
    bool wall = false;
    bool ceiling = false;
    bool problem = false;
};

// An opening of a shell as the canvas draws it, in scene units: span is the stretch of the outline it cuts, inward the
// unit direction from the outline toward the shell's centre, and kind 0 for a door, 1 for a window and 2 for a plain
// hole. leftOut is true when the build leaves it out.
struct OverlayShellOpening {
    QString id;
    int kind = 0;
    QLineF span;
    QPointF inward;
    bool leftOut = false;
};

// One shell building of the shown floor, in scene units: the outline of its foot, its centre, its openings, and a
// tooltip with its type and size and what is wrong with it.
struct OverlayShell {
    QString id;
    QPolygonF outline;
    QPointF centre;
    QVector<OverlayShellOpening> openings;
    bool problem = false;
    QString tip;
};

// One pergola of the shown floor, in scene units: its outline, the places of its posts, the centre lines of its rafters,
// and a tooltip with its size and what is wrong with it.
struct OverlayPergola {
    QString id;
    QPolygonF outline;
    QVector<QPointF> posts;
    QVector<QLineF> rafters;
    bool problem = false;
    QString tip;
};

// One column of the shown floor, in scene units: the outline of its foot, its centre and its tooltip.
struct OverlayColumn {
    QString id;
    QPolygonF outline;
    QPointF centre;
    bool problem = false;
    QString tip;
};

// One awning of the shown floor, in scene units: area is its footprint, the strip between the wall face and its front
// edge along the stretch it covers. tip is its size and what is wrong with it.
struct OverlayAwning {
    QString id;
    QPolygonF area;
    bool problem = false;
    QString tip;
};

// One band or cornice of the shown floor, in scene units: a line along each outside wall face it covers.
struct OverlayBand {
    QString id;
    bool cornice = false;
    QVector<QPolygonF> lines;
};

// One bay window of the shown floor, in scene units: area is the outline of the bay standing out from its wall face,
// closed along the wall. tip is its size and what is wrong with it.
struct OverlayBayWindow {
    QString id;
    QPolygonF area;
    bool problem = false;
    QString tip;
};

// One deck of the shown floor, in scene units: its outline, where its id label goes, the direction its boards
// run (a unit vector along its longest edge) and its top and problem sentences for the tooltip.
struct OverlayDeck {
    QString id;
    QString label;
    QPolygonF outline;
    QPointF labelPoint;
    QPointF boards{1.0, 0.0};
    QString tip;
    bool problem = false;
};

// One stair core whose range holds the shown floor, in scene units: the outline of the centre line of its walls and
// the edge that has its door. Drawn only, not selectable.
struct OverlayStairCore {
    QString id;
    QString label;
    QPolygonF outline;
    int doorEdge = 0;
};

// One flat site surface (a path, driveway, paving or lawn) on the plan of the ground floor, in scene units. kind is
// 0 path, 1 driveway, 2 paving and 3 lawn. tip is its kind, thickness and problems for the tooltip.
struct OverlaySiteSurface {
    QString id;
    QPolygonF outline;
    int kind = 0;
    bool problem = false;
    QString tip;
};

// One gate of a site boundary, in scene units: from and to are the ends of its opening along the line, from
// being the hinge side of a swinging gate. tip is its kind and width for the tooltip.
struct OverlayGate {
    QString id;
    QPointF from;
    QPointF to;
    bool sliding = false;
    QString tip;
};

// One fence or boundary wall on the plan of the ground floor, in scene units. line is closed back to its first
// point when the boundary is closed, and runs are the pieces of it left between the gates. points are its own
// points, the handles that can be dragged.
struct OverlaySiteBoundary {
    QString id;
    QPolygonF line;
    QVector<QPolygonF> runs;
    QPolygonF points;
    bool wall = false;
    bool problem = false;
    QVector<OverlayGate> gates;
    QString tip;
};

// Everything the canvas draws over the plan image.
struct OverlayData {
    QVector<OverlayItem> items;
    QVector<OverlayWall> walls;
    QVector<OverlayOpening> openings;
    QVector<OverlayPoint> points;
    QVector<OverlayRoom> rooms;
    // Where the plan image sits, in scene units: the floor's image offset times the scale.
    QPointF imageOffset;
    // True for a floor without a plan image: the canvas shows a blank sheet of blankSheetRect, in scene units.
    bool blankSheet = false;
    QRectF blankSheetRect;
    double blankGridStep = 0.0;
    // The walls of the floor below, drawn faint under everything else. Not selectable.
    QPainterPath below;
    // The stairs of the shown floor, and the ones that arrive on it from the floor below (locked, not selectable).
    QVector<OverlayStair> stairs;
    QVector<OverlayStair> arriving;
    // The roof sections of the shown floor, drawn when roof sections are shown.
    QVector<OverlayRoof> roofs;
    // The light markers of the shown floor only. Other floors' lights are never drawn.
    QVector<OverlayLight> lights;
    // The canopies of the shown floor.
    QVector<OverlayCanopy> canopies;
    // Where the floor above reaches past the shown floor, drawn as a dashed outline. Not selectable.
    QPainterPath overhang;
    QString overhangTip;
    // The openings that double height rooms of the floor below make in the shown floor, drawn as a dashed outline with a
    // light hatch. Not selectable.
    QPainterPath gallery;
    QString galleryTip;
    // The light strips of the shown floor only.
    QVector<OverlayLightStrip> lightStrips;
    // The decks of the shown floor, drawn under the rooms and walls with a board hatch and their id.
    QVector<OverlayDeck> decks;
    // The stair cores that run through the shown floor.
    QVector<OverlayStairCore> stairCores;
    // The drawn railings of the shown floor only.
    QVector<OverlayRailing> railings;
    // The dormers of the shown floor.
    QVector<OverlayDormer> dormers;
    // The slat screens of the shown floor.
    QVector<OverlaySlatScreen> slatScreens;
    // The decals of the shown floor.
    QVector<OverlayDecal> decals;
    // The shell buildings of the shown floor.
    QVector<OverlayShell> shells;
    // The pergolas of the shown floor.
    QVector<OverlayPergola> pergolas;
    // The columns of the shown floor.
    QVector<OverlayColumn> columns;
    // The awnings of the shown floor.
    QVector<OverlayAwning> awnings;
    // The site round the building, only while the ground floor is shown.
    QVector<OverlaySiteSurface> siteSurfaces;
    QVector<OverlaySiteBoundary> siteBoundaries;
    // The bands and cornices of the shown floor.
    QVector<OverlayBand> bands;
    // The bay windows of the shown floor.
    QVector<OverlayBayWindow> bayWindows;
};

// One proposed wall, in scene units.
struct ProposalWall {
    QPointF from;
    QPointF to;
    double thickness = 0.0;
};

// One proposed opening: its centre, the direction of its wall, the wall thickness and the gap width.
// kind is 0 for a plain opening, 1 for a door and 2 for a window. A door hangs at the end of the wall when
// hingeAtEnd is set, and opens toward the right of the wall's direction when swingRight is set.
struct ProposalOpening {
    QPointF centre;
    QPointF direction;
    double thickness = 0.0;
    double width = 0.0;
    int kind = 0;
    bool hingeAtEnd = false;
    bool swingRight = true;
};

// One proposed piece of furniture: its footprint corners, back right first and front last, in scene units. An
// unticked one is drawn faint, one with no asset yet in amber, and the selected one thicker.
struct ProposalFurniture {
    QPolygonF footprint;
    bool ticked = true;
    bool needsAsset = false;
    bool selected = false;
};

// One proposed railing line in scene units.
struct ProposalRailing {
    QPolygonF line;
    bool closed = false;
    bool ticked = true;
    bool selected = false;
};

// One proposed stair: the four corners of its treads, the bottom edge first, so the climb runs from the first
// two corners toward the last two.
struct ProposalStair {
    QPolygonF footprint;
    bool ticked = true;
    bool selected = false;
};

// Everything the canvas draws for detection proposals: only the new ones, as a dashed blue preview.
struct ProposalOverlay {
    QVector<ProposalWall> walls;
    QVector<QPointF> points;
    QVector<QVector<QPolygonF>> rooms;
    QVector<ProposalOpening> openings;
    QVector<ProposalFurniture> furniture;
    QVector<ProposalRailing> railings;
    QVector<ProposalStair> stairs;

    bool isEmpty() const
    {
        return walls.isEmpty() && rooms.isEmpty() && openings.isEmpty() && furniture.isEmpty() &&
               railings.isEmpty() && stairs.isEmpty();
    }
};

// The plan sheet: shows one plan image and lets the user pan and zoom it.
// In scene coordinates one unit is one image pixel, with the image corner at (0, 0).
class PlanCanvas : public QGraphicsView {
    Q_OBJECT
public:
    explicit PlanCanvas(QWidget* parent = nullptr);

    void setImage(const QImage& image);
    void clearImage();
    bool hasImage() const { return pixmapItem_ != nullptr; }
    // True when there is a sheet to draw on: a plan image or a blank sheet.
    bool hasSheet() const { return pixmapItem_ != nullptr || blankSheet_; }
    void setBlankSheet(const QRectF& rect, double gridStep);
    void setEmptyText(const QString& text);
    static QString defaultEmptyText();
    void setDimmed(bool dimmed);
    void setOverlay(const OverlayData& overlay);
    void setProposals(const ProposalOverlay& proposals);
    void setSelection(SelectionKind kind, const QString& id);
    // Says which objects are drawn in the selection colour: every entry of the selection (issue 304).
    void setSelectionSet(const QList<SelectionEntry>& entries);
    // True for the primary selection and every entry of the set.
    bool isSelected(SelectionKind kind, const QString& id) const;
    // The id of the stair of the shown floor whose footprint holds a scene point, or an empty string.
    QString stairAt(const QPointF& scene) const;
    // The id of the light marker of the shown floor under a scene point, within the marker's drawn size, or an
    // empty string.
    QString lightAt(const QPointF& scene) const;
    // The id of the canopy of the shown floor whose outline holds a scene point, or an empty string.
    QString canopyAt(const QPointF& scene) const;
    // The id of the light strip of the shown floor whose drawn line passes under a scene point, or an empty string.
    QString lightStripAt(const QPointF& scene) const;
    // The index of the point of a light strip under a scene point, within its handle, or -1.
    int lightStripPointAt(const QString& id, const QPointF& scene) const;
    // The id of the deck of the shown floor whose outline holds a scene point, or an empty string.
    QString deckAt(const QPointF& scene) const;
    // The id of the railing of the shown floor whose drawn line passes under a scene point, or an empty string.
    QString railingAt(const QPointF& scene) const;
    // The index of the point of a railing under a scene point, within its handle, or -1.
    int railingPointAt(const QString& id, const QPointF& scene) const;
    // The id of the dormer of the shown floor under a scene point, or an empty string. The one drawn last wins.
    QString dormerAt(const QPointF& scene) const;
    // The id of the slat screen of the shown floor whose footprint is under a scene point, or an empty string.
    QString slatScreenAt(const QPointF& scene) const;
    // The id of the shell of the shown floor whose outline edge lies under a scene point, or an empty string.
    QString shellEdgeAt(const QPointF& scene) const;
    // The id of the shell of the shown floor whose outline holds a scene point or has its edge there, or an empty string.
    QString shellAt(const QPointF& scene) const;
    // The id of the pergola of the shown floor whose outline edge or post lies under a scene point, or an empty string.
    QString pergolaAt(const QPointF& scene) const;
    // The id of the column whose foot holds a scene point, within a few pixels. Empty for none.
    QString columnAt(const QPointF& scene) const;
    // The id of the awning of the shown floor whose footprint is under a scene point, or an empty string.
    QString awningAt(const QPointF& scene) const;
    // The id of the band of the shown floor whose line is near a scene point, or an empty string.
    QString bandAt(const QPointF& scene) const;
    // The id of the bay window of the shown floor whose outline holds a scene point, or an empty string.
    QString bayWindowAt(const QPointF& scene) const;
    // The dormer of the shown floor with this id as drawn, or null.
    const OverlayDormer* dormer(const QString& id) const;
    // The id of the gate, fence or boundary wall whose drawn line passes under a scene point, gates first, or an
    // empty string.
    QString siteLineAt(const QPointF& scene) const;
    // The id of the site surface whose outline holds a scene point, or an empty string.
    QString siteSurfaceAt(const QPointF& scene) const;
    // The index of the point of a fence, boundary wall or site surface under a scene point, within its handle,
    // or -1.
    int sitePointAt(const QString& id, const QPointF& scene) const;
    // Shows or hides the roof sections of the shown floor (hatch, label and direction arrow).
    void setRoofSectionsShown(bool shown);
    bool roofSectionsShown() const { return roofsShown_; }
    // The id ("<floor id>:<index>") of the roof section holding a scene point, or an empty string.
    QString roofAt(const QPointF& scene) const;
    // The problems of the last build, and whether they are drawn.
    void setProblems(const QVector<ProblemMarker>& markers);
    void setProblemsShown(bool shown);
    // The top view of the built building, drawn over the plan image in the given place (scene units), and
    // whether it is drawn. An empty image draws nothing.
    void setBuilding3d(const QImage& image, const QRectF& sceneRect);
    void setBuilding3dShown(bool shown);
    // The compass in the top right corner of the plan: its north in degrees clockwise from up, and whether it shows.
    void setNorth(double degrees);
    void setCompassShown(bool shown);
    // Image alignment: while on, a left drag moves the plan image and the arrow keys nudge it. The canvas only
    // reports the gestures; the tools turn them into commands.
    void setAlignMode(bool on);
    bool alignMode() const { return alignMode_; }
    // Where the plan image sits, in scene units.
    QPointF imageOffset() const { return imageOffset_; }
    void setImageOffset(const QPointF& offset);
    // Grid step in scene units, or 0 for no grid. The grid shows only when a step is wide enough on screen.
    void setGridStep(double scenePixels);
    // The tool that gets the mouse and keys and draws its previews.
    void setTool(Tool* tool);
    double zoom() const { return zoom_; }
    QPointF sceneToView(const QPointF& scene) const;

    void zoomIn();
    void zoomOut();
    void fitToWindow();
    void actualSize();

signals:
    void zoomChanged(double zoom);
    void cursorMoved(const QPointF& scene);
    void cursorLeft();
    // An asset tile was dropped on the plan. scene is where, in image pixels. Ctrl was held when it dropped.
    void assetDropped(const QString& assetId, const QPointF& scene, bool free);
    // Image alignment gestures. A drag sends alignDragged with the distance from where it started, in scene
    // units, then alignDragFinished. A nudge says which way, and whether Shift made it a big one.
    void alignDragStarted();
    void alignDragged(const QPointF& delta);
    void alignDragFinished();
    void alignNudged(const QPoint& direction, bool big);
    // The Select tool was pressed on a roof section while roof sections are shown. id is "<floor id>:<index>".
    void roofSectionClicked(const QString& id);

protected:
    bool event(QEvent* event) override;
    void drawBackground(QPainter* painter, const QRectF& rect) override;
    void drawForeground(QPainter* painter, const QRectF& rect) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void placeCompass();
    void showEvent(QShowEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void setZoomAt(double zoom, const QPoint& viewportAnchor);
    void updateSceneRect();
    void updateCursor();
    void paintOverlay(QPainter* painter);
    // Where a room's name and area chip is drawn, in canvas pixels.
    struct RoomChip {
        const OverlayRoom* room = nullptr;
        QRectF pill;
        QRectF nameBox;
        QRectF areaBox;
    };
    QVector<RoomChip> roomChips() const;
    void paintLabels(QPainter* painter);
    void paintItems(QPainter* painter);
    bool overRoofCover(const QPointF& scene) const;
    bool roofsVisible() const;
    void paintRoofHatch(QPainter* painter);
    void paintRoofLabels(QPainter* painter);
    void paintProposals(QPainter* painter);
    void paintProblems(QPainter* painter);
    void paintLights(QPainter* painter);
    void paintOverhang(QPainter* painter);
    void paintGalleryOpening(QPainter* painter);
    void paintCanopies(QPainter* painter);
    void paintCanopyMarks(QPainter* painter);
    void paintLightStrips(QPainter* painter);
    void paintDecks(QPainter* painter);
    void paintStairCores(QPainter* painter);
    void paintDeckLabels(QPainter* painter);
    void paintRailings(QPainter* painter);
    void paintSlatScreens(QPainter* painter);
    void paintDecals(QPainter* painter);
    void paintShells(QPainter* painter);
    void paintPergolas(QPainter* painter);
    void paintColumns(QPainter* painter);
    void paintAwnings(QPainter* painter);
    void paintBands(QPainter* painter);
    void paintBayWindows(QPainter* painter);
    void paintDormers(QPainter* painter);
    void paintSiteSurfaces(QPainter* painter);
    void paintSiteLines(QPainter* painter);
    QString siteTip(const QPointF& scene) const;
    void applyFit();
    QRectF imageRect() const;

    QGraphicsScene* scene_ = nullptr;
    QGraphicsPixmapItem* pixmapItem_ = nullptr;
    bool blankSheet_ = false;
    QRectF blankRect_;
    double blankGridStep_ = 0.0;
    QString emptyText_;
    bool dimmed_ = false;
    OverlayData overlay_;
    // The labels collected while the overlay is painted, placed and drawn at the end of it.
    LabelPlacer labels_;
    ProposalOverlay proposals_;
    QVector<ProblemMarker> problems_;
    bool problemsShown_ = true;
    bool roofsShown_ = false;
    QImage building3d_;
    QRectF building3dRect_;
    bool building3dShown_ = false;
    Compass* compass_ = nullptr;
    ZoomPill* zoomPill_ = nullptr;
    bool compassShown_ = true;
    SelectionKind selectionKind_ = SelectionKind::None;
    QString selectionId_;
    QList<SelectionEntry> selectionSet_;
    double gridStep_ = 0.0;
    QPointF imageOffset_;
    bool alignMode_ = false;
    bool aligning_ = false;
    QPointF alignStart_;
    Tool* tool_ = nullptr;
    double zoom_ = 1.0;
    bool fitMode_ = true;
    bool spaceHeld_ = false;
    bool panning_ = false;
    QPoint lastPanPos_;
    Qt::MouseButton panButton_ = Qt::NoButton;
};

}
