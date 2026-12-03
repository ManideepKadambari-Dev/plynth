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

// The Awning group of Properties for a selected awning: its wall and side, the stretch of wall it covers, its style,
// height, projection, pitch and valance. Every edit runs SetAwningCommand.
class AwningGroup : public QObject {
    Q_OBJECT
public:
    AwningGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                    QObject* parent = nullptr);

    // Shows the selected awning.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::Awning* selected() const;
    void edit(const std::function<void(plynth::Awning&)>& change, bool merge);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QLabel* id_ = nullptr;
    QLabel* wall_ = nullptr;
    QComboBox* side_ = nullptr;
    QCheckBox* wholeLength_ = nullptr;
    QDoubleSpinBox* start_ = nullptr;
    QDoubleSpinBox* end_ = nullptr;
    QComboBox* style_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QDoubleSpinBox* projection_ = nullptr;
    QDoubleSpinBox* pitch_ = nullptr;
    QDoubleSpinBox* valance_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* frameMaterial_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
