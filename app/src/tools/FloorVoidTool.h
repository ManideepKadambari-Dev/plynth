#pragma once

#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Snapping.h>

#include <QPoint>
#include <QPointF>
#include <QString>

#include <optional>
#include <vector>

namespace plynth::app {

// Draws holes through a floor for double height rooms and atria, on an upper floor: click each corner of the hole,
// then click the first corner again or press Enter to add the void. Backspace takes back the last corner, Esc stops.
// Corners snap like wall ends unless Ctrl is held, and Shift keeps an edge straight. The voids of the shown floor are
// drawn while the tool is on, and a click inside one selects it.
class FloorVoidTool : public Tool {
public:
    explicit FloorVoidTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::FloorVoid; }
    QString hint() const override;
    QString tooltip() const override;

    void activate() override;
    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseLeft() override;
    bool keyPressed(QKeyEvent* event) override;
    void modifiersChanged() override;
    void floorChanged() override;
    void documentChanged(unsigned changes) override;
    void paint(QPainter& painter) override;

    // Adds a void with an outline in metres on the shown floor and selects it. False when it is refused.
    bool placeVoid(const std::vector<plynth::Vec2>& corners);

private:
    plynth::SnapResult snapFor(QPointF scene, Qt::KeyboardModifiers modifiers) const;
    bool nearFirstCorner(const QPoint& view) const;
    std::optional<plynth::Id> voidAt(QPointF scene) const;
    void refreshPreview();
    void finish();
    void cancel();

    std::vector<plynth::Vec2> corners_;
    std::optional<QPointF> lastScene_;
    std::optional<plynth::SnapResult> preview_;
};

}
