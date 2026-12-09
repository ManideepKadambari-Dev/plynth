#pragma once

#include <plynth/core/Command.h>
#include <plynth/core/Selection.h>
#include <plynth/core/Status.h>

#include "widgets/DialogFrame.h"

#include <functional>
#include <memory>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class InspectorSection;
class LibraryHost;

// Edit > Change many: picks walls, openings, items or rooms by floor, room, side of the house, type or asset, shows
// how many match, and changes all of them as one undo step (BulkChangeCommand). Only a ticked change is applied.
// Walls and rooms also take the texture placement of their surfaces, in a section that starts folded. The plan
// changes only through the command handed to the runner.
class ChangeManyDialog : public DialogFrame {
    Q_OBJECT
public:
    using Runner = std::function<plynth::Status(std::unique_ptr<plynth::Command>)>;

    ChangeManyDialog(LibraryHost& host, plynth::Document& document, Runner runner, QWidget* parent = nullptr);

    // For checks only: chooses what to change, 0 walls, 1 openings, 2 items, 3 rooms.
    void setKindIndex(int index);
    // For checks only: the text of the match count.
    QString countText() const;
    // For checks only: how many parts match now.
    int matchCount() const { return static_cast<int>(matches_.parts.size()); }

private:
    struct ChangeRow {
        QCheckBox* use = nullptr;
        QWidget* editor = nullptr;
        QWidget* line = nullptr;
    };

    // The texture placement rows of the wall and room pages, with the two offset boxes.
    struct TextureRows {
        ChangeRow offset;
        ChangeRow rotation;
        ChangeRow tileSize;
        ChangeRow reset;
        ChangeRow surface;
        QDoubleSpinBox* offsetU = nullptr;
        QDoubleSpinBox* offsetV = nullptr;
    };

    QWidget* makePage(QVBoxLayout** layoutOut);
    TextureRows addTextureRows(QVBoxLayout* page, bool wall);
    void say(const QString& text, bool refused = false);
    void readTextureRows(const TextureRows& rows, plynth::PartChange& change) const;
    ChangeRow addChangeRow(QVBoxLayout* page, const QString& name, QWidget* editor, const QString& tip);
    QDoubleSpinBox* makeSpin(double min, double max, double value, const QString& tip);
    QComboBox* makeIdCombo(const std::vector<std::string>& ids, const QString& tip);
    void fillRooms();
    plynth::SelectKind kind() const;
    plynth::PartFilter filter() const;
    plynth::PartChange change() const;
    void kindChanged();
    void refreshMatches();
    void apply();

    LibraryHost& host_;
    plynth::Document& document_;
    Runner runner_;
    plynth::PartSelection matches_;
    bool filling_ = false;

    QComboBox* kind_ = nullptr;
    QComboBox* floor_ = nullptr;
    QComboBox* room_ = nullptr;
    QComboBox* side_ = nullptr;
    QComboBox* type_ = nullptr;
    QComboBox* asset_ = nullptr;
    QLabel* sideName_ = nullptr;
    QLabel* typeName_ = nullptr;
    QLabel* assetName_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* result_ = nullptr;
    QStackedWidget* changes_ = nullptr;
    QPushButton* apply_ = nullptr;

    ChangeRow wallThickness_;
    ChangeRow wallHeight_;
    ChangeRow wallClearHeight_;
    ChangeRow wallInside_;
    ChangeRow wallOutside_;
    ChangeRow openingType_;
    ChangeRow openingShape_;
    ChangeRow openingWidth_;
    ChangeRow openingHeight_;
    ChangeRow openingSill_;
    ChangeRow openingAsset_;
    ChangeRow itemAsset_;
    ChangeRow roomType_;
    ChangeRow roomFloor_;
    ChangeRow roomWalls_;
    ChangeRow roomCeiling_;
    TextureRows wallTexture_;
    TextureRows roomTexture_;
};

}
