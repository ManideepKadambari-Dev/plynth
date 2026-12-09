#pragma once

#include <plynth/core/catalog/AssetImport.h>

#include <QObject>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

namespace plynth::app {

class LibraryHost;

// One line of the import queue: what it is, how far it got, or why it failed.
struct QueueItem {
    enum class Kind { Import, Inbox, Refresh };
    enum class State { Waiting, Running, Failed };

    int id = 0;
    Kind kind = Kind::Import;
    State state = State::Waiting;
    QString title;       // file name, or the asset name for a render
    QString assetId;     // for a render or a turn
    bool turn = false;   // a Refresh item that turns the asset upright first
    int turnX = 0;       // quarter turns in degrees, used when turn is set
    int turnY = 0;
    int turnZ = 0;
    QString stage;       // "Waiting", "Preparing", the worker's step text, "Saving"
    int percent = 0;     // 0 to 100
    int stepIndex = 0;   // the Blender step that runs now, 1 based; 0 outside the Blender stage
    int stepCount = 0;   // how many Blender steps the job has; 0 when not known
    QString message;     // the failure, in plain words
    QString workFolder;  // set when a Blender failure kept its work folder for the log
    bool pickable = false; // the importer listed several models, so the user can pick one and try again
    bool missingImages = false; // the import stopped because images were missing: offer Import anyway
    QString origin;      // the id of the source card in the Sources window that started it, empty otherwise
    plynth::ImportRequest request;
    std::filesystem::path entry;
    std::filesystem::path movedTo; // where the inbox put the entry after a failure, as core reported it
    std::stop_source stop;
};

// Runs imports, inbox entries and thumbnail renders one at a time on a worker thread. The worker opens its
// own AssetCatalog, so the window's catalog is never used from two threads.
class ImportQueue : public QObject {
    Q_OBJECT
public:
    explicit ImportQueue(LibraryHost& host, QObject* parent = nullptr);
    ~ImportQueue() override;

    // Adds a file or folder to import with default fields. Returns the item id.
    // origin names the source card in the Sources window that started it, so its progress shows there.
    int enqueueImport(const QString& path, const QString& origin = QString());
    // Adds an import with every field of the request: an address, a chosen importer, options.
    int enqueueRequest(const plynth::ImportRequest& request, const QString& origin = QString());
    // Adds an entry of the library inbox.
    int enqueueInbox(const QString& path);
    // Adds a measure and thumbnail render of an asset. Does nothing when one is already waiting.
    int enqueueRefresh(const QString& assetId, const QString& assetName);
    // Adds "turn this asset upright": the cleanup job again with these quarter turns, then a new thumbnail. Does
    // nothing when a render or turn of the asset is already waiting.
    int enqueueTurn(const QString& assetId, const QString& assetName, int turnX, int turnY, int turnZ);

    const std::vector<QueueItem>& items() const { return items_; }
    // The item with this id, or null.
    const QueueItem* item(int id) const;
    // True while an item is waiting or running.
    bool busy() const;
    // Ids of the assets that have a render waiting or running.
    QStringList refreshingAssets() const;
    // True when an inbox entry with this path is already queued or running.
    bool hasEntry(const QString& path) const;
    // Stops a running item, or removes a waiting or failed one.
    void cancel(int id);
    // Removes a failed item from the list.
    void dismiss(int id);
    // Repeats a failed import that stopped for missing images, going on with a neutral colour for them.
    void importAnyway(int id);

signals:
    void itemsChanged();
    // An item ended. ok false with a message for a failure; cancelled items are removed without this.
    // origin is the source card that started it, empty for any other item.
    void finished(int kind, bool ok, const QString& assetId, const QString& message, bool thumbnailFailed,
                  const QString& origin);

private:
    int add(QueueItem item);
    void startNext();
    void onProgress(int id, const plynth::ImportProgress& progress);
    void onDone(int id, const plynth::ImportOutcome& outcome);
    QueueItem* find(int id);

    LibraryHost& host_;
    std::vector<QueueItem> items_;
    int nextId_ = 1;
    bool running_ = false;
    std::optional<plynth::BlenderInstall> blender_; // the Blender found for the last job, reused for the batch
    plynth::MachineSettings blenderFor_;            // the settings it was found with
    std::jthread worker_;
};

}
