#pragma once

#include "canvas/PlanCanvas.h"
#include "tools/Tool.h"

#include <plynth/core/Plan.h>

#include <QPointF>

#include <optional>

namespace plynth::app {

// Puts slat screens in front of walls. Hover shows the screen the click would add, on the face of the wall the
// cursor is nearest, along the whole wall; a click adds it and selects it. A click on a screen selects it.
class SlatScreenTool : public Tool {
public:
    explicit SlatScreenTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::SlatScreen; }
    QString hint() const override;
    QString tooltip() const override;

    void activate() override;
    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseLeft() override;
    void documentChanged(unsigned changes) override;
    void paint(QPainter& painter) override;

    // Adds a screen on a wall face with the defaults and selects it. False when the command is refused.
    bool place(const plynth::Id& wall, plynth::WallSide side);

private:
    std::optional<plynth::SlatScreen> screenAt(const QPointF& scene) const;
    void refreshPreview();

    std::optional<QPointF> lastScene_;
    std::optional<plynth::SlatScreen> preview_;
    OverlaySlatScreen shape_;
};

}
