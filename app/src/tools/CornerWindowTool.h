#pragma once

#include "tools/Tool.h"

#include <plynth/core/Plan.h>

#include <QPointF>

#include <optional>

namespace plynth::app {

// Puts a corner window on a corner of the plan. Hover rings the corner point the cursor is nearest when two straight
// walls meet there at an angle a corner window can turn; a click adds two windows, one on each wall, with the
// project's default window sizes, and selects the first.
class CornerWindowTool : public Tool {
public:
    explicit CornerWindowTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::CornerWindow; }
    QString hint() const override;
    QString tooltip() const override;

    void activate() override;
    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseLeft() override;
    void documentChanged(unsigned changes) override;
    void paint(QPainter& painter) override;

    // Adds a corner window at a point of the shown floor with the project's default window sizes and selects its
    // first window. False when the command is refused.
    bool place(const plynth::Id& point);

private:
    std::optional<plynth::Id> cornerAt(const QPointF& scene) const;
    void refreshPreview();

    std::optional<QPointF> lastScene_;
    std::optional<plynth::Id> preview_;
    QPointF previewAt_;
};

}
