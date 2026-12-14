#pragma once

#include <plynth/core/InteriorStyles.h>

#include <QObject>

#include <vector>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QWidget;

namespace plynth::app {

class Selection;
class ToolController;

// The Interior style rows of Properties: a picker of the interior styles (the samples and the library's own) and a
// button that applies the chosen one to the selected room, or to every room and the building on the project page,
// as one undo step through ApplyInteriorStyleCommand. The picker starts at the style in use, and a note says what the
// chosen style does. A second button saves the inside look of the room, or of the building, as a style of the
// library, as plynth interior save does. On the project page a scope picker applies the style to the whole building
// or only to the rooms of the shown floor. Both pages keep the values the user set by hand unless "Keep my changes" is
// off, and "Furnish empty rooms" fills the rooms without items from the library in the same undo step.
class InteriorStyleGroup : public QObject {
    Q_OBJECT
public:
    enum class Target { Room, Building };

    InteriorStyleGroup(ToolController& controller, Selection& selection, QGridLayout* grid, Target target,
                       QObject* parent = nullptr);

    // Reads the style files again and shows the style in use by the selected room or the building.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    void apply();
    void save();
    void showNote();
    const plynth::InteriorStyle* chosen() const;

    ToolController& controller_;
    Selection& selection_;
    Target target_;
    bool refreshing_ = false;
    plynth::InteriorStyleList list_;
    std::vector<QWidget*> editors_;

    QComboBox* style_ = nullptr;
    QComboBox* scope_ = nullptr;
    QCheckBox* keep_ = nullptr;
    QCheckBox* furnish_ = nullptr;
    QPushButton* apply_ = nullptr;
    QPushButton* save_ = nullptr;
    QLabel* note_ = nullptr;
};

}
