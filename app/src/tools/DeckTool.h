#pragma once

#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Snapping.h>

#include <QPoint>
#include <QPointF>
#include <QString>

#include <cstddef>
#include <optional>
#include <vector>

namespace plynth::app {

// Edits the selected deck of the shown floor. The Select and Deck tools use it: a handle on each corner moves
// that corner, and dragging the deck itself moves the whole outline. Every change is a SetDeckCommand, and one
// drag is one undo step.
class DeckEditor {
public:
    explicit DeckEditor(ToolController& host) : host_(host) {}

    // True while a drag is in progress.
    bool busy() const { return mode_ != Mode::None; }
    // A press on a corner handle of the selected deck starts moving that corner. Returns true when it did.
    bool pressHandle(const ToolMouse& mouse);
    // A press on a deck selects it and prepares a move of the whole deck. Returns true when it did.
    bool pressBody(const ToolMouse& mouse);
    void moved(const ToolMouse& mouse);
    void released();
    // True when the cursor is over a corner handle of the selected deck.
    bool overHandle(const QPoint& view) const;
    void paintHandles(QPainter& painter, bool hover) const;
    void reset();

private:
    enum class Mode { None, Corner, MovePending, Move };

    const plynth::Deck* selected() const;
    std::optional<std::size_t> handleAt(const QPoint& view) const;
    void moveCorner(const ToolMouse& mouse);
    void moveDeck(const ToolMouse& mouse);
    bool apply(const std::vector<plynth::PlanXY>& outline);

    ToolController& host_;
    Mode mode_ = Mode::None;
    plynth::Id deck_;
    std::size_t corner_ = 0;
    QPoint pressView_;
    plynth::Vec2 pressAt_;
    std::vector<plynth::PlanXY> startOutline_;
    std::optional<plynth::SnapResult> snap_;
    int key_ = 0;
};

// Draws decks, porches and terraces: click each corner of the outline, then click the first corner again or
// press Enter to add the deck. Backspace takes back the last corner, Esc stops. Corners snap like wall ends
// unless Ctrl is held, and Shift keeps an edge straight. The selected deck's corners can be dragged here too.
class DeckTool : public Tool {
public:
    explicit DeckTool(ToolController& host) : Tool(host), editor_(host) {}

    ToolId id() const override { return ToolId::Deck; }
    QString hint() const override;

    void activate() override;
    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    void mouseLeft() override;
    bool keyPressed(QKeyEvent* event) override;
    void modifiersChanged() override;
    void floorChanged() override;
    void documentChanged(unsigned changes) override;
    void paint(QPainter& painter) override;

    // The tooltip of the tool strip button.
    static QString tooltipText();

    // Shows an outline being drawn, in metres, with the cursor at its last point. For checks.
    void previewOutline(const std::vector<plynth::Vec2>& corners);
    // Adds a deck with an outline in metres on the shown floor and selects it. False when it is refused.
    bool placeDeck(const std::vector<plynth::Vec2>& corners);

private:
    plynth::SnapResult snapFor(QPointF scene, Qt::KeyboardModifiers modifiers) const;
    bool nearFirstCorner(const QPoint& view) const;
    void refreshPreview();
    void finish();
    void cancel();

    DeckEditor editor_;
    std::vector<plynth::Vec2> corners_;
    std::optional<QPointF> lastScene_;
    std::optional<plynth::SnapResult> preview_;
};

}
