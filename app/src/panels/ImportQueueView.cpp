#include "ImportQueueView.h"

#include "catalog/ImportQueue.h"
#include "materials/MaterialImportQueue.h"
#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/ProgressLine.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QUrl>
#include <QVBoxLayout>

namespace plynth::app {

// Shows the items of the asset import queue that have this origin.
ImportQueueView::ImportQueueView(ImportQueue& queue, QWidget* parent, const QString& origin) : QWidget(parent)
{
    rows_fn_ = [&queue, origin]() {
        std::vector<Row> rows;
        for (const QueueItem& item : queue.items()) {
            if (item.origin != origin)
                continue;
            Row row;
            row.id = item.id;
            row.title = item.title;
            row.stage = item.stage;
            row.percent = item.percent;
            row.stepIndex = item.stepIndex;
            row.stepCount = item.stepCount;
            row.waiting = item.state == QueueItem::State::Waiting;
            row.failed = item.state == QueueItem::State::Failed;
            row.plainTitle = item.kind == QueueItem::Kind::Refresh;
            row.message = item.message;
            row.workFolder = item.workFolder;
            row.canPick = item.pickable;
            row.canImportAnyway = item.missingImages && row.failed && (item.kind != QueueItem::Kind::Inbox || !item.movedTo.empty());
            rows.push_back(row);
        }
        return rows;
    };
    cancel_ = [&queue](int id) { queue.cancel(id); };
    importAnyway_ = [&queue](int id) { queue.importAnyway(id); };
    connect(&queue, &ImportQueue::itemsChanged, this, &ImportQueueView::rebuild);
    start();
}

// Shows the items of the material import queue that have this origin.
ImportQueueView::ImportQueueView(MaterialImportQueue& queue, QWidget* parent, const QString& origin) : QWidget(parent)
{
    rows_fn_ = [&queue, origin]() {
        std::vector<Row> rows;
        for (const MaterialQueueItem& item : queue.items()) {
            if (item.origin != origin)
                continue;
            Row row;
            row.id = item.id;
            row.title = item.title.isEmpty() ? QString::fromStdString(item.request.source.url) : item.title;
            row.stage = item.stage;
            row.percent = item.percent;
            row.stepIndex = item.stepIndex;
            row.stepCount = item.stepCount;
            row.waiting = item.state == MaterialQueueItem::State::Waiting;
            row.failed = item.state == MaterialQueueItem::State::Failed;
            row.message = item.message;
            row.workFolder = item.workFolder;
            row.canImportAnyway = item.missingImages && row.failed;
            rows.push_back(row);
        }
        return rows;
    };
    cancel_ = [&queue](int id) { queue.cancel(id); };
    importAnyway_ = [&queue](int id) { queue.importAnyway(id); };
    connect(&queue, &MaterialImportQueue::itemsChanged, this, &ImportQueueView::rebuild);
    start();
}

// Builds an empty list that shows itself when the queue has items.
void ImportQueueView::start()
{
    rows_ = new QVBoxLayout(this);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(Theme::instance().gapTight());
    rebuild();
}

// Builds the card of one item: its name over the progress line, or over the reason and the buttons when it failed.
QFrame* ImportQueueView::buildRow(const Row& item, Shown& shown)
{
    const Theme& t = Theme::instance();
    auto* row = new QFrame(this);
    Theme::setRole(row, Role::Card);
    auto* box = new QVBoxLayout(row);
    box->setContentsMargins(t.gap(), t.gapTight(), t.gap(), t.gapTight());
    box->setSpacing(t.unit());

    auto* top = new QHBoxLayout();
    top->setSpacing(t.gapTight());
    auto* name = new ElideLabel(item.title, row);
    t.setText(name, item.plainTitle ? TextRole::Label : TextRole::Mono);
    name->setToolTip(plainToolTip(item.title));
    top->addWidget(name, 1);
    if (item.failed) {
        auto* state = new QLabel(row);
        state->setTextFormat(Qt::PlainText);
        state->setText(item.stage);
        t.setText(state, TextRole::Label);
        Theme::setTone(state, Tone::Danger);
        state->setToolTip(tr("This import did not finish"));
        top->addWidget(state);
    }
    box->addLayout(top);

    const int id = item.id;
    if (!item.failed) {
        shown.line = new ProgressLine(row);
        shown.line->setCancel([this, id]() { cancel_(id); });
        box->addWidget(shown.line);
        return row;
    }

    // The work folder path is long and the Show log button opens it, so the row keeps it on one mono line.
    QString why = item.message;
    const QString folder = QDir::toNativeSeparators(item.workFolder);
    if (!folder.isEmpty()) {
        why.replace(folder, QString());
        why.replace(QDir::fromNativeSeparators(item.workFolder), QString());
    }
    auto* reason = new QLabel(row);
    reason->setTextFormat(Qt::PlainText);
    reason->setText(why.trimmed());
    reason->setWordWrap(true);
    t.setText(reason, TextRole::Body);
    Theme::setTone(reason, Tone::Danger);
    reason->setToolTip(tr("Why the import failed"));
    box->addWidget(reason);
    if (!folder.isEmpty()) {
        auto* path = new ElideLabel(folder, row);
        t.setText(path, TextRole::Mono);
        Theme::setRole(path, Role::Hint);
        path->setToolTip(plainToolTip(folder));
        box->addWidget(path);
    }

    // The way to try again sits bottom right, with Dismiss and Show log to its left.
    auto* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, t.unit(), 0, 0);
    buttons->setSpacing(t.gapTight());
    buttons->addStretch(1);
    if (!item.workFolder.isEmpty()) {
        auto* log = new QPushButton(tr("Show log"), row);
        Theme::setRole(log, Role::Ghost);
        log->setToolTip(tr("Open the Blender log of this import"));
        const QString workFolder = item.workFolder;
        connect(log, &QPushButton::clicked, this, [workFolder]() {
            const QString file = QDir(workFolder).filePath(QStringLiteral("blender.log"));
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo::exists(file) ? file : workFolder));
        });
        buttons->addWidget(log);
    }
    auto* dismiss = new QPushButton(tr("Dismiss"), row);
    Theme::setRole(dismiss, Role::Ghost);
    dismiss->setToolTip(tr("Remove this line from the list"));
    connect(dismiss, &QPushButton::clicked, this, [this, id]() { cancel_(id); });
    buttons->addWidget(dismiss);
    if (item.canPick) {
        auto* pick = new QPushButton(tr("Pick the model..."), row);
        Theme::setRole(pick, Role::Secondary);
        pick->setToolTip(tr("Choose which model of the file to import"));
        connect(pick, &QPushButton::clicked, this, [this, id]() { emit pickModelRequested(id); });
        buttons->addWidget(pick);
    }
    if (item.canImportAnyway) {
        auto* anyway = new QPushButton(tr("Import anyway"), row);
        Theme::setRole(anyway, Role::Secondary);
        anyway->setToolTip(tr("Import again with a neutral colour for the missing images"));
        connect(anyway, &QPushButton::clicked, this, [this, id]() { importAnyway_(id); });
        buttons->addWidget(anyway);
    }
    box->addLayout(buttons);
    return row;
}

// Brings the cards in step with the queue. A card whose item only moved on keeps its place and its clock and
// gets the new step; a card is made again only when its item failed or changed what it offers.
void ImportQueueView::rebuild()
{
    const std::vector<Row> items = rows_fn_();
    QSet<int> present;
    int place = 0;
    for (const Row& item : items) {
        present.insert(item.id);
        const QString shape = item.failed
                                  ? QStringLiteral("failed|%1|%2|%3|%4|%5|%6")
                                        .arg(item.title, item.stage, item.message, item.workFolder)
                                        .arg(int(item.canPick))
                                        .arg(int(item.canImportAnyway))
                                  : QStringLiteral("running|%1|%2").arg(item.title).arg(int(item.plainTitle));
        Shown& shown = shown_[item.id];
        if (shown.frame == nullptr || shown.shape != shape) {
            if (shown.frame != nullptr) {
                rows_->removeWidget(shown.frame);
                shown.frame->hide();
                shown.frame->deleteLater();
            }
            shown = Shown{};
            shown.shape = shape;
            shown.frame = buildRow(item, shown);
        }
        if (rows_->indexOf(shown.frame) != place) {
            rows_->removeWidget(shown.frame);
            rows_->insertWidget(place, shown.frame);
        }
        ++place;
        if (shown.line != nullptr) {
            // The clock counts the time the import itself has run, not the time it waited in the queue.
            if (!item.waiting && !shown.clockRuns) {
                shown.line->start();
                shown.clockRuns = true;
            }
            shown.line->setStep(item.stage, item.stepIndex, item.stepCount, item.percent);
        }
    }
    for (auto it = shown_.begin(); it != shown_.end();) {
        if (present.contains(it.key())) {
            ++it;
            continue;
        }
        rows_->removeWidget(it->frame);
        it->frame->hide();
        it->frame->deleteLater();
        it = shown_.erase(it);
    }
    setVisible(!items.empty());
    // The parent lays out again at once, so a picture taken right after the last row left shows no gap.
    if (parentWidget() != nullptr && parentWidget()->layout() != nullptr)
        parentWidget()->layout()->activate();
}

}
