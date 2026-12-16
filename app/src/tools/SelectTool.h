#pragma once

#include "document/Selection.h"
#include "tools/CanopyTool.h"
#include "tools/LightStripTool.h"
#include "tools/DeckTool.h"
#include "tools/DormerTool.h"
#include "tools/LightTool.h"
#include "tools/RailingTool.h"
#include "tools/SiteTool.h"
#include "tools/StairTool.h"
#include "tools/Tool.h"

#include <plynth/core/Plan.h>
#include <plynth/core/Snapping.h>

#include <QList>
#include <QPointF>
#include <QPolygonF>

#include <optional>
#include <vector>

namespace plynth::app {

// Picks points, walls, openings, items, rooms, stairs, decks, light markers, light strips, railings, dormers, site
// elements and canopies by clicking. Drags points, items, openings, stairs, decks, deck corners, light markers,
// light strips, railings and their points, dormers and their width handles, site elements, and the corners of the
// selected canopy, drags the bend handle of the selected wall, and turns the selected item with its rotation
// handle. A left drag on empty space draws a selection rectangle: Shift adds what is inside it, Ctrl takes it out
// of the selection. Shift and Ctrl clicks add and remove one object. With several objects selected, dragging any of
// them moves them all as one undo step (issue 304).
class SelectTool : public Tool {
public:
    explicit SelectTool(ToolController& host)
        : Tool(host), stairs_(host), lights_(host), strips_(host), canopies_(host), decks_(host), railings_(host),
          dormers_(host), site_(host)
    {
    }

    ToolId id() const override { return ToolId::Select; }
    QString hint() const override;
    QString tooltip() const override;
    Qt::CursorShape cursor() const override { return Qt::ArrowCursor; }

    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    void mouseLeft() override;
    bool keyPressed(QKeyEvent* event) override;
    void paint(QPainter& painter) override;

private:
    enum class MarqueeMode { Replace, Add, Remove };
    // The outlines of the selected objects in metres, kept for the preview of a group move.
    struct GroupOutline {
        QPolygonF points;
        bool closed = false;
    };

    void pressObject(const ToolMouse& mouse);
    void cancelDrags();
    void startMarquee(const ToolMouse& mouse, MarqueeMode mode);
    void finishMarquee(const ToolMouse& mouse);
    bool startGroupDrag(const ToolMouse& mouse);
    void moveGroup(const ToolMouse& mouse);
    void finishGroup();
    void collectOutlines();
    QList<SelectionEntry> hitEntries(plynth::Vec2 at) const;
    void paintMarquee(QPainter& painter);
    void paintGroup(QPainter& painter);
    void dragTo(const ToolMouse& mouse);
    bool showWallMenu(const ToolMouse& mouse);
    bool showRoomMenu(const ToolMouse& mouse);
    bool showItemMenu(const ToolMouse& mouse);
    void bendTo(const ToolMouse& mouse);
    void moveOpeningTo(const ToolMouse& mouse);
    void moveItemTo(const ToolMouse& mouse);
    void rotateItemTo(const ToolMouse& mouse);
    std::optional<QPointF> rotateHandleView() const;
    bool overRotateHandle(const QPoint& view) const;
    // The tilt handles of the selected item (axis 0 tilts it forward, axis 1 to its right). Each sits beyond an edge of
    // the item and moves with the top of the item as it tilts: where the top is, projected on the plan.
    struct TiltGeometry {
        QPointF base;            // the handle with no tilt, in canvas pixels
        QPointF direction;       // the unit direction of positive tilt, in canvas pixels
        double pixelsPerMetre = 0.0;
        double half = 0.0;       // half the item's height, in metres
        double tilt = 0.0;       // the item's tilt on this axis, in degrees
    };
    std::optional<TiltGeometry> tiltGeometry(int axis) const;
    std::optional<QPointF> tiltHandleView(int axis) const;
    int overTiltHandle(const QPoint& view) const;
    void tiltItemTo(const ToolMouse& mouse);
    std::optional<QPointF> bendHandleView() const;
    bool overBendHandle(const QPoint& view) const;
    void setHandleHover(bool hover);

    plynth::Id dragPoint_;
    std::optional<plynth::SnapResult> dragSnap_;
    QPoint pressView_;
    QPointF startMetres_;
    int dragKey_ = 0;
    bool dragging_ = false;

    plynth::Id dragOpening_;
    double openingGrab_ = 0.0;
    plynth::Id bendWall_;
    plynth::Id dragItem_;
    plynth::Id rotateItem_;
    plynth::Id tiltItem_;
    int tiltAxis_ = 0;
    QPointF itemGrab_;
    bool itemMoved_ = false; // a move of the dragged item ran in this drag
    bool handleHover_ = false;
    bool marquee_ = false;
    MarqueeMode marqueeMode_ = MarqueeMode::Replace;
    QPointF marqueeStart_; // scene
    QPointF marqueeNow_;   // scene
    QPoint marqueeStartView_;
    QPoint marqueeNowView_;
    bool group_ = false;
    bool groupMoved_ = false;
    SelectionEntry groupPressed_;
    std::vector<plynth::Id> groupIds_;
    plynth::Vec2 groupStart_;
    plynth::Vec2 groupOffset_;
    std::vector<GroupOutline> groupOutlines_;
    StairEditor stairs_;
    LightEditor lights_;
    LightStripEditor strips_;
    CanopyEditor canopies_;
    DeckEditor decks_;
    RailingEditor railings_;
    DormerEditor dormers_;
    SiteEditor site_;
};

}
