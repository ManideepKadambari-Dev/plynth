#pragma once

#include <plynth/core/catalog/MaterialCatalog.h>

#include <QHash>
#include <QPixmap>
#include <QStringList>
#include <QWidget>

#include <array>
#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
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

class EmptyState;
class InspectorSection;
class LibraryHost;
class ProgressLine;

// The Materials window: the title with Rescan and Import, search with the group and class filters and the group
// buttons, the thumbnail grid with a note when it is empty, and the details of the selected material. It
// reads the catalog through LibraryHost and changes materials only with catalog calls. A new tile size or Retry
// asks the window to clean the material again. The texture placement (offset and rotation) is saved as it is.
class MaterialsPanel : public QWidget {
    Q_OBJECT
public:
    MaterialsPanel(LibraryHost& host, QWidget* parent = nullptr);

    // Reads the catalog again and rebuilds the filter, the grid and the details.
    void refresh();
    // Selects a material by id. Returns false when it is not in the grid.
    bool selectMaterial(const QString& id);
    QString selectedId() const;
    // Tells the panel which materials are being cleaned and rendered, so Retry waits for them.
    void setBusyMaterials(const QStringList& ids);
    // Lets the window turn Retry on and off while no Blender job can start.
    void setRenderEnabled(bool enabled);
    // Lets the window turn Import and the sample button on and off with the library.
    void setImportEnabled(bool enabled, const QString& tip);
    // Puts a widget (the import queue) between the grid and the details, and under the empty state text.
    void setQueueView(QWidget* view);
    // Scrolls the details to the group list and puts the focus on it.
    void showGroups();

signals:
    void importRequested();
    void samplesRequested();
    void rescanRequested();
    void setupRequested();
    void retryRequested(const QString& id);
    void message(const QString& text);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void snapSplit();
    void buildControls(QVBoxLayout* column);
    void buildDetails();
    void fillGroupFilter();
    void fillClassFilter();
    void fillGrid();
    void clearFilters();
    void showRescan(bool running);
    void showDetails();
    void fitDetails();
    void applyEdit(const plynth::MaterialEdit& edit);
    void removeSelected();
    void addGroup();
    void renameGroup();
    void removeGroup();
    void updateGroupButtons();
    QPixmap tilePixmap(const plynth::MaterialRecord& record);

    LibraryHost& host_;
    bool refreshing_ = false;
    bool renderEnabled_ = false;
    std::optional<plynth::MaterialRecord> current_;
    QStringList busy_;
    QHash<QString, QPixmap> tileCache_;

    QLineEdit* search_ = nullptr;
    QTimer* searchTimer_ = nullptr;
    QComboBox* group_ = nullptr;
    QComboBox* classFilter_ = nullptr;
    QPushButton* rescan_ = nullptr;
    ProgressLine* rescanLine_ = nullptr; // shown in the top row while a rescan the user asked for runs
    QPushButton* addGroup_ = nullptr;
    QPushButton* renameGroup_ = nullptr;
    QPushButton* removeGroup_ = nullptr;
    QPushButton* import_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    EmptyState* noLibrary_ = nullptr;   // shown while no library folder is set
    EmptyState* noMaterials_ = nullptr; // shown while the library has no material yet
    QPushButton* samples_ = nullptr;
    // The grid, or a note with Clear filters when the search and the filters match nothing.
    QStackedWidget* gridPages_ = nullptr;
    EmptyState* gridEmpty_ = nullptr;
    QVBoxLayout* column_ = nullptr;
    QWidget* controls_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QLabel* countLabel_ = nullptr;
    QListView* grid_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QScrollArea* detailsScroll_ = nullptr;

    QLabel* thumb_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLabel* idLabel_ = nullptr;
    QDoubleSpinBox* tileWidth_ = nullptr;
    QDoubleSpinBox* tileHeight_ = nullptr;
    QDoubleSpinBox* offsetU_ = nullptr;
    QDoubleSpinBox* offsetV_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    std::array<double, 2> shownOffset_{0.0, 0.0}; // the texture placement of the shown material as saved
    double shownRotation_ = 0.0;
    QLabel* textureLabel_ = nullptr;
    QGridLayout* mapsGrid_ = nullptr;
    QWidget* mapsBox_ = nullptr;
    QLabel* sourceLabel_ = nullptr;
    QComboBox* license_ = nullptr;
    QComboBox* class_ = nullptr;
    QLineEdit* author_ = nullptr;
    QString shownAuthor_; // the author of the shown material as saved
    QListWidget* groups_ = nullptr;
    InspectorSection* groupsSection_ = nullptr;
    InspectorSection* mapsSection_ = nullptr;
    QLineEdit* tags_ = nullptr;
    QLabel* problems_ = nullptr;
    QPushButton* retry_ = nullptr;
    QPushButton* openFolder_ = nullptr;
    QPushButton* remove_ = nullptr;
};

}
