#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QWidget;

namespace plynth {
struct OpeningFitting;
}

namespace plynth::app {

class InspectorSection;
class Selection;
class ToolController;

// The fitting rows of the opening page: how a catalog door or window fills its opening (Fit), Plynth's frame,
// casing and sill, the casing profile, and the depth across the wall with its Outside, Centre and Inside buttons.
// Every edit runs SetOpeningFittingCommand.
class OpeningFitGroup : public QObject {
    Q_OBJECT
public:
    OpeningFitGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the fitting of an opening.
    void refresh(const plynth::Floor& floor, const plynth::Opening& opening);
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Row {
        QLabel* label = nullptr;
        QWidget* field = nullptr;
    };
    void edit(const std::function<void(plynth::OpeningFitting&)>& change, bool merge);
    void setDepthAt(int face);
    static void setRowVisible(const Row& row, bool visible);

    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    InspectorSection* title_ = nullptr;
    Row fit_;
    Row frame_;
    Row casing_;
    Row sill_;
    Row profile_;
    Row depth_;
    QComboBox* fitBox_ = nullptr;
    QComboBox* frameBox_ = nullptr;
    QComboBox* casingBox_ = nullptr;
    QComboBox* sillBox_ = nullptr;
    QComboBox* profileBox_ = nullptr;
    QDoubleSpinBox* depthSpin_ = nullptr;
    QPushButton* outside_ = nullptr;
    QPushButton* centre_ = nullptr;
    QPushButton* inside_ = nullptr;
    QPushButton* default_ = nullptr;
    QWidget* buttons_ = nullptr;
    QLabel* problem_ = nullptr;
};

}
