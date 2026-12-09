#pragma once

#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>

#include <QPoint>
#include <QPointF>
#include <QString>

#include <optional>
#include <string>
#include <vector>

namespace plynth::app {

// The deck of a floor whose outline holds a plan point, or null. The one listed last wins, as on the plan.
const plynth::Deck* deckAt(const plynth::Floor& floor, plynth::Vec2 at);

// The deck of a floor that every point of a line lies on or within reach of its edge, or empty. A railing drawn
// along a deck's edge stands on that deck.
std::optional<plynth::Id> deckUnder(const plynth::Floor& floor, const std::vector<plynth::Vec2>& points, double reach);

// One sentence on a railing style for tooltips: its name and the heights it can be built at.
QString railingStyleTip(const std::string& styleId);

// Selects drawn railings of the shown floor and drags their points. The Railing tool and the Select tool both use
// it. A press on a point handle of the selected railing moves that point; a press on a railing's line selects it
// and a drag moves the whole line. Each drag is SetRailingCommand runs with one merge key, so it is one undo step.
class RailingEditor {
public:
    explicit RailingEditor(ToolController& host) : host_(host) {}

    // True while a railing is pressed or dragged.
    bool busy() const { return mode_ != Mode::None; }
    // Returns true when the press was on a railing.
    bool pressBody(const ToolMouse& mouse);
    void moved(const ToolMouse& mouse);
    void released();
    void reset();

private:
    enum class Mode { None, MovePending, Move };

    ToolController& host_;
    Mode mode_ = Mode::None;
    plynth::Id railing_;
    int point_ = -1;
    QPoint pressView_;
    QPointF pressMetres_;
    std::vector<plynth::PlanXY> startPoints_;
    int key_ = 0;
};

// Draws railings: each click adds a point of a line along a balcony, terrace or porch edge. Enter, a right click or
// a click on the last point again ends the line, and a click on the first point closes it into a loop. A small
// menu then asks for the style. A click on a deck adds railings along every edge of it that no wall covers. A
// click on a railing selects it and a drag moves it or one of its points. Delete removes the selected railing.
class RailingTool : public Tool {
public:
    explicit RailingTool(ToolController& host) : Tool(host), editor_(host) {}

    ToolId id() const override { return ToolId::Railing; }
    QString hint() const override;
    QString tooltip() const override;

    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    void mouseLeft() override;
    bool keyPressed(QKeyEvent* event) override;
    void floorChanged() override;
    void paint(QPainter& painter) override;

    // For checks: shows a line being drawn through these points, in metres, as clicks would.
    void showDraft(const std::vector<plynth::Vec2>& points);

private:
    plynth::Vec2 snapPoint(const ToolMouse& mouse) const;
    void finish(const QPoint& global, bool closed);
    void chooseDeckStyle(const plynth::Id& deckId, const QPoint& global);
    void cancel();

    RailingEditor editor_;
    std::vector<plynth::Vec2> draft_;
    std::optional<plynth::Vec2> hover_;
    plynth::Id hoverDeck_;
    bool menuOpen_ = false;
};

}
