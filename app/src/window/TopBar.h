#pragma once

#include <QString>
#include <QWidget>

class QPushButton;
class QToolButton;

namespace plynth::app {

class SegmentedTabs;
class SideMenu;
class StateChip;

// The three steps of the work, in the order of the top bar's switch.
enum class Step { Plan, View3d, Export };

// The top bar: the Plan, 3D, Export switch and, at the right, the build state chip and the Build button with its menu.
// While a build runs the Build button turns into Cancel.
// It only shows state and sends requests.
class TopBar : public QWidget {
    Q_OBJECT

public:
    struct BuildState {
        enum class Kind { NotBuilt, Building, Built, Failed, Outdated } kind = Kind::NotBuilt;
        int percent = 0;     // while building; below 0 means unknown
        QString time;        // when it was built, such as "12:04"
        int problems = 0;
        bool canCancel = false;
        QString step;        // while building: the current step in words
        int index = 0;       // while building: step N of count, 1 based; 0 when not known
        int count = 0;
        QString buildTip;    // the Build button's tooltip, which says why it waits when it cannot build now
    };

    explicit TopBar(QWidget* parent = nullptr);

    // Checks a step without sending a request.
    void setStep(Step step);
    void setStepEnabled(Step step, bool on);
    void setBuildState(const BuildState& state);
    // For checks: opens the Build button's menu.
    void openBuildMenuForCheck();

signals:
    void stepRequested(plynth::app::Step step);
    void buildRequested();
    void buildAndExportRequested();
    void buildLogRequested();
    void cancelRequested();
    void problemsRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    SegmentedTabs* steps_ = nullptr;
    StateChip* chip_ = nullptr;
    QPushButton* build_ = nullptr;
    QToolButton* more_ = nullptr;
    SideMenu* menu_ = nullptr;
    bool settingStep_ = false;
    bool building_ = false;
};

}
