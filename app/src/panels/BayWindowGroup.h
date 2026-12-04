#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class Selection;
class ToolController;

// The Bay window group of Properties for a selected bay window: its shape, size, place along the wall, height above
// the floor, the floor it runs up to, its roof and its materials. Every edit runs SetBayWindowCommand.
class BayWindowGroup : public QObject {
    Q_OBJECT
public:
    BayWindowGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                   QObject* parent = nullptr);

    // Shows the selected bay window.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::BayWindow* selected() const;
    void edit(const std::function<void(plynth::BayWindow&)>& change, bool merge);
    void fillFloors(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::BayWindow& bay);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QLabel* id_ = nullptr;
    QLabel* wall_ = nullptr;
    QComboBox* shape_ = nullptr;
    QLabel* angleName_ = nullptr;
    QDoubleSpinBox* angle_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QDoubleSpinBox* projection_ = nullptr;
    QDoubleSpinBox* offset_ = nullptr;
    QComboBox* side_ = nullptr;
    QDoubleSpinBox* base_ = nullptr;
    QDoubleSpinBox* sill_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QComboBox* toFloor_ = nullptr;
    QComboBox* roofType_ = nullptr;
    QDoubleSpinBox* roofPitch_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* roofMaterial_ = nullptr;
    QLabel* frameMaterial_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
