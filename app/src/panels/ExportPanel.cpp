#include "ExportPanel.h"

#include "building/ProblemMark.h"
#include "links/UnrealLinkSection.h"
#include "panels/ExportBudgetGroup.h"
#include "panels/ExportGroupsList.h"
#include "panels/ExportSlotsList.h"
#include "panels/QualityCheckGroup.h"
#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/QualityTargets.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileSystemWatcher>
#include <QGridLayout>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QTimer>
#include <QHeaderView>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

constexpr int kRefreshMs = 250;
constexpr int kLockCheckMs = 1000;

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A path in the form the owner sees in Explorer.
QString nativePath(const std::filesystem::path& path)
{
    return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

// Draws the mark of a check: a blue tick in a circle for pass, an amber outline triangle for a warning or a check
// that broke, a filled amber triangle for a fail and a grey dash in a circle for a check that did not run.
void paintQualityMark(QPainter& p, const QRectF& box, plynth::QualityStatus status)
{
    const Theme& t = Theme::instance();
    if (status == plynth::QualityStatus::Warning || status == plynth::QualityStatus::Fail ||
        status == plynth::QualityStatus::Error) {
        paintProblemMark(p, box, status == plynth::QualityStatus::Fail, t.signalAmber(), t.markStroke());
        return;
    }
    const bool pass = status == plynth::QualityStatus::Pass;
    const QColor color = pass ? t.signalBlue() : t.muted();
    const double w = t.markStroke();
    const QRectF r = box.adjusted(w, w, -w, -w);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, w,Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(pass ? QBrush(color) : QBrush(Qt::NoBrush));
    p.drawEllipse(r);
    p.setPen(QPen(pass ? t.onAccent() : color, w,Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (pass) {
        p.drawPolyline(QPolygonF() << QPointF(r.left() + r.width() * 0.27, r.top() + r.height() * 0.52)
                                   << QPointF(r.left() + r.width() * 0.44, r.top() + r.height() * 0.69)
                                   << QPointF(r.left() + r.width() * 0.74, r.top() + r.height() * 0.33));
    } else {
        p.drawLine(QPointF(r.left() + r.width() * 0.3, r.center().y()), QPointF(r.right() - r.width() * 0.3, r.center().y()));
    }
    p.restore();
}

// One thing a check found. A click on one that names a plan id selects it on the plan.
class FindingRow : public QWidget {
public:
    FindingRow(const plynth::QualityFinding& finding, QWidget* parent) : QWidget(parent), planId_(fromCore(finding.planId))
    {
        const Theme& t = Theme::instance();
        const bool clickable = !planId_.isEmpty();
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        setToolTip(clickable ? tr("Show this on the plan: select it and centre the plan on it")
                             : tr("This finding has no object on the plan"));
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(t.unit() * 2 + t.qualityMark() + t.unit() * 2, t.unit() / 2, t.unit() * 2, t.unit() / 2);
        row->setSpacing(t.unit() * 2);
        auto* text = new QLabel(this);
        text->setTextFormat(Qt::PlainText);
        text->setText(fromCore(finding.message));
        text->setWordWrap(true);
        text->setFont(t.uiFont(t.sizeSmall()));
        text->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(text, 1);
        const QString name = clickable ? planId_ : fromCore(finding.object);
        if (!name.isEmpty()) {
            auto* id = new QLabel(this);
            id->setTextFormat(Qt::PlainText);
            id->setText(name);
            id->setFont(t.monoFont(t.sizeSmall()));
            id->setStyleSheet(QStringLiteral("color: %1;").arg(clickable ? t.signalAmber().name() : t.muted().name()));
            id->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(id, 0, Qt::AlignTop);
        }
    }

    // Reports the click to the panel.
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && !planId_.isEmpty() && onClick)
            onClick(planId_);
    }

    std::function<void(const QString&)> onClick;

private:
    QString planId_;
};

// One check: the mark, the name and the message. A click opens or closes its findings.
class CheckRow : public QWidget {
public:
    CheckRow(const plynth::QualityCheckResult& check, bool open, QWidget* parent) : QWidget(parent), status_(check.status)
    {
        const Theme& t = Theme::instance();
        auto* column = new QVBoxLayout(this);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        header_ = new QWidget(this);
        const bool hasFindings = !check.findings.empty();
        header_->setCursor(hasFindings ? Qt::PointingHandCursor : Qt::ArrowCursor);
        header_->setToolTip(hasFindings ? tr("Show or hide what this check found") : plainToolTip(fromCore(check.message)));
        auto* row = new QHBoxLayout(header_);
        row->setContentsMargins(t.unit() * 2 + t.qualityMark() + t.unit() * 2, t.unit(), t.unit() * 2, t.unit());
        row->setSpacing(t.unit() * 2);
        auto* texts = new QVBoxLayout();
        texts->setSpacing(0);
        auto* name = new QLabel(header_);
        name->setTextFormat(Qt::PlainText);
        name->setText(fromCore(check.name));
        name->setFont(t.uiFont(t.sizeNormal(), QFont::DemiBold));
        name->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* message = new QLabel(header_);
        message->setTextFormat(Qt::PlainText);
        message->setText(fromCore(check.message));
        message->setWordWrap(true);
        message->setFont(t.uiFont(t.sizeSmall()));
        message->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        message->setAttribute(Qt::WA_TransparentForMouseEvents);
        texts->addWidget(name);
        texts->addWidget(message);
        row->addLayout(texts, 1);
        if (check.status == plynth::QualityStatus::Fail) {
            auto* failed = new QLabel(tr("Failed"), header_);
            failed->setFont(t.uiFont(t.sizeSmall(), QFont::Bold));
            failed->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
            failed->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(failed, 0, Qt::AlignTop);
        } else if (check.status == plynth::QualityStatus::Error) {
            // A check that broke is named, but it does not block the export (issue 186).
            auto* broke = new QLabel(tr("Error"), header_);
            broke->setFont(t.uiFont(t.sizeSmall(), QFont::Bold));
            broke->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
            broke->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(broke, 0, Qt::AlignTop);
            if (!hasFindings)
                header_->setToolTip(plainToolTip(tr("This check could not finish, so it does not block the export. %1")
                                                     .arg(fromCore(check.message))));
        }
        if (hasFindings) {
            count_ = new QLabel(header_);
            count_->setFont(t.monoFont(t.sizeSmall()));
            count_->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
            count_->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(count_, 0, Qt::AlignTop);
        }
        column->addWidget(header_);

        findings_ = new QWidget(this);
        auto* list = new QVBoxLayout(findings_);
        list->setContentsMargins(0, 0, 0, t.unit());
        list->setSpacing(0);
        for (const plynth::QualityFinding& finding : check.findings) {
            auto* item = new FindingRow(finding, findings_);
            item->onClick = [this](const QString& id) {
                if (onFinding)
                    onFinding(id);
            };
            list->addWidget(item);
        }
        column->addWidget(findings_);
        findingCount_ = static_cast<int>(check.findings.size());
        setOpen(open && hasFindings);
        header_->installEventFilter(this);
    }

    std::function<void(const QString&)> onFinding;
    std::function<void(bool)> onToggled;

protected:
    // Draws the mark at the left, in the top line of the row.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        const int side = t.qualityMark();
        paintQualityMark(p, QRectF(t.unit() * 2, t.unit() + 1, side, side), status_);
    }

    // Turns a click on the header into opening or closing the findings.
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == header_ && event->type() == QEvent::MouseButtonRelease && findingCount_ > 0 &&
            static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            setOpen(!open_);
            if (onToggled)
                onToggled(open_);
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    // Shows or hides the findings and the count beside the message.
    void setOpen(bool open)
    {
        open_ = open;
        findings_->setVisible(open);
        if (count_ != nullptr)
            count_->setText(open ? tr("%1  -").arg(findingCount_) : tr("%1  +").arg(findingCount_));
    }

    plynth::QualityStatus status_;
    QWidget* header_ = nullptr;
    QWidget* findings_ = nullptr;
    QLabel* count_ = nullptr;
    int findingCount_ = 0;
    bool open_ = false;
};

}

// Builds the scrolling body.
ExportPanel::ExportPanel(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"));
    body_ = new QWidget();
    column_ = new QVBoxLayout(body_);
    column_->setContentsMargins(t.unit() * 4, t.unit() * 3, t.unit() * 4, t.unit() * 4);
    column_->setSpacing(t.unit() * 2);
    scroll->setWidget(body_);
    outer->addWidget(scroll, 1);

    budgetGroup_ = new ExportBudgetGroup(body_);
    budgetGroup_->hide();
    connect(budgetGroup_, &ExportBudgetGroup::budgetEdited, this, &ExportPanel::budgetEdited);
    connect(budgetGroup_, &ExportBudgetGroup::qualityTargetPicked, this, &ExportPanel::qualityTargetPicked);
    budgetList_ = new ExportBudgetList(body_);
    budgetList_->hide();
    qualityCheck_ = new QualityCheckGroup(body_);
    qualityCheck_->hide();

    groups_ = new ExportGroupsList(guard_);
    groupsTree_ = groups_->findChild<QTreeWidget*>();
    groups_->hide();
    connect(groups_, &ExportGroupsList::editTried, this, &ExportPanel::afterWrite);
    if (groupsTree_ != nullptr) {
        groupsTree_->setTextElideMode(Qt::ElideMiddle);
        groupsTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        groupsTree_->header()->setSectionResizeMode(1, QHeaderView::Interactive);
        groupsTree_->viewport()->installEventFilter(this);
        connect(groupsTree_, &QTreeWidget::itemExpanded, this, [this]() { fitGroupsTree(); });
        connect(groupsTree_, &QTreeWidget::itemCollapsed, this, [this]() { fitGroupsTree(); });
    }
    unreal_ = new UnrealLinkSection(guard_);
    unreal_->hide();
    connect(unreal_, &UnrealLinkSection::changed, this, &ExportPanel::afterWrite);
    connect(unreal_, &UnrealLinkSection::message, this, &ExportPanel::linkMessage);
    connect(groups_, &ExportGroupsList::editorClosed, this, [this]() {
        if (refreshDue_ && !groups_->editing())
            askForReview();
    });
    watcher_ = new QFileSystemWatcher(this);
    watchTimer_ = new QTimer(this);
    watchTimer_->setSingleShot(true);
    watchTimer_->setInterval(kRefreshMs);
    // While an export or a build runs, Blender writes into the project folder many times. Those events wait until
    // the work ends, when the window refreshes the panel anyway (issue 180).
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this]() {
        if (running_) {
            missedFolderEvent_ = true;
            return;
        }
        lookAgain();
        watchTimer_->start();
    });
    connect(watchTimer_, &QTimer::timeout, this, &ExportPanel::refreshRequested);
    // A session that expires changes no file, so a lock cannot wait for a folder event.
    lockTimer_ = new QTimer(this);
    lockTimer_->setInterval(kLockCheckMs);
    connect(lockTimer_, &QTimer::timeout, this, &ExportPanel::lookAgain);
    setReport(nullptr, ExportPanelState());
}

// Keeps the file column to a share of the tree's width, so names and files both stay readable.
bool ExportPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (groupsTree_ != nullptr && watched == groupsTree_->viewport() && event->type() == QEvent::Resize)
        fitGroupsColumns();
    return QWidget::eventFilter(watched, event);
}

// Sets the width of the file column.
void ExportPanel::fitGroupsColumns()
{
    const int width = groupsTree_->viewport()->width();
    if (width > 0)
        groupsTree_->header()->resizeSection(1, width * 45 / 100);
}

// Frees the list and the Unreal Engine section, which are not always in the layout.
ExportPanel::~ExportPanel()
{
    delete unreal_;
    delete groups_;
}

// Asks for a new review after the current event, once however often it is called.
void ExportPanel::askForReview()
{
    if (refreshAsked_)
        return;
    refreshAsked_ = true;
    QTimer::singleShot(0, this, [this]() {
        refreshAsked_ = false;
        emit refreshRequested();
    });
}

// Follows a write, saved or refused, after the current event. Without a project there is nothing to review, and a
// new review would wipe the sentence that says so.
void ExportPanel::afterWrite()
{
    if (projectFolder_.empty())
        QTimer::singleShot(0, this, &ExportPanel::updateLock);
    else
        askForReview();
}

// Lets the guard look at the files again. When something locked or changed, it greys at once and a new review follows.
void ExportPanel::lookAgain()
{
    if (!guard_.folderChanged(plynth::sessionNow()))
        return;
    updateLock();
    askForReview();
}

// Makes every edit control and the reason beside it follow the guard, and keeps looking while something is locked.
void ExportPanel::updateLock()
{
    groups_->updateLock(stale_);
    const plynth::ExportEditDecision lock = guard_.state();
    const bool open = lock == plynth::ExportEditDecision::Allowed;
    const bool usable = !stale_ && !projectFolder_.empty();
    if (licensesBox_)
        licensesBox_->setEnabled(usable && lock != plynth::ExportEditDecision::Locked);
    if (repairButton_)
        repairButton_->setEnabled(usable && open);
    unreal_->setLocked(!usable || lock == plynth::ExportEditDecision::Locked);
    if (lockLine_) {
        const QString reason = fromCore(guard_.message());
        lockLine_->setText(reason);
        lockLine_->setVisible(!reason.isEmpty());
    }
    if (open || projectFolder_.empty())
        lockTimer_->stop();
    else if (!lockTimer_->isActive())
        lockTimer_->start();
}

// Adds the line that says why editing is locked where the list, which has its own, is not shown.
void ExportPanel::addLockLine()
{
    const Theme& t = Theme::instance();
    lockLine_ = new QLabel(body_);
    lockLine_->setWordWrap(true);
    lockLine_->setFont(t.uiFont(t.sizeSmall()));
    lockLine_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    lockLine_->setToolTip(tr("Why editing is locked, or why the last edit was not saved"));
    column_->addWidget(lockLine_);
    lockLine_->hide();
}

// Asks for a fresh review each time the window is shown, and starts looking for the Unreal editor.
void ExportPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    unreal_->setWatching(true);
    askForReview();
}

// Stops looking for the Unreal editor while the window is hidden.
void ExportPanel::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    unreal_->setWatching(false);
}

// Hands the modular kit switch of the Unreal Engine link to the guard.
void ExportPanel::setKitEnabled(bool enabled)
{
    unreal_->setKitEnabled(enabled);
}

// Hands the gameplay data switch of the Unreal Engine link to the guard.
void ExportPanel::setGameplayEnabled(bool enabled)
{
    unreal_->setGameplayEnabled(enabled);
}

// Passes the window's project and settings on to the Unreal Engine section.
void ExportPanel::setLinkContext(LinkContextSource source)
{
    unreal_->setContextSource(std::move(source));
}

// Lets the Unreal Engine section update the linked project after a good build.
void ExportPanel::syncLinksAfterBuild()
{
    unreal_->syncAfterBuild();
}

// Says whether the Unreal Engine section has its first answer, for screenshots.
bool ExportPanel::linkPictureReady() const
{
    return unreal_->pictureReady();
}

// For checks only: keeps every group open.
void ExportPanel::setGroupsExpanded(bool expanded)
{
    groupsExpanded_ = expanded;
    groupsExpandedDone_ = false;
    groups_->setAllExpanded(expanded);
    fitGroupsTree();
}

// Gives the groups tree the height of its visible rows, so the window scrolls instead of the tree.
void ExportPanel::fitGroupsTree()
{
    if (groupsTree_ == nullptr)
        return;
    int rows = 0;
    for (QTreeWidgetItemIterator it(groupsTree_); *it; ++it) {
        bool shown = true;
        for (QTreeWidgetItem* up = (*it)->parent(); up != nullptr; up = up->parent())
            shown = shown && up->isExpanded();
        if (shown)
            ++rows;
    }
    const int hint = groupsTree_->topLevelItemCount() > 0 ? groupsTree_->sizeHintForRow(0) : 0;
    const int rowHeight = hint > 0 ? hint : groupsTree_->fontMetrics().height() + 6;
    groupsTree_->setFixedHeight(rows * rowHeight + groupsTree_->frameWidth() * 2 + 2);
}

// Watches the project folder, so a change to export-options.json made elsewhere refreshes the list.
void ExportPanel::watchFolder(const std::filesystem::path& folder)
{
    if (folder == watched_)
        return;
    if (!watcher_->directories().isEmpty())
        watcher_->removePaths(watcher_->directories());
    watched_ = folder;
    if (!folder.empty())
        watcher_->addPath(nativePath(folder));
}

// Hands the license report switch to the guard and asks for a new review.
void ExportPanel::setLicensesEnabled(bool enabled)
{
    const plynth::ExportEditResult result = guard_.setLicenses(plynth::sessionNow(), enabled);
    // A refusal is in the guard's message. Only a write that was allowed and failed needs a line of its own.
    const bool failed = result.decision == plynth::ExportEditDecision::Allowed && !result.status.ok();
    licensesError_ = failed ? fromCore(result.status.message) : QString();
    // The new review puts the box back to what is saved. It comes after this click, which the box is part of.
    afterWrite();
}

// Adds the checkbox that switches the license report on, with the file it writes in mono below it.
void ExportPanel::addLicensesSwitch(const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(tr("Also write the license report"), body_);
    licensesBox_ = box;
    box->setFont(t.uiFont(t.sizeNormal()));
    box->setChecked(state.licensesEnabled);
    box->setToolTip(tr("Also write a list of every asset and material the last build used, with its source, author "
                       "and license. It is not legal advice."));
    connect(box, &QCheckBox::clicked, this, [this](bool on) { setLicensesEnabled(on); });
    column_->addWidget(box);
    if (!state.licensesFile.isEmpty()) {
        auto* file = new QLabel(state.licensesFile, body_);
        file->setWordWrap(true);
        file->setFont(t.monoFont(t.sizeSmall()));
        file->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        file->setToolTip(tr("The license report the next export writes, beside a plain text copy"));
        file->setEnabled(state.licensesEnabled);
        column_->addWidget(file);
    }
    if (!licensesError_.isEmpty()) {
        auto* error = new QLabel(licensesError_, body_);
        error->setWordWrap(true);
        error->setFont(t.uiFont(t.sizeSmall()));
        error->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
        error->setToolTip(tr("Why the license report switch was not saved"));
        column_->addWidget(error);
    }
}

// Ticks or clears the pack box for the next export.
void ExportPanel::setPackOrm(bool on)
{
    packOrm_ = on;
    if (packOrmBox_ && packOrmBox_->isEnabled())
        packOrmBox_->setChecked(on);
}

// Adds the box that packs each material's occlusion, roughness and metallic maps into one image for the next
// export. When the project's quality target packs them it shows ticked and cannot be cleared.
void ExportPanel::addPackOrmSwitch(const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(tr("Pack occlusion, roughness and metallic into one image"), body_);
    packOrmBox_ = box;
    box->setFont(t.uiFont(t.sizeNormal()));
    const plynth::QualityTarget* target =
        state.project != nullptr ? plynth::findQualityTarget(state.project->settings.qualityTarget) : nullptr;
    const bool byTarget = target != nullptr && target->packOrm;
    box->setChecked(byTarget || packOrm_);
    box->setEnabled(!byTarget);
    box->setToolTip(byTarget ? tr("The quality target %1 packs them in every export").arg(fromCore(target->name))
                             : tr("For the next export: each material's occlusion, roughness and metallic maps become "
                                  "one ORM picture, red, green and blue, without loss. Engines read one picture instead "
                                  "of three"));
    connect(box, &QCheckBox::clicked, this, [this](bool on) { packOrm_ = on; });
    column_->addWidget(box);
}

// Adds what the last export wrote as a license report, with its warnings in amber.
void ExportPanel::addLicensesReport(const plynth::ExportReport& report)
{
    const plynth::ExportLicenseReport& licenses = report.licenses;
    if (!licenses.enabled)
        return;
    QWidget* section = addSection(tr("License report"));
    if (!licenses.written) {
        addRow(section, tr("Not written"), fromCore(licenses.reason), false);
        return;
    }
    addRow(section, tr("File"), nativePath(licenses.jsonFile), true);
    addRow(section, tr("Text"), nativePath(licenses.textFile), true);
    addRow(section, tr("Items"), QLocale().toString(licenses.items), true);
    if (licenses.warnings > 0) {
        const Theme& t = Theme::instance();
        auto* warn = new QLabel(tr("Warnings: %1. They are listed in the report.").arg(licenses.warnings), body_);
        warn->setWordWrap(true);
        warn->setFont(t.uiFont(t.sizeSmall()));
        warn->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
        warn->setToolTip(tr("Items with an unknown license, a missing author or other notes"));
        column_->addWidget(warn);
    }
}

// Adds what the last export wrote as gameplay data: the file and the counts. A plain export has none, so this
// shows only for a report written before the plain export.
void ExportPanel::addGameplayReport(const plynth::ExportReport& report)
{
    const plynth::ExportGameplayReport& gameplay = report.gameplay;
    if (gameplay.file.empty())
        return;
    QWidget* section = addSection(tr("Gameplay data"));
    addRow(section, tr("File"), nativePath(gameplay.file), true);
    addRow(section, tr("Rooms"), QLocale().toString(gameplay.rooms), true);
    addRow(section, tr("Doors"), QLocale().toString(gameplay.doors), true);
    addRow(section, tr("Lights"), QLocale().toString(gameplay.lights), true);
}

// Adds the material slots the last export made, so each can be found in the engine's Details panel.
void ExportPanel::addSlotsReport(const plynth::ExportReport& report, const ExportPanelState& state)
{
    if (report.partSlots.empty())
        return;
    const Theme& t = Theme::instance();
    addSection(tr("Material slots"));
    auto* hint = new QLabel(tr("Each slot is one surface. Find its name in the engine's Details panel, under "
                               "Materials, and put your own material on it."),
                            body_);
    hint->setWordWrap(true);
    hint->setFont(t.uiFont(t.sizeSmall()));
    hint->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    hint->setToolTip(tr("What the slot names are for"));
    column_->addWidget(hint);
    auto* list = new ExportSlotsList(body_);
    list->setSlots(report.partSlots, state.slotLabels);
    column_->addWidget(list);
}

// Adds the Game budget group with the project's numbers.
void ExportPanel::addBudgetGroup(const ExportPanelState& state)
{
    const plynth::Project noProject;
    const plynth::ProjectSettings& settings = (state.project != nullptr ? *state.project : noProject).settings;
    budgetGroup_->setBudget(settings.budget, settings.qualityTarget, state.project != nullptr && !state.readOnly);
    column_->addWidget(budgetGroup_);
    budgetGroup_->show();
}

// Adds what the last export did with the kit: its files and counts, or why it was left out. A plain export has no
// kit, so this shows only for a report written before the plain export.
void ExportPanel::addKitReport(const plynth::ExportReport& report)
{
    const Theme& t = Theme::instance();
    const plynth::ExportKitReport& kit = report.kit;
    if (!kit.asked || (!kit.written && kit.skipped.empty()))
        return;
    QWidget* section = addSection(tr("Modular kit"));
    if (kit.written) {
        addRow(section, tr("Kit"), nativePath(kit.file), true);
        addRow(section, tr("Layout"), nativePath(kit.layoutFile), true);
        addRow(section, tr("Pieces"), QLocale().toString(kit.pieces), true);
        addRow(section, tr("Placements"), QLocale().toString(kit.placements), true);
    } else if (!kit.skipped.empty()) {
        auto* line = new QLabel(fromCore(kit.skipped), body_);
        line->setWordWrap(true);
        line->setFont(t.uiFont(t.sizeNormal()));
        line->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
        line->setToolTip(tr("Why the kit was left out of the last export"));
        column_->addWidget(line);
    }
}

// Repairs the unreadable options file after asking: a copy is kept, the group edits go and the other switches stay
// when they can be read. The CLI does the same.
void ExportPanel::resetOptions()
{
    const plynth::ExportEditTicket ticket = guard_.ticket();
    if (!guard_.holds(ticket)) {
        askForReview();
        return;
    }
    const auto answer = QMessageBox::question(
        this, tr("Reset groups"),
        tr("The export options file cannot be read. Keep a copy of it as export-options.json.bad and go back to the "
           "automatic groups? The other export switches stay as they were if they can be read."),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes)
        return;
    guard_.repair(ticket, plynth::sessionNow());
    afterWrite();
}

// Shows why the options file cannot be read, with a button that throws it away.
void ExportPanel::addOptionsProblem(const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    if (state.notice != state.optionsProblem) {
        auto* line = new QLabel(state.optionsProblem, body_);
        line->setWordWrap(true);
        line->setFont(t.uiFont(t.sizeNormal()));
        line->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
        line->setToolTip(tr("Why the groups cannot be shown"));
        column_->addWidget(line);
    }
    addLockLine();
    if (!state.optionsRepairable)
        return;
    auto* row = new QWidget(body_);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    QPushButton* reset = addButton(row, tr("Reset groups"),
                                   tr("Keep a copy of the unreadable export options file and go back to the automatic groups"),
                                   false);
    repairButton_ = reset;
    layout->addStretch(1);
    // Queued, because a refresh can delete the button while the question is open.
    connect(reset, &QPushButton::clicked, this, &ExportPanel::resetOptions, Qt::QueuedConnection);
    column_->addWidget(row);
}

// Adds the Groups section for a grouped project, or the one line for a single project.
void ExportPanel::addGroups(const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* heading = new QLabel(tr("Groups"), body_);
    heading->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    heading->setStyleSheet(QStringLiteral("color: %1; padding-top: %2px;").arg(t.muted().name()).arg(t.unit() * 2));
    heading->setToolTip(tr("The files an export writes"));
    column_->addWidget(heading);
    if (!state.optionsProblem.isEmpty()) {
        addOptionsProblem(state);
        return;
    }
    if (!state.grouped) {
        auto* line = new QLabel(tr("Single FBX: one file. Switch to grouped in Properties > Project."), body_);
        line->setWordWrap(true);
        line->setFont(t.uiFont(t.sizeNormal()));
        line->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        line->setToolTip(tr("This project exports one FBX. Choose Grouped FBX under Export mode in Properties > Project"));
        column_->addWidget(line);
        addLockLine();
        return;
    }
    review_ = state.review != nullptr ? *state.review : plynth::ExportGroupReview();
    if (!state.built)
        review_.groups.clear();
    // The labels come from the plan the groups were made from, which review_ keeps as long as the list needs it.
    groups_->setReview(state.projectFolder, review_, &review_.plan);
    if (groupsExpanded_ && !groupsExpandedDone_ && !review_.groups.empty()) {
        groups_->setAllExpanded(true);
        groupsExpandedDone_ = true;
    }
    column_->addWidget(groups_);
    groups_->show();
    fitGroupsTree();
}

// Starts a section with a title line and returns the widget to fill.
QWidget* ExportPanel::addSection(const QString& title)
{
    const Theme& t = Theme::instance();
    auto* heading = new QLabel(title, body_);
    heading->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    heading->setStyleSheet(QStringLiteral("color: %1; padding-top: %2px;").arg(t.muted().name()).arg(t.unit() * 2));
    column_->addWidget(heading);
    auto* host = new QWidget(body_);
    auto* grid = new QGridLayout(host);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(t.unit() * 3);
    grid->setVerticalSpacing(t.unit());
    grid->setColumnStretch(1, 1);
    column_->addWidget(host);
    return host;
}

// Adds a name and a value in the next row of a section. Numbers and paths use the mono font.
void ExportPanel::addRow(QWidget* host, const QString& name, const QString& value, bool mono)
{
    const Theme& t = Theme::instance();
    auto* grid = static_cast<QGridLayout*>(host->layout());
    const int row = grid->rowCount();
    auto* label = new QLabel(name, host);
    label->setFont(t.uiFont(t.sizeNormal()));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    auto* shown = new ElideLabel(value, host);
    shown->setFont(mono ? t.monoFont(t.sizeNormal()) : t.uiFont(t.sizeNormal()));
    shown->setToolTip(plainToolTip(value));
    grid->addWidget(label, row, 0);
    grid->addWidget(shown, row, 1);
}

// Adds a button to a row. The primary one is filled with Signal blue.
QPushButton* ExportPanel::addButton(QWidget* row, const QString& text, const QString& tip, bool primary)
{
    const Theme& t = Theme::instance();
    auto* button = new QPushButton(text, row);
    button->setToolTip(tip);
    if (primary) {
        button->setFont(t.uiFont(t.sizeNormal(), QFont::DemiBold));
        button->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1; "
                                             "border-radius: %3px; padding: %4px %5px; }"
                                             "QPushButton:disabled { background: %6; color: %7; border-color: %8; }")
                                  .arg(t.signalBlue().name(), t.onAccent().name())
                                  .arg(t.radius())
                                  .arg(t.unit())
                                  .arg(t.unit() * 5)
                                  .arg(t.raised().name(), t.muted().name(), t.divider().name()));
    }
    row->layout()->addWidget(button);
    return button;
}

// Adds the quality list: one row per check.
void ExportPanel::addChecks(const plynth::ExportReport& report)
{
    const Theme& t = Theme::instance();
    auto* heading = new QLabel(tr("Quality checks"), body_);
    heading->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    heading->setStyleSheet(QStringLiteral("color: %1; padding-top: %2px;").arg(t.muted().name()).arg(t.unit() * 2));
    column_->addWidget(heading);
    if (report.checks.empty()) {
        auto* none = new QLabel(tr("No checks ran."), body_);
        none->setFont(t.uiFont(t.sizeNormal()));
        none->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        column_->addWidget(none);
        return;
    }
    // Failed checks come first, then checks that broke, then warnings, so what needs attention is at the top.
    std::vector<const plynth::QualityCheckResult*> ordered;
    for (const plynth::QualityCheckResult& check : report.checks)
        ordered.push_back(&check);
    auto rank = [](plynth::QualityStatus status) {
        return status == plynth::QualityStatus::Fail      ? 0
               : status == plynth::QualityStatus::Error   ? 1
               : status == plynth::QualityStatus::Warning ? 2
                                                          : 3;
    };
    std::stable_sort(ordered.begin(), ordered.end(),
                     [&rank](const auto* a, const auto* b) { return rank(a->status) < rank(b->status); });
    for (const plynth::QualityCheckResult* shown : ordered) {
        const plynth::QualityCheckResult& check = *shown;
        const QString id = fromCore(check.id);
        const bool open = expanded_.value(id, check.status == plynth::QualityStatus::Fail);
        auto* row = new CheckRow(check, open, body_);
        row->onFinding = [this](const QString& planId) { emit findingActivated(planId); };
        row->onToggled = [this, id](bool now) { expanded_.insert(id, now); };
        column_->addWidget(row);
    }
}

// Rebuilds the body from a report and the state around it.
void ExportPanel::setReport(const plynth::ExportReport* report, const ExportPanelState& state)
{
    running_ = state.running;
    if (!running_ && missedFolderEvent_) {
        missedFolderEvent_ = false;
        lookAgain();
    }
    // The guard sees the review as core gave it, before any of it is hidden, cleared or left for later.
    const plynth::Project noProject;
    const plynth::ExportGroupReview noReview;
    stale_ = !guard_.show(state.projectFolder, state.project != nullptr ? *state.project : noProject,
                          state.review != nullptr ? *state.review : noReview, plynth::sessionNow());
    if (stale_) {
        // A refused show keeps guarding the project it had. When that is another project than the open one, the
        // guard is told there is none, so nothing that is still open can write into it.
        if (state.projectFolder != projectFolder_)
            guard_.show({}, noProject, noReview, plynth::sessionNow());
        updateLock();
        watchTimer_->start();
        return;
    }
    // A name whose ticket still holds is never torn down: the refresh waits for the editor to close.
    groups_->closeDeadEditor();
    if (groups_->editing()) {
        refreshDue_ = true;
        updateLock();
        return;
    }
    refreshDue_ = false;
    while (QLayoutItem* item = column_->takeAt(0)) {
        if (item->widget() == groups_)
            groups_->hide();
        else if (item->widget() == budgetGroup_ || item->widget() == budgetList_ || item->widget() == qualityCheck_)
            item->widget()->hide();
        else if (item->widget() != unreal_)
            delete item->widget();
        delete item;
    }
    watchFolder(state.projectFolder);
    if (projectFolder_ != state.projectFolder)
        licensesError_.clear();
    projectFolder_ = state.projectFolder;

    addPlainExport(report, state);
    addUnrealLink(state);
    column_->addStretch(1);
    column_->activate();
}

// Adds the Unreal Engine section below the plain export, with the project and the state of the window.
void ExportPanel::addUnrealLink(const ExportPanelState& state)
{
    UnrealSectionState link;
    link.projectFolder = state.projectFolder;
    if (state.project != nullptr)
        link.projectName = state.project->settings.name;
    link.projectGrouped = state.grouped;
    link.notice = state.notice;
    link.running = state.running;
    unreal_->setState(link);
    column_->addWidget(unreal_);
    unreal_->show();
    updateLock();
}

// Adds the title of the plain export and the line that says what it writes.
void ExportPanel::addIntro()
{
    const Theme& t = Theme::instance();
    auto* title = new QLabel(tr("Plain export for any tool"), body_);
    title->setFont(t.uiFont(t.sizeNormal(), QFont::DemiBold));
    title->setStyleSheet(QStringLiteral("color: %1;").arg(t.text().name()));
    title->setToolTip(tr("Export writes a plain file in the chosen format that any 3D tool or game engine can open"));
    column_->addWidget(title);
    auto* line = new QLabel(tr("The building with its materials in the file format chosen below. Plain names, no "
                               "collision meshes and no engine rules."),
                            body_);
    line->setWordWrap(true);
    line->setFont(t.uiFont(t.sizeSmall()));
    line->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    line->setToolTip(tr("What Export writes into the project's export folder"));
    column_->addWidget(line);
}

// Adds the plain export: its buttons, notices, groups, switches and the last export with its checks and files.
void ExportPanel::addPlainExport(const plynth::ExportReport* report, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    addIntro();

    auto* buttons = new QWidget(body_);
    auto* buttonRow = new QHBoxLayout(buttons);
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(t.unit() * 2);
    QPushButton* exportButton = addButton(buttons, tr("Export"),
                                          tr("Write the plain export and its textures into the export folder (Ctrl+E)"),
                                          true);
    QPushButton* checkButton = addButton(buttons, tr("Check"),
                                         tr("Run the quality checks and write nothing (Ctrl+Shift+E)"),
                                         false);
    buttonRow->addStretch(1);
    exportButton->setEnabled(state.canRun && !state.running);
    checkButton->setEnabled(state.canRun && !state.running);
    connect(exportButton, &QPushButton::clicked, this, &ExportPanel::exportRequested);
    connect(checkButton, &QPushButton::clicked, this, &ExportPanel::checkRequested);
    column_->addWidget(buttons);

    auto note = [&](const QString& text, const QColor& color) {
        auto* label = new QLabel(body_);
        label->setTextFormat(Qt::PlainText);
        label->setText(text);
        label->setWordWrap(true);
        label->setFont(t.uiFont(t.sizeNormal()));
        label->setStyleSheet(QStringLiteral("color: %1;").arg(color.name()));
        column_->addWidget(label);
    };
    if (!state.notice.isEmpty()) {
        note(state.notice, state.notice == state.optionsProblem ? t.signalAmber() : t.muted());
        if (state.offerBuild) {
            auto* row = new QWidget(body_);
            auto* layout = new QHBoxLayout(row);
            layout->setContentsMargins(0, 0, 0, 0);
            QPushButton* build = addButton(row, tr("Build"), tr("Build the building first (Ctrl+B)"),
                                           false);
            build->setEnabled(!state.running);
            layout->addStretch(1);
            connect(build, &QPushButton::clicked, this, &ExportPanel::buildRequested);
            column_->addWidget(row);
        }
    }
    if (!state.error.isEmpty())
        note(state.error, t.signalAmber());

    // The weight in one row near the top, so it shows without scrolling; the Weight section below has every count.
    if (report != nullptr && report->weight) {
        const plynth::ExportWeight& weight = *report->weight;
        const QLocale locale;
        const auto span = [](const QString& before, const QString& after) {
            return before == after ? after : tr("%1 to %2").arg(before, after);
        };
        auto* line = new QLabel(body_);
        line->setTextFormat(Qt::PlainText);
        line->setWordWrap(true);
        line->setFont(t.uiFont(t.sizeNormal()));
        line->setText(tr("Weight: draw calls %1, textures %2, memory %3")
                          .arg(span(locale.toString(weight.before.materialSlots), locale.toString(weight.after.materialSlots)),
                               span(locale.toString(weight.before.textures), locale.toString(weight.after.textures)),
                               span(locale.formattedDataSize(weight.before.textureMemory),
                                    locale.formattedDataSize(weight.after.textureMemory))));
        line->setToolTip(tr("What the last export costs an engine, before and after the cuts that change nothing you "
                            "see. The Weight section under Last export has every count"));
        column_->addWidget(line);
    }

    addGroups(state);
    addFormatRow(state);
    addLicensesSwitch(state);
    addPackOrmSwitch(state);
    addBudgetGroup(state);
    updateLock();

    if (report == nullptr) {
        if (state.notice.isEmpty() && state.error.isEmpty())
            note(tr("No export yet. Press Check to run the quality checks, or Export (Ctrl+E)."), t.muted());
        return;
    }

    const bool blocked = report->status.code == plynth::ErrorCode::QualityFailed || (!report->exported && report->failCount() > 0);
    if (blocked) {
        const int fails = report->failCount();
        note(fails == 1 ? tr("Export blocked: 1 check failed.") : tr("Export blocked: %1 checks failed.").arg(fails),
             t.signalAmber());
        auto* row = new QWidget(body_);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        QPushButton* anyway = addButton(row, tr("Export anyway..."),
                                        tr("Export with the failed checks left as they are. Asks first"),
                                        false);
        anyway->setEnabled(state.canRun && !state.running);
        layout->addStretch(1);
        connect(anyway, &QPushButton::clicked, this, &ExportPanel::exportAnywayRequested);
        column_->addWidget(row);
    } else if (!report->status.ok() && state.error.isEmpty()) {
        note(fromCore(report->status.message), t.signalAmber());
    }
    if (state.reportOutOfDate)
        note(tr("This export was made from an older build. Export again to bring the files up to date."), t.signalAmber());

    addChecks(*report);

    const QLocale locale;
    QWidget* summary = addSection(tr("Last export"));
    const QDateTime when = QDateTime::fromSecsSinceEpoch(report->startedAt.time_since_epoch().count()).toLocalTime();
    addRow(summary, tr("At"), when.toString(QStringLiteral("yyyy-MM-dd HH:mm")), true);
    addRow(summary, tr("Took"), tr("%1 s").arg(report->elapsedMs / 1000.0, 0, 'f', 1), true);
    addRow(summary, tr("Result"),
           report->exported ? (report->forced ? tr("Exported anyway") : tr("Exported"))
           : report->checkedOnly ? tr("Checked, nothing written")
                                 : tr("Blocked, nothing written"),
           false);
    if (report->forced && !report->overridden.empty()) {
        QStringList ids;
        for (const std::string& id : report->overridden)
            ids.append(fromCore(id));
        addRow(summary, tr("Went past"), ids.join(QStringLiteral(", ")), true);
    }
    if (!report->blenderVersion.empty())
        addRow(summary, tr("Blender"), fromCore(report->blenderVersion), true);
    if (report->objects > 0) {
        addRow(summary, tr("Objects"), locale.toString(report->objects), true);
        addRow(summary, tr("Triangles"), locale.toString(report->triangles), true);
        // The plain export writes no collision; a report from before it does.
        if (report->profile != plynth::ExportProfile::Plain)
            addRow(summary, tr("Collision meshes"), locale.toString(report->collisionObjects), true);
    }
    if (report->exported) {
        addRow(summary, tr("Texture files"), locale.toString(report->textureCount), true);
    }
    addFormatReport(*report);
    addWeightReport(*report);


    const bool listBudget = (report->exported || report->checkedOnly) && ExportBudgetList::worthShowing(report->budget);
    budgetList_->setReport(listBudget ? report->budget : plynth::ExportBudgetReport{});
    if (budgetList_->hasContent()) {
        column_->addWidget(budgetList_);
        budgetList_->show();
    }
    if (!state.projectFolder.empty() && state.project != nullptr) {
        qualityCheck_->showCheck(state.projectFolder, state.project->settings);
        column_->addWidget(qualityCheck_);
        qualityCheck_->show();
    }

    addSlotsReport(*report, state);
    addKitReport(*report);
    addGameplayReport(*report);
    addLicensesReport(*report);

    if (report->exported || !report->reportFile.empty()) {
        QWidget* files = addSection(tr("Files"));
        const plynth::ExportFormat* written = plynth::findExportFormat(report->format);
        const QString fileKind = written != nullptr ? fromCore(std::string(written->name()))
                                                    : fromCore(report->format).toUpper();
        for (const std::filesystem::path& file : report->files)
            addRow(files, fileKind, nativePath(file), true);
        if (!report->texturesFolder.empty())
            addRow(files, tr("Textures"), nativePath(report->texturesFolder), true);
        if (!report->reportFile.empty())
            addRow(files, tr("Report"), nativePath(report->reportFile), true);
        auto* row = new QWidget(body_);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, t.unit(), 0, 0);
        QPushButton* folder = addButton(row, tr("Open folder"), tr("Open the export folder in Explorer"),
                                        false);
        folder->setEnabled(state.folderExists);
        layout->addStretch(1);
        connect(folder, &QPushButton::clicked, this, &ExportPanel::openFolderRequested);
        column_->addWidget(row);
    }
}


// Saves the plain export's file settings through the guard and asks for a new review, which shows what is saved.
void ExportPanel::setPlainOptions(const plynth::PlainExportOptions& plain)
{
    const plynth::ExportEditResult result = guard_.setPlain(plynth::sessionNow(), plain);
    const bool failed = result.decision == plynth::ExportEditDecision::Allowed && !result.status.ok();
    plainError_ = failed ? fromCore(result.status.message) : QString();
    afterWrite();
}

// Adds the File format row from the export format registry and the box that puts the textures inside the file,
// which only a format that can embed offers. A format that always embeds shows the box ticked and fixed.
void ExportPanel::addFormatRow(const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* row = new QWidget(body_);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.unit() * 2);
    const QString tip = tr("The file the plain export writes. The same choice as \"plynth export --format\". It is "
                           "saved with the project");
    auto* name = new QLabel(tr("File format"), row);
    name->setFont(t.uiFont(t.sizeNormal()));
    name->setToolTip(tip);
    line->addWidget(name);
    auto* formats = new QComboBox(row);
    formats->setFont(t.uiFont(t.sizeNormal()));
    formats->setToolTip(tip);
    const plynth::ExportFormat* chosen = plynth::findExportFormat(state.plain.format);
    for (const plynth::ExportFormat* format : plynth::allExportFormats()) {
        formats->addItem(fromCore(std::string(format->name())), fromCore(std::string(format->id())));
        formats->setItemData(formats->count() - 1, plainToolTip(fromCore(std::string(format->description()))),
                             Qt::ToolTipRole);
        if (format == chosen)
            formats->setCurrentIndex(formats->count() - 1);
    }
    formats->setEnabled(!state.projectFolder.empty() && !state.readOnly && !state.running);
    line->addWidget(formats, 1);
    column_->addWidget(row);

    auto* embed = new QCheckBox(tr("Textures inside the file"), body_);
    embed->setFont(t.uiFont(t.sizeNormal()));
    const bool always = chosen != nullptr && chosen->alwaysEmbeds();
    const bool can = chosen != nullptr && chosen->canEmbed();
    embed->setChecked(always || (can && state.plain.embedTextures));
    embed->setEnabled(can && !always && formats->isEnabled());
    embed->setToolTip(always ? tr("This format always holds its textures inside the file")
                      : can  ? tr("Put every texture inside the file, so the export is one file and no Textures "
                                  "folder is written. The same as \"plynth export --embed-textures\"")
                             : tr("This format cannot hold its textures inside the file"));
    column_->addWidget(embed);

    connect(formats, &QComboBox::activated, this, [this, formats, embed](int index) {
        plynth::PlainExportOptions plain;
        plain.format = formats->itemData(index).toString().toStdString();
        const plynth::ExportFormat* format = plynth::findExportFormat(plain.format);
        plain.embedTextures = format != nullptr && format->canEmbed() && !format->alwaysEmbeds() && embed->isChecked();
        setPlainOptions(plain);
    });
    connect(embed, &QCheckBox::clicked, this, [this, formats](bool on) {
        plynth::PlainExportOptions plain;
        plain.format = formats->currentData().toString().toStdString();
        plain.embedTextures = on;
        setPlainOptions(plain);
    });
    if (!plainError_.isEmpty()) {
        auto* error = new QLabel(plainError_, body_);
        error->setWordWrap(true);
        error->setFont(t.uiFont(t.sizeSmall()));
        error->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
        error->setToolTip(tr("Why the file format was not saved"));
        column_->addWidget(error);
    }
}

// Adds what the last export wrote as a file format and what common tools read from it.
void ExportPanel::addFormatReport(const plynth::ExportReport& report)
{
    if (report.formatNotes.empty())
        return;
    const Theme& t = Theme::instance();
    const plynth::ExportFormat* format = plynth::findExportFormat(report.format);
    const QString name = format != nullptr ? fromCore(std::string(format->name())) : fromCore(report.format).toUpper();
    QWidget* section = addSection(report.embedded ? tr("%1 file, textures inside").arg(name) : tr("%1 file").arg(name));
    section->setToolTip(tr("What common tools read from a file of this format"));
    auto* grid = static_cast<QGridLayout*>(section->layout());
    for (const std::string& note : report.formatNotes) {
        auto* line = new QLabel(section);
        line->setTextFormat(Qt::PlainText);
        line->setText(fromCore(note));
        line->setWordWrap(true);
        line->setFont(t.uiFont(t.sizeSmall()));
        line->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        line->setToolTip(tr("What common tools read from a file of this format"));
        grid->addWidget(line, grid->rowCount(), 0, 1, 2);
    }
}

// Adds the weight of the last export: each count before and after the lossless cuts (issue 182).
void ExportPanel::addWeightReport(const plynth::ExportReport& report)
{
    if (!report.weight)
        return;
    const plynth::ExportWeight& weight = *report.weight;
    const QLocale locale;
    QWidget* section = addSection(tr("Weight"));
    section->setToolTip(tr("What the export costs an engine, before and after the cuts that change nothing you see"));
    const auto both = [&locale](long long before, long long after) {
        return before == after ? locale.toString(after) : tr("%1 to %2").arg(locale.toString(before), locale.toString(after));
    };
    const auto bytes = [&locale](long long before, long long after) {
        return before == after ? locale.formattedDataSize(after)
                               : tr("%1 to %2").arg(locale.formattedDataSize(before), locale.formattedDataSize(after));
    };
    addRow(section, tr("Meshes"), both(weight.before.meshes, weight.after.meshes), true);
    addRow(section, tr("Objects"), both(weight.before.objects, weight.after.objects), true);
    addRow(section, tr("Triangles stored"), both(weight.before.storedTriangles, weight.after.storedTriangles), true);
    addRow(section, tr("Material slots"), both(weight.before.materialSlots, weight.after.materialSlots), true);
    addRow(section, tr("Textures"), both(weight.before.textures, weight.after.textures), true);
    addRow(section, tr("Texture files"), bytes(weight.before.textureBytes, weight.after.textureBytes), true);
    addRow(section, tr("Texture memory"), bytes(weight.before.textureMemory, weight.after.textureMemory), true);
    if (weight.fileBytes > 0)
        addRow(section, tr("Export size"), locale.formattedDataSize(weight.fileBytes), true);
}

}
