#pragma once

#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>

#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <array>
#include <optional>
#include <vector>

class QPushButton;

namespace plynth::app {

// What the Site tool draws: a path or other flat surface as an outline, a fence or a boundary wall along a line,
// a gate in a fence or wall, or the ground plane round the building.
enum class SiteMode { Path, Fence, Wall, Gate, Ground };

inline constexpr std::array<SiteMode, 5> kSiteModes{SiteMode::Path, SiteMode::Fence, SiteMode::Wall, SiteMode::Gate,
                                                    SiteMode::Ground};

// The plain name of a mode, such as "Fence", and one sentence on it for tooltips.
QString siteModeName(SiteMode mode);
QString siteModeTip(SiteMode mode);

// Selects the site elements of the ground floor and drags them. The Site tool and the Select tool both use it. A
// press on a point handle of the selected fence, wall or surface moves that point; a press on a gate slides it
// along its line; a press on a line or a surface selects it and a drag moves all of it. Each drag is one undo step.
class SiteEditor {
public:
    explicit SiteEditor(ToolController& host) : host_(host) {}

    // True while a site element is pressed or dragged.
    bool busy() const { return mode_ != Mode::None; }
    // A press on a point handle, a gate, a fence or a boundary wall. Returns true when it was on one.
    bool pressLine(const ToolMouse& mouse);
    // A press inside a site surface. Returns true when it was in one.
    bool pressSurface(const ToolMouse& mouse);
    void moved(const ToolMouse& mouse);
    void released();
    void reset();

private:
    enum class Mode { None, MovePending, Move };
    enum class Target { Boundary, Surface, Gate };

    bool start(const ToolMouse& mouse, const QString& id, int point);

    ToolController& host_;
    Mode mode_ = Mode::None;
    Target target_ = Target::Boundary;
    plynth::Id id_;
    int point_ = -1;
    QPoint pressView_;
    QPointF pressMetres_;
    std::vector<plynth::PlanXY> startPoints_;
    double gateGrab_ = 0.0;
    int key_ = 0;
};

// The small bar of mode buttons at the top left of the plan while the Site tool is active.
class SiteModeBar : public QWidget {
    Q_OBJECT
public:
    explicit SiteModeBar(QWidget* parent = nullptr);

    // Marks the button of a mode.
    void setMode(SiteMode mode);

signals:
    void modeChosen(SiteMode mode);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::array<QPushButton*, kSiteModes.size()> buttons_{};
};

// Draws the site on the plan of the ground floor. Path: each click adds a corner of an outline, a click on the first
// corner, Enter or a right click closes it, and a menu asks for the kind of surface. Fence and Wall: each click adds
// a point of a line, Enter, a right click or a click on the last point ends it, a click on the first point closes it;
// a fence then asks for its style. Gate: a click on a fence or wall puts a gate there. Ground: a click turns the
// ground plane on and shows it. With no line started, a click on a site element selects it and a drag moves it.
class SiteTool : public Tool {
public:
    explicit SiteTool(ToolController& host) : Tool(host), editor_(host) {}

    ToolId id() const override { return ToolId::Site; }
    QString hint() const override;
    QString tooltip() const override;

    void activate() override;
    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    void mouseLeft() override;
    bool keyPressed(QKeyEvent* event) override;
    void floorChanged() override;
    void paint(QPainter& painter) override;

    SiteMode mode() const { return mode_; }
    // Switches mode and drops a line being drawn.
    void setMode(SiteMode mode);
    // For checks: shows a line or outline being drawn through these points, in metres, as clicks would.
    void showDraft(const std::vector<plynth::Vec2>& points);

private:
    plynth::Vec2 snapPoint(const ToolMouse& mouse) const;
    void finish(const QPoint& global, bool closed);
    void chooseMode(const QPoint& global);
    void placeGate(const ToolMouse& mouse);
    void cancel();
    void placeBar();

    SiteEditor editor_;
    SiteMode mode_ = SiteMode::Path;
    std::vector<plynth::Vec2> draft_;
    std::optional<plynth::Vec2> hover_;
    QString hoverLine_;
    bool menuOpen_ = false;
    QPointer<SiteModeBar> bar_;
};

}
