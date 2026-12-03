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

// The Pergola group of Properties for a selected pergola: its height, the rafter direction, the posts, the beams, the
// rafters and the battens, with the materials and what the build says about it. Every edit runs SetPergolaCommand.
class PergolaGroup : public QObject {
    Q_OBJECT
public:
    PergolaGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                 QObject* parent = nullptr);

    // Shows the selected pergola.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::Pergola* selected() const;
    void edit(const std::function<void(plynth::Pergola&)>& change, bool merge);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QLabel* id_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QCheckBox* autoDirection_ = nullptr;
    QDoubleSpinBox* direction_ = nullptr;
    QComboBox* postShape_ = nullptr;
    QDoubleSpinBox* postWidth_ = nullptr;
    QDoubleSpinBox* postSpacing_ = nullptr;
    QDoubleSpinBox* beamDepth_ = nullptr;
    QDoubleSpinBox* beamWidth_ = nullptr;
    QDoubleSpinBox* rafterDepth_ = nullptr;
    QDoubleSpinBox* rafterWidth_ = nullptr;
    QDoubleSpinBox* rafterSpacing_ = nullptr;
    QComboBox* covering_ = nullptr;
    QDoubleSpinBox* slatSpacing_ = nullptr;
    QLabel* counts_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* postMaterial_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
