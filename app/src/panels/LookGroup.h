#pragma once

#include <plynth/core/LookSettings.h>

#include <QObject>

#include <functional>
#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QSpinBox;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class ToolController;

// The Look group of Properties: weathering painted into vertex colours (amount, dirt height, streaks, edge wear,
// seed), the bevel width, weighted normals and tiling breakup in the engine materials. Everything starts off.
// Every edit runs SetLookSettingsCommand; stepping a number is one undo step for each visit to the box.
class LookGroup : public QObject {
    Q_OBJECT
public:
    LookGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the project's look settings.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The title of the group, to scroll to.
    QWidget* title() const { return title_; }

private:
    QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, double step, int decimals,
                            const QString& suffix, const QString& tip, QWidget** nameOut);
    QCheckBox* addCheck(QGridLayout* grid, const QString& text, const QString& tip);
    void edit(const std::function<void(plynth::LookSettings&)>& change, bool merge);

    plynth::Document& document_;
    ToolController& controller_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;
    std::vector<QWidget*> weatheringRows_;

    QWidget* title_ = nullptr;
    QCheckBox* weathering_ = nullptr;
    QDoubleSpinBox* amount_ = nullptr;
    QDoubleSpinBox* dirtHeight_ = nullptr;
    QCheckBox* streaks_ = nullptr;
    QCheckBox* edgeWear_ = nullptr;
    QSpinBox* seed_ = nullptr;
    QCheckBox* bevel_ = nullptr;
    QDoubleSpinBox* bevelWidth_ = nullptr;
    QWidget* bevelWidthName_ = nullptr;
    QCheckBox* weightedNormals_ = nullptr;
    QCheckBox* tilingBreakup_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
