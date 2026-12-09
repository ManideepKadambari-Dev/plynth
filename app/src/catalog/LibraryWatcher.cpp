#include "LibraryWatcher.h"

#include "ImportQueue.h"
#include "LibraryHost.h"
#include "materials/MaterialImportQueue.h"
#include "materials/MaterialRefresher.h"
#include "window/BackgroundTask.h"
#include "window/WindowWork.h"

#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/MaterialImport.h>
#include <plynth/core/catalog/MaterialRescan.h>

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTimer>

#include <memory>

namespace plynth::app {

namespace {

constexpr int kSettleMs = 2000;
constexpr int kInboxPollMs = 1000;
constexpr int kMaxWatchedItems = 400;

// Turns a standard path into Qt text.
QString toQt(const std::filesystem::path& path)
{
    return QString::fromStdWString(path.wstring());
}

// Adds up the size of a file, or of every file in a folder. Stops early when asked to.
qint64 totalBytes(const QString& path, const std::stop_token& stop)
{
    const QFileInfo info(path);
    if (!info.isDir())
        return info.size();
    qint64 total = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext() && !stop.stop_requested()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

// The same library, so a result that comes back after the library changed is not used.
bool sameLibrary(const plynth::LibraryPaths& a, const plynth::LibraryPaths& b)
{
    return a.root == b.root;
}

}

// Starts watching the library the host has open.
LibraryWatcher::LibraryWatcher(LibraryHost& host, ImportQueue& queue, QObject* parent)
    : QObject(parent), host_(host), queue_(queue)
{
    watcher_ = new QFileSystemWatcher(this);
    inboxTimer_ = new QTimer(this);
    inboxTimer_->setInterval(kInboxPollMs);
    connect(inboxTimer_, &QTimer::timeout, this, &LibraryWatcher::checkInbox);
    itemsTimer_ = new QTimer(this);
    itemsTimer_->setSingleShot(true);
    itemsTimer_->setInterval(kSettleMs);
    connect(itemsTimer_, &QTimer::timeout, this, [this]() { rescan(false); });
    materialsTimer_ = new QTimer(this);
    materialsTimer_->setSingleShot(true);
    materialsTimer_->setInterval(kSettleMs);
    connect(materialsTimer_, &QTimer::timeout, this, [this]() { rescanMaterials(false); });
    // The inbox poll is not named in the running work list: it runs every second and ends at once when stopped.
    inboxTask_ = new BackgroundTask(nullptr, tr("Library inbox check"), this);
    rescanTask_ = new BackgroundTask(windowWork(), tr("Library rescan"), this);
    materialsTask_ = new BackgroundTask(windowWork(), tr("Materials rescan"), this);

    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
        if (!active_ || !host_.hasLibrary())
            return;
        const QString clean = QDir::cleanPath(path);
        const QString materialItems = QDir::cleanPath(toQt(host_.paths().materialItems));
        if (clean == materialItems || clean.startsWith(materialItems + QLatin1Char('/')))
            materialsTimer_->start();
        else if (clean == QDir::cleanPath(toQt(host_.paths().assetInbox)) ||
                 clean == QDir::cleanPath(toQt(host_.paths().materialInbox)))
            inboxTimer_->start();
        else
            itemsTimer_->start();
        if (clean == QDir::cleanPath(toQt(host_.paths().assetItems)) || clean == materialItems)
            follow();
    });
    connect(&host_, &LibraryHost::libraryChanged, this, &LibraryWatcher::follow);
    follow();
}

// Turns watching on or off.
void LibraryWatcher::setActive(bool active)
{
    active_ = active;
    follow();
}

// Points the watcher at the inbox, the items folder and each item folder.
void LibraryWatcher::follow()
{
    if (!watcher_->directories().isEmpty())
        watcher_->removePaths(watcher_->directories());
    inboxTimer_->stop();
    if (!active_ || !host_.hasLibrary())
        return;
    const plynth::LibraryPaths& paths = host_.paths();
    watcher_->addPath(toQt(paths.assetInbox));
    watcher_->addPath(toQt(paths.materialInbox));
    watcher_->addPath(toQt(paths.assetItems));
    watcher_->addPath(toQt(paths.materialItems));
    int count = 0;
    for (const QFileInfo& info : QDir(toQt(paths.assetItems)).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (info.fileName().startsWith(QLatin1Char('.')))
            continue;
        if (++count > kMaxWatchedItems)
            break;
        watcher_->addPath(info.absoluteFilePath());
    }
    count = 0;
    for (const QFileInfo& info : QDir(toQt(paths.materialItems)).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (info.fileName().startsWith(QLatin1Char('.')))
            continue;
        if (++count > kMaxWatchedItems)
            break;
        watcher_->addPath(info.absoluteFilePath());
    }
    inboxTimer_->start();
}

// Lists the inbox entries and measures their sizes on a worker thread. A poll that comes while the last one still
// measures is skipped.
void LibraryWatcher::checkInbox()
{
    if (!active_ || !host_.hasLibrary()) {
        inboxTimer_->stop();
        return;
    }
    if (inboxTask_->running())
        return;
    const plynth::LibraryPaths paths = host_.paths();
    const bool withMaterials = materialQueue_ != nullptr;
    auto sizes = std::make_shared<InboxSizes>();
    auto assetCount = std::make_shared<std::size_t>(0);
    connect(
        inboxTask_, &BackgroundTask::finished, this,
        [this, paths, sizes, assetCount](const QVariant&, bool cancelled) {
            if (cancelled || !active_ || !host_.hasLibrary() || !sameLibrary(paths, host_.paths()))
                return;
            useInboxSizes(*sizes, *assetCount);
        },
        Qt::SingleShotConnection);
    inboxTask_->start([paths, withMaterials, sizes, assetCount](std::stop_token stop,
                                                                const std::function<void(const QString&, int)>&) {
        std::vector<std::filesystem::path> entries = plynth::inboxEntries(paths);
        *assetCount = entries.size();
        if (withMaterials) {
            const std::vector<std::filesystem::path> more = plynth::materialInboxEntries(paths);
            entries.insert(entries.end(), more.begin(), more.end());
        }
        for (const std::filesystem::path& entry : entries) {
            if (stop.stop_requested())
                break;
            sizes->emplace_back(entry, totalBytes(toQt(entry), stop));
        }
        return QVariant(true);
    });
}

// Queues every inbox entry whose size has not changed for two seconds.
void LibraryWatcher::useInboxSizes(const InboxSizes& entries, std::size_t assetEntries)
{
    QSet<QString> present;
    const QDateTime now = QDateTime::currentDateTime();
    size_t index = 0;
    for (const auto& [entry, bytes] : entries) {
        const bool forMaterials = index++ >= assetEntries;
        if (forMaterials && materialQueue_ == nullptr)
            continue;
        const QString path = toQt(entry);
        present.insert(path);
        if (queued_.contains(path) || (forMaterials ? materialQueue_->hasEntry(path) : queue_.hasEntry(path)))
            continue;
        Seen& seen = seen_[path];
        if (seen.bytes != bytes) {
            seen.bytes = bytes;
            seen.since = now;
            continue;
        }
        if (seen.since.msecsTo(now) >= kSettleMs) {
            queued_.insert(path);
            if (forMaterials)
                materialQueue_->enqueueInbox(path);
            else
                queue_.enqueueInbox(path);
        }
    }
    for (auto it = seen_.begin(); it != seen_.end();)
        it = present.contains(it.key()) ? std::next(it) : seen_.erase(it);
    for (auto it = queued_.begin(); it != queued_.end();)
        it = present.contains(*it) ? std::next(it) : queued_.erase(it);
    if (present.isEmpty())
        inboxTimer_->stop();
    else if (!inboxTimer_->isActive())
        inboxTimer_->start();
}

// Rebuilds the index from items/ on a worker thread with its own catalog connection, then queues a render for
// each changed asset.blend. A rescan asked for while one runs follows when it ends.
void LibraryWatcher::rescan(bool announce)
{
    if (!host_.hasLibrary())
        return;
    if (announce)
        host_.noteRescan(false, true);
    if (rescanTask_->running()) {
        rescanAgain_ = true;
        rescanAnnounce_ = rescanAnnounce_ || announce;
        return;
    }
    const plynth::LibraryPaths paths = host_.paths();
    auto found = std::make_shared<plynth::RescanReport>();
    auto opened = std::make_shared<bool>(false);
    connect(
        rescanTask_, &BackgroundTask::finished, this,
        [this, paths, found, opened, announce](const QVariant&, bool) {
            if (!(rescanAgain_ && rescanAnnounce_))
                host_.noteRescan(false, false);
            if (*opened && host_.hasLibrary() && sameLibrary(paths, host_.paths()))
                useRescan(*found, announce);
            if (rescanAgain_) {
                const bool again = rescanAnnounce_;
                rescanAgain_ = false;
                rescanAnnounce_ = false;
                rescan(again);
            }
        },
        Qt::SingleShotConnection);
    rescanTask_->start([paths, found, opened](std::stop_token, const std::function<void(const QString&, int)>&) {
        plynth::Status status;
        const std::unique_ptr<plynth::AssetCatalog> catalog = plynth::AssetCatalog::open(paths, status);
        if (!catalog)
            return QVariant(false);
        *found = catalog->rescan();
        *opened = true;
        return QVariant(true);
    });
}

// Queues a render for each changed asset.blend the rescan found and tells the views.
void LibraryWatcher::useRescan(const plynth::RescanReport& report, bool announce)
{
    bool changed = report.added + report.updated + report.removed > 0;
    for (const std::string& id : report.needsRefresh) {
        const std::optional<plynth::AssetRecord> record = host_.catalog()->asset(id);
        queue_.enqueueRefresh(QString::fromStdString(id),
                              record ? QString::fromStdString(record->name) : QString::fromStdString(id));
        changed = true;
    }
    if (changed)
        host_.assetsEdited();
    follow();
    if (announce)
        emit message(tr("Rescan: %1 added, %2 changed, %3 removed, %4 to render again.")
                     .arg(report.added)
                     .arg(report.updated)
                     .arg(report.removed)
                     .arg(report.needsRefresh.size()));
}

// Rebuilds the materials index from items/ as "plynth materials rescan" does, on a worker thread with its own
// catalog connection, and queues a refresh for each material that needs one. The renders run in the refresher,
// one by one on its worker thread, so the window does not wait for Blender.
void LibraryWatcher::rescanMaterials(bool announce)
{
    if (!host_.hasLibrary() || host_.materialCatalog() == nullptr)
        return;
    if (announce)
        host_.noteRescan(true, true);
    if (materialsTask_->running()) {
        materialsAgain_ = true;
        materialsAnnounce_ = materialsAnnounce_ || announce;
        return;
    }
    plynth::ImportContext context;
    context.library = host_.paths();
    context.settings = host_.settings();
    auto found = std::make_shared<plynth::RescanReport>();
    auto opened = std::make_shared<bool>(false);
    const plynth::LibraryPaths paths = host_.paths();
    connect(
        materialsTask_, &BackgroundTask::finished, this,
        [this, paths, found, opened, announce](const QVariant&, bool) {
            if (!(materialsAgain_ && materialsAnnounce_))
                host_.noteRescan(true, false);
            if (*opened && host_.hasLibrary() && sameLibrary(paths, host_.paths()))
                useMaterialsRescan(*found, announce);
            if (materialsAgain_) {
                const bool again = materialsAnnounce_;
                materialsAgain_ = false;
                materialsAnnounce_ = false;
                rescanMaterials(again);
            }
        },
        Qt::SingleShotConnection);
    materialsTask_->start([context, found, opened](std::stop_token, const std::function<void(const QString&, int)>&) {
        plynth::Status status;
        const std::unique_ptr<plynth::MaterialCatalog> catalog = plynth::openMaterialCatalog(context.library, status);
        if (!catalog)
            return QVariant(false);
        *found = plynth::rescanMaterials(*catalog, context, false).report;
        *opened = true;
        return QVariant(true);
    });
}

// Queues a refresh for each material the rescan found changed and tells the views.
void LibraryWatcher::useMaterialsRescan(const plynth::RescanReport& report, bool announce)
{
    bool changed = report.added + report.updated + report.removed > 0;
    for (const std::string& id : report.needsRefresh) {
        if (materialRefresher_ != nullptr)
            materialRefresher_->enqueue(QString::fromStdString(id));
        changed = true;
    }
    if (changed)
        host_.materialsEdited();
    follow();
    if (announce)
        emit message(tr("Rescan of materials: %1 added, %2 changed, %3 removed, %4 to render again.")
                     .arg(report.added)
                     .arg(report.updated)
                     .arg(report.removed)
                     .arg(report.needsRefresh.size()));
}

// Rescans the materials at once.
void LibraryWatcher::rescanMaterialsNow()
{
    rescanMaterials(true);
}

// Reads the inbox and rescans at once.
void LibraryWatcher::rescanNow()
{
    queued_.clear();
    checkInbox();
    rescan(true);
}

}
