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
class Document;
}

namespace plynth::app {

class ToolController;

// The Stair cores group of Properties: pick a core of the plan, add one or remove it, and set its floors, size,
// door, wall thickness and kind; a lift also has its pit depth, overrun and car. A core is a rectangle here; a core
// with another outline (made with plynth stair-core) shows its values and can change everything but the rectangle.
// Every edit runs a stair core command.
class StairCoreGroup : public QObject {
    Q_OBJECT
public:
    StairCoreGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent = nullptr);

    // Fills the rows from the plan.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    const plynth::StairCore* selected() const;
    void edit(const std::function<void(plynth::StairCore&)>& change);
    void add();
    void remove();
    void setRectangle(double x, double y, double width, double depth);

    plynth::Document& document_;
    ToolController& controller_;
    bool refreshing_ = false;
    plynth::Id current_;
    std::vector<QWidget*> editors_;

    QComboBox* core_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* remove_ = nullptr;
    QComboBox* from_ = nullptr;
    QComboBox* to_ = nullptr;
    QDoubleSpinBox* x_ = nullptr;
    QDoubleSpinBox* y_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QDoubleSpinBox* depth_ = nullptr;
    QComboBox* door_ = nullptr;
    QDoubleSpinBox* doorWidth_ = nullptr;
    QDoubleSpinBox* thickness_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* shaft_ = nullptr;
    QLabel* problems_ = nullptr;
    std::vector<QWidget*> valueRows_;
    QComboBox* kind_ = nullptr;
    QDoubleSpinBox* pit_ = nullptr;
    QDoubleSpinBox* overrun_ = nullptr;
    QComboBox* car_ = nullptr;
    std::vector<QWidget*> liftRows_;
};

}
