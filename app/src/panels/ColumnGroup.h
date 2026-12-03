#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QCheckBox;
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

// The Column group of Properties for a selected column: its place, shape, size, height, plinth, capital, turn and
// material. Every edit runs SetColumnCommand.
class ColumnGroup : public QObject {
    Q_OBJECT
public:
    ColumnGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                QObject* parent = nullptr);

    // Shows the selected column.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::Column* selected() const;
    void edit(const std::function<void(plynth::Column&)>& change, bool merge);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QLabel* id_ = nullptr;
    QDoubleSpinBox* x_ = nullptr;
    QDoubleSpinBox* y_ = nullptr;
    QComboBox* shape_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QCheckBox* narrows_ = nullptr;
    QDoubleSpinBox* topWidth_ = nullptr;
    QCheckBox* ceilingHeight_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QDoubleSpinBox* base_ = nullptr;
    QDoubleSpinBox* capital_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
