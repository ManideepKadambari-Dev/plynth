#pragma once

#include <QString>
#include <QWidget>

namespace plynth::app {

class ToolController;

// The tool rail: six tool groups, then Assets, Materials, Sources, and at the bottom Terminal, Help, Settings, the pin.
class ToolRail : public QWidget {
    Q_OBJECT

public:
    ToolRail(ToolController* tools, QWidget* parent);

    // Keeps the rail open with its labels; it then takes room from the plan.
    void setPinned(bool pinned);
    bool pinned() const { return pinned_; }
    // For checks: opens a group's menu ("select", "walls", "stairs", "outside", "lights", "furniture").
    void openGroupForCheck(const QString& group);
    // For checks: slides the rail open with its labels.
    void openForCheck();

signals:
    void pinnedChanged(bool pinned);
    void windowRequested(const QString& name); // assets, materials, sources
    void terminalRequested();
    void helpRequested();
    void settingsRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ToolController* tools_ = nullptr;
    bool pinned_ = false;
};

}
