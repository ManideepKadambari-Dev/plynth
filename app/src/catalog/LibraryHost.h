#pragma once

#include <plynth/core/Addons.h>
#include <plynth/core/Generators.h>
#include <plynth/core/Library.h>
#include <plynth/core/Settings.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/MaterialCatalog.h>

#include <QObject>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <thread>

class QFileSystemWatcher;
class QTimer;

namespace plynth::app {

// Holds the machine settings and the open library for the whole window. Views ask it for the catalog and
// listen for its signals, so nothing else opens a database or writes the settings file.
class LibraryHost : public QObject {
    Q_OBJECT
public:
    explicit LibraryHost(QObject* parent = nullptr);

    const plynth::MachineSettings& settings() const { return settings_; }
    // True when settings.json was there at start. False means this is the first run.
    bool settingsExisted() const { return settingsExisted_; }
    // Text of the problem when settings.json could not be read, empty otherwise.
    const QString& settingsProblem() const { return settingsProblem_; }

    // Reads settings.json again, lets the function change only what the user chose, saves, and opens the library
    // the result names. Settings changed by the command line since the start are kept. When the file cannot be
    // read nothing is written and the reading error is returned.
    plynth::Status apply(const std::function<void(plynth::MachineSettings&)>& change);
    // The same for a change that only the window layout reads, such as where a window was left: the library is
    // not opened again. Before the first settings file exists the change is only kept in memory, so moving a
    // window never makes a first run look like a later one.
    plynth::Status applyLayout(const std::function<void(plynth::MachineSettings&)>& change);

    bool hasLibrary() const { return catalog_ != nullptr; }
    plynth::AssetCatalog* catalog() const { return catalog_.get(); }
    // The materials catalog of the open library. Null when no library is open or materials.db would not open.
    plynth::MaterialCatalog* materialCatalog() const { return materials_.get(); }
    const plynth::LibraryPaths& paths() const { return paths_; }
    // Why no library is open, as one plain sentence. Empty while one is open.
    const QString& libraryProblem() const { return libraryProblem_; }

    // A sentence about a custom shape file that was refused when the library opened, or empty.
    const QString& shapeNotice() const { return shapeNotice_; }

    // Copies the sample opening shapes into the library's shapes folder, registers the new ones and tells the
    // views. Returns one sentence for the status bar.
    QString addSampleShapes();

    // The generators of the open library, read from Library/generators/. Empty when no library is open.
    const plynth::GeneratorLibrary& generators() const { return generators_; }
    // The add-on cache when it was made by the Blender in use, else empty (not checked yet).
    const std::optional<plynth::AddonCache>& addonCache() const { return addonCache_; }
    // True while the add-on check runs in the background.
    bool checkingAddons() const { return probeRunning_; }
    // Issue 312: the words every place shows when no library folder is set: the message, and the reason in the
    // tooltip of a control that needs a library.
    static QString noLibraryTitle();  // "Choose a library folder"
    static QString noLibraryReason(); // "Needs a library folder. Choose one in Settings."
    // The one sentence a place shows while no library is open: noLibraryTitle(), or the saved problem when it is not
    // about a missing folder and has no command line steps in it.
    QString libraryMessage() const;
    // Asks the window to open Settings on its folders page. Any view may call it.
    void requestChooseLibrary() { emit chooseLibraryRequested(); }

    // Reads the generators folder again and tells the views. Returns what was found.
    void reloadGenerators();
    // Asks Blender which add-ons are enabled, on a worker thread, and writes the cache. Asked for while a check
    // runs, it ends with that one. Every call ends in addonCheckFinished, also after a failure.
    void checkAddons();
    // Copies the sample generators into the library, never overwriting. Returns the sentence to show.
    QString addSampleGenerators();
    // Turns the automatic add-on check on or off, for example off in screenshot mode.
    static void setAutoProbe(bool enabled) { autoProbe_ = enabled; }

    // The folder New project and the terminal start in: the projects setting, else Documents.
    QString projectsFolder() const;
    // The projects setting when its folder is on a locked or missing drive or share, else empty.
    QString unreachableProjectsFolder() const;

    // Whether a folder is there, gone, or cannot be read now (a locked or missing drive, a share that is not
    // connected, no read rights).
    enum class FolderReach { Here, Gone, NotReachable };
    static FolderReach reach(const std::filesystem::path& folder);

    // Hands the catalog's room types to core after the user edited them and tells the views.
    void roomTypesEdited();
    // Tells the views that assets were added, changed or removed.
    void assetsEdited();
    // Tells the views that materials were added, changed or removed.
    void materialsEdited();
    // Puts a project at the top of the recent list and saves the settings. Only the app calls this, when it opens
    // or saves a project.
    void recordProject(const std::filesystem::path& folder, const std::string& name);
    // Takes a project off the recent list and saves the settings. Nothing on disk is deleted.
    void forgetProject(const std::filesystem::path& folder);
    // Opens the library again, for example after the folder was created or the index rescanned.
    void reopen();

    // Says that a rescan the user asked for started or ended, so the catalog windows can show it in place.
    void noteRescan(bool materials, bool running) { emit rescanRunning(materials, running); }

signals:
    void chooseLibraryRequested();
    void libraryChanged();
    // A rescan of the assets, or of the materials, that the user asked for started or ended.
    void rescanRunning(bool materials, bool running);
    void roomTypesChanged();
    void assetsChanged();
    void materialsChanged();
    void recentChanged();
    // The generator list or the add-on cache changed.
    void generatorsChanged();
    // The add-on check finished; the text is one plain sentence.
    void addonCheckFinished(const QString& text);

private:
    void openMaterials();
    void watchGenerators();
    void readAddonCacheFile();
    void probeIfNeeded();
    bool editRecent(const std::function<bool(plynth::MachineSettings&)>& change);
    plynth::MachineSettings settings_;
    bool settingsExisted_ = false;
    QString settingsProblem_;
    std::unique_ptr<plynth::AssetCatalog> catalog_;
    std::unique_ptr<plynth::MaterialCatalog> materials_;
    plynth::LibraryPaths paths_;
    QString libraryProblem_;
    QString shapeNotice_;
    std::filesystem::path shapesRegistered_;
    plynth::GeneratorLibrary generators_;
    std::optional<plynth::AddonCache> addonCache_;
    QFileSystemWatcher* generatorWatcher_ = nullptr;
    QTimer* generatorTimer_ = nullptr;
    std::jthread probe_;
    bool probeRunning_ = false;
    bool checkWanted_ = false;
    static inline bool autoProbe_ = true;
};

}
