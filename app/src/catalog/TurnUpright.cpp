#include "TurnUpright.h"

#include "catalog/ImportQueue.h"
#include "catalog/LibraryHost.h"

#include <plynth/core/commands/ItemSizeCommands.h>

#include <QMessageBox>
#include <QPushButton>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// How many asset items of the project use this asset at another size than the new one.
int itemsToUpdate(const plynth::Project& project, const std::string& assetId, const plynth::ItemSize& size)
{
    int count = 0;
    for (const plynth::Floor& floor : project.plan.floors)
        for (const plynth::Item& item : floor.items)
            if (!plynth::isGeneratorItem(item) && item.asset == assetId && !(item.size == size))
                ++count;
    return count;
}

}

// Keeps what it needs and listens for the end of queue items.
TurnUpright::TurnUpright(LibraryHost& host, ImportQueue& queue, std::function<const plynth::Project*()> project,
                         std::function<plynth::Status(std::unique_ptr<plynth::Command>)> run, QWidget* dialogParent)
    : QObject(dialogParent), host_(host), queue_(queue), project_(std::move(project)), run_(std::move(run)),
      dialogParent_(dialogParent)
{
    connect(&queue_, &ImportQueue::finished, this,
            [this](int kind, bool ok, const QString& assetId, const QString& text, bool, const QString&) {
                onFinished(kind, ok, assetId, text);
            });
}

// Queues the turn and remembers the asset until it ends.
void TurnUpright::turn(const QString& assetId, int turnX, int turnY, int turnZ)
{
    if (!host_.catalog())
        return;
    const std::optional<plynth::AssetRecord> record = host_.catalog()->asset(assetId.toStdString());
    queue_.enqueueTurn(assetId, record ? fromCore(record->name) : assetId, turnX, turnY, turnZ);
    pending_.insert(assetId);
}

// After a good turn, asks about the placed items. A failed turn only drops the asset from the waiting set.
void TurnUpright::onFinished(int kind, bool ok, const QString& assetId, const QString&)
{
    if (kind != static_cast<int>(QueueItem::Kind::Refresh) || !pending_.contains(assetId))
        return;
    pending_.remove(assetId);
    if (!ok || !host_.catalog())
        return;
    const std::optional<plynth::AssetRecord> record = host_.catalog()->asset(assetId.toStdString());
    const plynth::Project* project = project_ ? project_() : nullptr;
    if (!record || project == nullptr)
        return;
    const plynth::ItemSize size{record->size.width, record->size.depth, record->size.height};
    const int count = itemsToUpdate(*project, record->id, size);
    if (count == 0)
        return;

    QMessageBox box(dialogParent_);
    box.setIcon(QMessageBox::NoIcon);
    box.setWindowTitle(tr("Update sizes"));
    box.setTextFormat(Qt::PlainText);
    box.setText(count == 1 ? tr("Update the size of the 1 placed item?") : tr("Update the size of the %1 placed items?").arg(count));
    box.setInformativeText(tr("The asset was turned. Placed items keep their old size until you update them. "
                              "Update sizes is one step you can undo."));
    QPushButton* yes = box.addButton(tr("Update sizes"), QMessageBox::AcceptRole);
    QPushButton* no = box.addButton(tr("Not now"), QMessageBox::RejectRole);
    yes->setToolTip(tr("Give every placed item of this asset its new size"));
    no->setToolTip(tr("Leave the placed items as they are. You can update one item from its properties"));
    box.setDefaultButton(yes);
    box.exec();
    if (box.clickedButton() != yes)
        return;
    // The project may have changed while the question was open.
    project = project_ ? project_() : nullptr;
    if (project == nullptr)
        return;
    std::unique_ptr<plynth::Command> command = plynth::updateItemSizesCommand(*project, record->id, size);
    if (!command)
        return;
    if (run_(std::move(command)).ok())
        emit message(count == 1 ? tr("Updated the size of 1 placed item.") : tr("Updated the size of %1 placed items.").arg(count));
}

}
