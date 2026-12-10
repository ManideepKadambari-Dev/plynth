#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class EmptyState;
class Selection;
class ToolController;

// The Facade trim group of Properties. The Frame part sits on the opening page and edits the frame round an opening
// (SetOpeningSurroundCommand). The WallBands part sits on the wall page and lists the bands of the shown floor with
// buttons to add one. The BandPage part is the page of a selected band: the same list and buttons, plus the fields of
// the band (SetBandCommand).
class FacadeTrimGroup : public QObject {
    Q_OBJECT
public:
    enum class Part { Frame, WallBands, BandPage };

    FacadeTrimGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                    Part part, QObject* parent = nullptr);

    // Shows the selected opening, wall or band.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The frame picked in the wall page's frame list, or empty.
    plynth::Id pickedFrameId() const { return pickedPlanFrame() ? pickedFrame_ : plynth::Id(); }

signals:
    // The user picked another frame in the list.
    void picked();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildFrame(QGridLayout* grid);
    void buildBandList(QGridLayout* grid);
    void buildBandFields(QGridLayout* grid);
    const plynth::Opening* selectedOpening() const;
    const plynth::FacadeBand* selectedBand() const;
    void editFrame(const std::function<void(plynth::OpeningSurround&)>& change, bool merge);
    void editBand(const std::function<void(plynth::FacadeBand&)>& change, bool merge);
    void addBand(plynth::BandKind kind, bool wholeFloor);
    void removeBand();
    void refreshFrame();
    void refreshBands();
    void buildPlanFrames(QGridLayout* grid);
    const plynth::FacadeFrame* pickedPlanFrame() const;
    void editPlanFrame(const std::function<void(plynth::FacadeFrame&)>& change, bool merge);
    void addPlanFrame();
    void removePlanFrame();
    void refreshPlanFrames();

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    Part part_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;
    std::vector<QWidget*> frameRows_;

    QCheckBox* frameOn_ = nullptr;
    QDoubleSpinBox* frameDepth_ = nullptr;
    QDoubleSpinBox* frameWidth_ = nullptr;
    QComboBox* frameSide_ = nullptr;
    QComboBox* frameProfile_ = nullptr;
    QCheckBox* frameBottom_ = nullptr;

    QListWidget* list_ = nullptr;
    EmptyState* listEmpty_ = nullptr;
    QPushButton* addAlongBand_ = nullptr;
    QPushButton* addAlongCornice_ = nullptr;
    QPushButton* addWhole_ = nullptr;
    QPushButton* remove_ = nullptr;

    QComboBox* kind_ = nullptr;
    QComboBox* profile_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QCheckBox* wallTop_ = nullptr;
    QDoubleSpinBox* profileHeight_ = nullptr;
    QDoubleSpinBox* profileDepth_ = nullptr;
    QCheckBox* wholeFloor_ = nullptr;
    QLabel* walls_ = nullptr;

    plynth::Id pickedFrame_;
    std::vector<QWidget*> planFrameRows_;
    QListWidget* planFrameList_ = nullptr;
    EmptyState* planFramesEmpty_ = nullptr;
    QPushButton* addPlanFrame_ = nullptr;
    QPushButton* removePlanFrame_ = nullptr;
    QDoubleSpinBox* pfStart_ = nullptr;
    QDoubleSpinBox* pfEnd_ = nullptr;
    QComboBox* pfFrom_ = nullptr;
    QComboBox* pfTo_ = nullptr;
    QDoubleSpinBox* pfDepth_ = nullptr;
    QDoubleSpinBox* pfThickness_ = nullptr;
    QComboBox* pfSide_ = nullptr;
    QCheckBox* pfTop_ = nullptr;
    QCheckBox* pfBottom_ = nullptr;
};

}
