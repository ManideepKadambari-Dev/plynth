#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <optional>
#include <string>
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

// The Railing group of Properties for a selected drawn railing: its id, style, height within the style's limits,
// what it stands on, its base height, whether it closes into a loop, its line, the catalog assets that replace its
// posts or infill, its materials and its problems. It
// adds its rows to the page's grid, and every edit runs SetRailingCommand.
class RailingGroup : public QObject {
    Q_OBJECT
public:
    RailingGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                 QObject* parent = nullptr);

    // Shows the selected railing.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::Railing* selected() const;
    void fillAssets(QComboBox* box, const std::optional<std::string>& current);
    void edit(const std::function<void(plynth::Railing&)>& change, bool merge);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QLabel* id_ = nullptr;
    QComboBox* style_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QComboBox* host_ = nullptr;
    QLabel* baseLabel_ = nullptr;
    QDoubleSpinBox* base_ = nullptr;
    QCheckBox* closed_ = nullptr;
    QComboBox* postAsset_ = nullptr;
    QComboBox* panelAsset_ = nullptr;
    QLabel* line_ = nullptr;
    QLabel* material_ = nullptr;
    QLabel* glassMaterial_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
