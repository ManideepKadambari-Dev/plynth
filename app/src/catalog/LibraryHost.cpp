#include "LibraryHost.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/RecentProjects.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/catalog/MaterialRescan.h>

#include <QDir>
#include <QFileSystemWatcher>
#include <QStandardPaths>
#include <QTimer>

#include <plynth/core/Blender.h>

namespace plynth::app {

namespace {

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The sentence shown after a check that worked.
QString checkedText(const plynth::AddonCache& cache)
{
    return QObject::tr("Checked the add-ons: %1 enabled in Blender.").arg(cache.enabled.size());
}

}

// Reads the machine settings and opens the library they name.
LibraryHost::LibraryHost(QObject* parent) : QObject(parent)
{
    const plynth::SettingsLoad load = plynth::loadSettings();
    settings_ = load.settings;
    settingsExisted_ = load.exists;
    if (!load.status.ok())
        settingsProblem_ = fromCore(load.status.message);
    reopen();
}

// Loads the settings fresh, applies the change, saves, then opens the library they name. A file that is
// missing is a first run and starts from defaults. A file that cannot be read is never overwritten. The library
// is opened again only when the library or Blender changed or none is open, because opening it reads the whole
// index and checks the add-ons.
plynth::Status LibraryHost::apply(const std::function<void(plynth::MachineSettings&)>& change)
{
    plynth::SettingsLoad load = plynth::loadSettings();
    if (!load.status.ok())
        return load.status;
    change(load.settings);
    const plynth::Status status = plynth::saveSettings(load.settings);
    if (!status.ok())
        return status;
    plynth::MachineSettings before = settings_;
    settings_ = load.settings;
    settingsExisted_ = true;
    settingsProblem_.clear();
    if (!catalog_ || before.library != settings_.library || before.blender != settings_.blender) {
        reopen();
        return status;
    }
    // The update check and window places are read where they are used; any other change still lets the views
    // read the settings again.
    before.updateCheck = settings_.updateCheck;
    before.windows = settings_.windows;
    if (before != settings_)
        emit libraryChanged();
    return status;
}

// Saves a window layout change without opening the library again.
plynth::Status LibraryHost::applyLayout(const std::function<void(plynth::MachineSettings&)>& change)
{
    plynth::SettingsLoad load = plynth::loadSettings();
    if (!load.status.ok())
        return load.status;
    if (!load.exists) {
        change(settings_);
        return {};
    }
    change(load.settings);
    const plynth::Status status = plynth::saveSettings(load.settings);
    if (status.ok())
        change(settings_);
    return status;
}

// Opens assets.db of the chosen library, hands its room types to core and registers its shapes once.
void LibraryHost::reopen()
{
    catalog_.reset();
    materials_.reset();
    libraryProblem_.clear();
    const plynth::LibraryChoice choice = plynth::chooseLibrary(std::nullopt, settings_);
    if (!choice.status.ok()) {
        libraryProblem_ = fromCore(choice.status.message);
        plynth::useRoomTypes({});
        generators_ = {};
        emit libraryChanged();
        emit roomTypesChanged();
        emit generatorsChanged();
        return;
    }
    plynth::Status status;
    catalog_ = plynth::AssetCatalog::open(choice.paths, status);
    if (!catalog_) {
        libraryProblem_ = fromCore(status.message);
        plynth::useRoomTypes({});
    } else {
        paths_ = choice.paths;
        openMaterials();
        plynth::useRoomTypes(catalog_->roomTypeList());
        if (shapesRegistered_ != paths_.shapes) {
            shapesRegistered_ = paths_.shapes;
            const plynth::ShapeFolderLoad load = plynth::registerShapeFolder(paths_.shapes);
            shapeNotice_.clear();
            if (!load.refused.empty())
                shapeNotice_ = QObject::tr("The shape file %1 was not used. %2")
                                   .arg(QString::fromStdWString(load.refused.front().first.filename().wstring()),
                                        fromCore(load.refused.front().second.message));
            const plynth::TrimProfileFolderLoad profiles = plynth::registerTrimProfileFolder(paths_.shapes);
            if (shapeNotice_.isEmpty() && !profiles.refused.empty())
                shapeNotice_ = QObject::tr("The trim profile file %1 was not used. %2")
                                   .arg(fromCore(profiles.refused.front().first),
                                        fromCore(profiles.refused.front().second.message));
        }
    }
    if (catalog_) {
        generators_ = plynth::loadGeneratorFolder(paths_.generators);
        watchGenerators();
        readAddonCacheFile();
    } else {
        generators_ = {};
    }
    emit libraryChanged();
    emit roomTypesChanged();
    emit generatorsChanged();
    if (catalog_)
        probeIfNeeded();
}

// Watches the generators folder and reads it again two quiet seconds after a change. The folder is made when
// missing so the watch has something to follow.
void LibraryHost::watchGenerators()
{
    if (!generatorWatcher_) {
        generatorWatcher_ = new QFileSystemWatcher(this);
        generatorTimer_ = new QTimer(this);
        generatorTimer_->setSingleShot(true);
        generatorTimer_->setInterval(1000);
        connect(generatorTimer_, &QTimer::timeout, this, &LibraryHost::reloadGenerators);
        connect(generatorWatcher_, &QFileSystemWatcher::directoryChanged, this, [this]() { generatorTimer_->start(); });
        connect(generatorWatcher_, &QFileSystemWatcher::fileChanged, this, [this]() { generatorTimer_->start(); });
    }
    if (!generatorWatcher_->directories().isEmpty())
        generatorWatcher_->removePaths(generatorWatcher_->directories());
    if (!generatorWatcher_->files().isEmpty())
        generatorWatcher_->removePaths(generatorWatcher_->files());
    std::error_code ignored;
    std::filesystem::create_directories(paths_.generators, ignored);
    generatorWatcher_->addPath(QString::fromStdWString(paths_.generators.wstring()));
    for (const plynth::GeneratorInfo& info : generators_.generators)
        generatorWatcher_->addPath(QString::fromStdWString(info.file.wstring()));
}

// Reads the generators folder again and tells the views when the list differs.
void LibraryHost::reloadGenerators()
{
    if (!catalog_)
        return;
    plynth::GeneratorLibrary fresh = plynth::loadGeneratorFolder(paths_.generators);
    const bool same = fresh.generators == generators_.generators && fresh.refused.size() == generators_.refused.size();
    generators_ = std::move(fresh);
    watchGenerators();
    if (!same)
        emit generatorsChanged();
}

// Reads the add-on cache file. Without a running Blender check it is trusted as it is.
void LibraryHost::readAddonCacheFile()
{
    addonCache_.reset();
    const plynth::AddonCacheRead read = plynth::readAddonCache(plynth::addonCacheFile());
    if (read.status.ok() && read.cache)
        addonCache_ = read.cache;
}

// Starts the background check when the cache is missing or was made by another Blender.
void LibraryHost::probeIfNeeded()
{
    if (!autoProbe_ || probeRunning_)
        return;
    const std::optional<plynth::AddonCache> cached = addonCache_;
    const plynth::MachineSettings settings = settings_;
    probeRunning_ = true;
    probe_ = std::jthread([this, cached, settings](std::stop_token stop) {
        std::optional<plynth::AddonCache> result;
        bool answered = true;
        QString text;
        const plynth::BlenderChoice choice = plynth::chooseBlender(std::nullopt, settings, stop);
        if (!choice.status.ok()) {
            text = fromCore(choice.status.message);
        } else if (cached && plynth::addonCacheMatches(*cached, choice.install)) {
            result = cached;
            answered = false;
        } else {
            const plynth::AddonProbe probe = plynth::probeAddons(choice.install, plynth::addonCacheFile(), {true, plynth::kAddonProbeTimeout, {}}, stop);
            if (probe.status.ok()) {
                result = probe.cache;
                text = checkedText(probe.cache);
            } else {
                text = fromCore(probe.status.message);
            }
        }
        QMetaObject::invokeMethod(this, [this, result, answered, text]() {
            probeRunning_ = false;
            addonCache_ = result;
            emit generatorsChanged();
            if (!checkWanted_)
                return;
            checkWanted_ = false;
            // A check asked for during this run takes its answer when Blender was asked, else it asks now.
            if (answered)
                emit addonCheckFinished(text);
            else
                checkAddons();
        }, Qt::QueuedConnection);
    });
}

// Runs the add-on check now, even when the cache looks right. Asked for while a check runs, it waits for that
// one, so every call ends in addonCheckFinished.
void LibraryHost::checkAddons()
{
    if (probeRunning_) {
        checkWanted_ = true;
        return;
    }
    const plynth::MachineSettings settings = settings_;
    probeRunning_ = true;
    emit generatorsChanged();
    probe_ = std::jthread([this, settings](std::stop_token stop) {
        QString text;
        std::optional<plynth::AddonCache> result;
        const plynth::BlenderChoice choice = plynth::chooseBlender(std::nullopt, settings, stop);
        if (!choice.status.ok()) {
            text = fromCore(choice.status.message);
        } else {
            const plynth::AddonProbe probe = plynth::probeAddons(choice.install, plynth::addonCacheFile(), {true, plynth::kAddonProbeTimeout, {}}, stop);
            if (probe.status.ok()) {
                result = probe.cache;
                text = checkedText(probe.cache);
            } else {
                text = fromCore(probe.status.message);
            }
        }
        QMetaObject::invokeMethod(this, [this, result, text]() {
            probeRunning_ = false;
            checkWanted_ = false;
            if (result)
                addonCache_ = result;
            emit generatorsChanged();
            emit addonCheckFinished(text);
        }, Qt::QueuedConnection);
    });
}

// Copies the sample generators from the samples folder core finds into the library.
QString LibraryHost::addSampleGenerators()
{
    if (!catalog_)
        return tr("Open a library first.");
    const std::filesystem::path from = plynth::sampleGeneratorsFolder();
    if (from.empty())
        return tr("The sample generators folder was not found next to the program.");
    const plynth::SampleGeneratorsCopy copy = plynth::addSampleGenerators(paths_.generators, from);
    reloadGenerators();
    if (!copy.status.ok())
        return fromCore(copy.status.message);
    return tr("Added %1 sample generators, %2 were already there.").arg(copy.copied.size()).arg(copy.skipped.size());
}

// The words shown where a library folder is missing: the message.
QString LibraryHost::noLibraryTitle()
{
    return QStringLiteral("Choose a library folder");
}

// The sentence a place shows while no library is open.
QString LibraryHost::libraryMessage() const
{
    if (libraryProblem_.isEmpty() || libraryProblem_.contains(QStringLiteral("plynth library")) ||
        libraryProblem_.contains(QStringLiteral("No library folder")) || libraryProblem_.contains(QStringLiteral("not a library")))
        return noLibraryTitle();
    return libraryProblem_;
}

// The reason shown in the tooltip of a control that needs a library folder.
QString LibraryHost::noLibraryReason()
{
    return QStringLiteral("Needs a library folder. Choose one in Settings.");
}

// Copies the sample shapes into the library, registers the folder again (shapes already known are skipped
// by core) and tells the views so the opening shape lists fill again.
QString LibraryHost::addSampleShapes()
{
    if (!hasLibrary())
        return QObject::tr("Open a library first.");
    const std::filesystem::path from = plynth::sampleShapesFolder();
    if (from.empty())
        return QObject::tr("The sample shapes folder was not found next to the program.");
    const plynth::SampleShapesCopy copy = plynth::addSampleShapes(paths_, from);
    if (!copy.status.ok())
        return fromCore(copy.status.message);
    plynth::registerShapeFolder(paths_.shapes);
    emit libraryChanged();
    if (copy.copied.empty())
        return QObject::tr("All %n sample shape(s) are already in the library.", nullptr, int(copy.skipped.size()));
    return QObject::tr("Added %n sample shape(s). %1 already there.", nullptr, int(copy.copied.size()))
        .arg(copy.skipped.size());
}

// Opens materials.db as "plynth materials list" does: an empty index next to folders in materials/items is
// rebuilt once, so a library filled by hand or by an older run shows its materials.
void LibraryHost::openMaterials()
{
    plynth::Status status;
    materials_ = plynth::openMaterialCatalog(paths_, status);
}

// Changes only the recent list of the settings file through core, and copies the list back. A settings file that
// could not be read at start is never written.
bool LibraryHost::editRecent(const std::function<bool(plynth::MachineSettings&)>& change)
{
    if (!settingsProblem_.isEmpty())
        return false;
    std::vector<plynth::RecentProject> recent;
    if (!plynth::editRecentProjects(plynth::settingsFile(), change, &recent).ok())
        return false;
    settings_.recentProjects = recent;
    emit recentChanged();
    return true;
}

// Adds the project to the recent list and writes the settings file.
void LibraryHost::recordProject(const std::filesystem::path& folder, const std::string& name)
{
    editRecent([&](plynth::MachineSettings& settings) {
        plynth::addRecentProject(settings, folder, name, plynth::sessionNow());
        return true;
    });
}

// Removes the project from the recent list and writes the settings file.
void LibraryHost::forgetProject(const std::filesystem::path& folder)
{
    editRecent([&](plynth::MachineSettings& settings) { return plynth::removeRecentProject(settings, folder); });
}

// The projects folder from the settings, or Documents when none is set or it cannot be reached now.
QString LibraryHost::projectsFolder() const
{
    if (settings_.projects.has_value() && reach(*settings_.projects) == FolderReach::Here)
        return QDir::toNativeSeparators(QString::fromStdWString(settings_.projects->wstring()));
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

// The projects setting when its folder cannot be reached now, else empty.
QString LibraryHost::unreachableProjectsFolder() const
{
    if (settings_.projects.has_value() && reach(*settings_.projects) != FolderReach::Here)
        return QDir::toNativeSeparators(QString::fromStdWString(settings_.projects->wstring()));
    return {};
}

// Says whether a folder is there, gone, or on a drive or share that cannot be read now. Never throws.
LibraryHost::FolderReach LibraryHost::reach(const std::filesystem::path& folder)
{
    std::error_code ec;
    if (std::filesystem::is_directory(folder, ec))
        return FolderReach::Here;
    if (ec && ec != std::errc::no_such_file_or_directory)
        return FolderReach::NotReachable;
    const std::filesystem::path root = folder.root_path();
    std::error_code rootEc;
    if (!root.empty() && !std::filesystem::exists(root, rootEc))
        return FolderReach::NotReachable;
    return rootEc ? FolderReach::NotReachable : FolderReach::Gone;
}

// Gives core the catalog's room types again, then tells the views to redraw labels and pickers.
void LibraryHost::roomTypesEdited()
{
    if (catalog_)
        plynth::useRoomTypes(catalog_->roomTypeList());
    emit roomTypesChanged();
}

// Tells the views to read the materials again.
void LibraryHost::materialsEdited()
{
    emit materialsChanged();
}

// Tells the views to read the assets again.
void LibraryHost::assetsEdited()
{
    emit assetsChanged();
}

}
