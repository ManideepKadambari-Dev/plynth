#pragma once

#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/native/AssetOptimize.h>

#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

#include <array>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QPushButton;
class QScrollArea;
class QSplitter;
class QStackedWidget;
class QStandardItemModel;
class QTimer;
class QVBoxLayout;

namespace plynth::app {

class AssetStage;
class EmptyState;
class InspectorSection;
class LibraryHost;
class LighterCompare;
class ProgressLine;

// The Assets window: the title with Rescan and Import, search with room and category filters, the thumbnail
// grid with a note when it is empty, and the details of the selected asset. It reads the catalog through LibraryHost and changes assets only with catalog calls.
class AssetsPanel : public QWidget {
    Q_OBJECT
public:
    AssetsPanel(LibraryHost& host, QWidget* parent = nullptr);

    // Reads the catalog again and rebuilds the filters, the grid and the details.
    void refresh();
    // Selects an asset by id. Returns false when it is not in the grid.
    bool selectAsset(const QString& id);
    // For checks only: true when the details show no 3D model, or it has been drawn.
    bool pictureReady() const;
    QString selectedId() const;
    // Asks for the three quarter turns of the selected asset and sends them on. Also used by checks.
    void askTurnUpright();
    // Opens the Lighter copy window for the selected asset, or brings forward the one that is still making a copy.
    // Also used by checks. Gives the open window, null when no asset is selected.
    LighterCompare* showLighter();
    LighterCompare* lighterWindow() const;
    // Scrolls the details to the category list and puts the focus on it.
    void showCategories();
    // Puts a widget (the import queue) between the grid and the details.
    void setQueueView(QWidget* view);
    // Tells the panel whether a render of this asset is already running, so Retry waits.
    void setBusyAssets(const QStringList& ids);
    // Lets the window turn the buttons on and off while no import can start.
    void setImportEnabled(bool enabled, const QString& tip);
    // Lets the window turn "Add to materials catalog" on and off with the library.
    void setMaterialImportEnabled(bool enabled);

signals:
    void importRequested();
    void rescanRequested();
    void setupRequested();
    void retryRequested(const QString& id);
    // Turn the asset upright with these quarter turns in degrees, then render it again.
    void turnUprightRequested(const QString& id, int turnX, int turnY, int turnZ);
    // Builds, exports and the 3D view read another model of this asset from now on: its lighter copy or the original.
    void assetModelChanged(const QString& id, bool lighter);
    void filesDropped(const QStringList& paths);
    // Take the material of this asset into the materials catalog.
    void addMaterialRequested(const QString& assetId, const QString& materialName);
    void message(const QString& text);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void buildControls(QVBoxLayout* column);
    void buildDetails();
    void fillFilters();
    void fillCategoryFilter();
    void fillGrid();
    void clearFilters();
    void showRescan(bool running);
    void showDetails();
    void fitDetails();
    void fillMaterials(const plynth::AssetRecord& record, const std::vector<std::string>& names);
    void saveLight();
    void showLight(const plynth::AssetInfo* info);
    void placeAtBulbs();
    const plynth::LighterInfo* lighterOf(const plynth::AssetRecord& record);
    void applyEdit(const plynth::AssetEdit& edit);
    void removeSelected();
    QPixmap tilePixmap(const plynth::AssetRecord& record);
    QPixmap largePixmap(const plynth::AssetRecord& record);

    LibraryHost& host_;
    bool refreshing_ = false;
    bool retryEnabled_ = false; // imports and renders are available (set by the window)
    std::optional<plynth::AssetRecord> current_;
    QStringList busy_;
    QHash<QString, QPixmap> tileCache_;
    // What is known about the lighter copies of heavy assets, by id, kept until the next refresh.
    QHash<QString, plynth::LighterInfo> lighterCache_;
    QPointer<LighterCompare> lighter_;

    QLineEdit* search_ = nullptr;
    QTimer* searchTimer_ = nullptr;
    QComboBox* room_ = nullptr;
    QComboBox* category_ = nullptr;
    QPushButton* rescan_ = nullptr;
    ProgressLine* rescanLine_ = nullptr; // shown in the top row while a rescan the user asked for runs
    QPushButton* import_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    EmptyState* empty_ = nullptr; // shown while no library folder is set
    // The grid, or a note with one action when the library or the search has nothing to show.
    QStackedWidget* gridPages_ = nullptr;
    EmptyState* gridEmpty_ = nullptr;
    QPushButton* gridEmptyAction_ = nullptr;
    bool gridEmptyFiltered_ = false; // the note is about the search and the filters, not an empty library
    QWidget* controls_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QWidget* top_ = nullptr;
    QVBoxLayout* topLayout_ = nullptr;
    QLabel* countLabel_ = nullptr;
    QListView* grid_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QScrollArea* detailsScroll_ = nullptr;

    AssetStage* stage_ = nullptr;
    QLabel* thumb_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLabel* idLabel_ = nullptr;
    QLabel* sizeLabel_ = nullptr;
    QLabel* trianglesLabel_ = nullptr;
    QLabel* sourceLabel_ = nullptr;
    QComboBox* license_ = nullptr;
    QLineEdit* author_ = nullptr;
    QString shownAuthor_; // the author of the shown asset as saved
    QListWidget* categories_ = nullptr;
    QLineEdit* tags_ = nullptr;
    QLabel* problems_ = nullptr;
    QLabel* sourceNotes_ = nullptr;
    InspectorSection* categoriesSection_ = nullptr;
    // The Light section: the real lights the asset carries (info.json "lights", AssetLight), one shown at a time.
    InspectorSection* lightSection_ = nullptr;
    QCheckBox* lightOn_ = nullptr;
    QComboBox* lightPick_ = nullptr;
    QDoubleSpinBox* lightRadius_ = nullptr;
    QPushButton* lightAtBulbs_ = nullptr;
    std::vector<plynth::AssetLight> shownLights_;
    std::optional<std::vector<plynth::AssetMaterialPieces>> shownPieces_;
    std::string shownAsset_;
    int shownLight_ = 0;
    QComboBox* lightType_ = nullptr;
    QPushButton* lightColour_ = nullptr;
    QDoubleSpinBox* lightPower_ = nullptr;
    QDoubleSpinBox* lightAngle_ = nullptr;
    QDoubleSpinBox* lightWidth_ = nullptr;
    QDoubleSpinBox* lightHeight_ = nullptr;
    QDoubleSpinBox* lightOffset_[3] = {nullptr, nullptr, nullptr};
    QListWidget* lightBulbs_ = nullptr;
    std::array<double, 3> shownColour_{1.0, 0.9, 0.8};
    std::array<double, 3> shownFacing_{0.0, 0.0, -1.0};
    InspectorSection* materialsSection_ = nullptr;
    QWidget* materialsBox_ = nullptr;
    QVBoxLayout* materialsColumn_ = nullptr;
    bool importMaterialsEnabled_ = false;
    QPushButton* retry_ = nullptr;
    QPushButton* turnUpright_ = nullptr;
    QPushButton* openFolder_ = nullptr;
    QPushButton* compare_ = nullptr;
    QPushButton* optimize_ = nullptr;
    QPushButton* remove_ = nullptr;
};

}
