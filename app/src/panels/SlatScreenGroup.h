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

// The Slat screen group of Properties for a selected screen: its wall and side, the stretch of wall it covers, its
// heights, the slats' size and spacing, direction and material. Every edit runs SetSlatScreenCommand.
class SlatScreenGroup : public QObject {
    Q_OBJECT
public:
    SlatScreenGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                    QObject* parent = nullptr);

    // Shows the selected screen.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::SlatScreen* selected() const;
    void edit(const std::function<void(plynth::SlatScreen&)>& change, bool merge);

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
    QDoubleSpinBox* offset_ = nullptr;
    QDoubleSpinBox* bottom_ = nullptr;
    QCheckBox* wallHeight_ = nullptr;
    QDoubleSpinBox* top_ = nullptr;
    QDoubleSpinBox* slatWidth_ = nullptr;
    QDoubleSpinBox* slatDepth_ = nullptr;
    QDoubleSpinBox* gap_ = nullptr;
    QComboBox* direction_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
