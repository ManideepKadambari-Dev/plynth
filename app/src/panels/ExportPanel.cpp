#include "ExportPanel.h"

#include "building/ProblemMark.h"
#include "links/UnrealLinkSection.h"
#include "panels/ExportBudgetGroup.h"
#include "panels/ExportChoicesGroup.h"
#include "panels/ExportGroupsList.h"
#include "panels/ExportSlotsList.h"
#include "panels/QualityCheckGroup.h"
#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/Card.h"
#include "widgets/EmptyState.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"
#include "widgets/StateChip.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/QualityTargets.h>

#include <algorithm>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileSystemWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStringList>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <initializer_list>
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

// True when the last export was stopped by failed checks and wrote nothing.
bool exportBlocked(const plynth::ExportReport& report)
{
    return report.status.code == plynth::ErrorCode::QualityFailed || (!report.exported && report.failCount() > 0);
}

// The checks of a report that warned or could not finish. Failed checks are counted by failCount.
int warningCount(const plynth::ExportReport& report)
{
    int count = 0;
    for (const plynth::QualityCheckResult& check : report.checks)
        if (check.status == plynth::QualityStatus::Warning || check.status == plynth::QualityStatus::Error)
            ++count;
    return count;
}

// Makes a state chip that only shows a state: it takes no focus and no clicks.
void makeInert(StateChip* chip)
{
    chip->setFocusPolicy(Qt::NoFocus);
    chip->setAttribute(Qt::WA_TransparentForMouseEvents);
}

// Draws the mark of a check: a tick in a filled circle for pass, an outline triangle in the warning colour for a
// warning or a check that broke, a filled triangle in the danger colour for a fail and a grey dash in a circle for
// a check that did not run.
void paintQualityMark(QPainter& p, const QRectF& box, plynth::QualityStatus status)
{
    const Theme& t = Theme::instance();
    if (status == plynth::QualityStatus::Fail) {
        paintProblemMark(p, box, true, t.danger(), t.markStroke());
        return;
    }
    if (status == plynth::QualityStatus::Warning || status == plynth::QualityStatus::Error) {
        paintProblemMark(p, box, false, t.warning(), t.markStroke());
        return;
    }
    const bool pass = status == plynth::QualityStatus::Pass;
    const QColor color = pass ? t.success() : t.muted();
    const double w = t.markStroke();
    const QRectF r = box.adjusted(w, w, -w, -w);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(pass ? QBrush(color) : QBrush(Qt::NoBrush));
    p.drawEllipse(r);
    // The tick is cut out in the card's own fill.
    p.setPen(QPen(pass ? t.raised() : color, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
        row->setContentsMargins(t.qualityMark() + t.gapTight(), t.unit() / 2, 0, t.unit() / 2);
        row->setSpacing(t.gapTight());
        auto* text = new QLabel(this);
        text->setTextFormat(Qt::PlainText);
        text->setText(fromCore(finding.message));
        text->setWordWrap(true);
        t.setText(text, TextRole::Small);
        text->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(text, 1);
        const QString name = clickable ? planId_ : fromCore(finding.object);
        if (!name.isEmpty()) {
            auto* id = new QLabel(this);
            id->setTextFormat(Qt::PlainText);
            id->setText(name);
            t.setText(id, TextRole::Mono);
            if (clickable)
                Theme::setTone(id, Tone::Accent);
            else
                Theme::setRole(id, Role::Hint);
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
        row->setContentsMargins(t.qualityMark() + t.gapTight(), t.unit(), 0, t.unit());
        row->setSpacing(t.gapTight());
        auto* texts = new QVBoxLayout();
        texts->setSpacing(0);
        auto* name = new QLabel(header_);
        name->setTextFormat(Qt::PlainText);
        name->setText(fromCore(check.name));
        t.setText(name, TextRole::Label);
        name->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* message = new QLabel(header_);
        message->setTextFormat(Qt::PlainText);
        message->setText(fromCore(check.message));
        message->setWordWrap(true);
        t.setText(message, TextRole::Small);
        message->setAttribute(Qt::WA_TransparentForMouseEvents);
        texts->addWidget(name);
        texts->addWidget(message);
        row->addLayout(texts, 1);
        if (check.status == plynth::QualityStatus::Fail) {
            auto* failed = new QLabel(tr("Failed"), header_);
            t.setText(failed, TextRole::Label);
            Theme::setTone(failed, Tone::Danger);
            failed->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(failed, 0, Qt::AlignTop);
        } else if (check.status == plynth::QualityStatus::Error) {
            // A check that broke is named, but it does not block the export (issue 186).
            auto* broke = new QLabel(tr("Error"), header_);
            t.setText(broke, TextRole::Label);
            Theme::setTone(broke, Tone::Warning);
            broke->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(broke, 0, Qt::AlignTop);
            if (!hasFindings)
                header_->setToolTip(plainToolTip(tr("This check could not finish, so it does not block the export. %1")
                                                     .arg(fromCore(check.message))));
        }
        if (hasFindings) {
            count_ = new QLabel(header_);
            t.setText(count_, TextRole::Mono);
            Theme::setRole(count_, Role::Hint);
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
        paintQualityMark(p, QRectF(0, t.unit() + 1, side, side), status_);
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

// Builds the scrolling page body, the kept parts and the details column.
ExportPanel::ExportPanel(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->viewport()->setAutoFillBackground(false);
    body_ = new QWidget();
    body_->setAutoFillBackground(false);
    column_ = new QVBoxLayout(body_);
    column_->setContentsMargins(t.pagePadding(), t.gapWide(), t.pagePadding(), t.pagePadding());
    column_->setSpacing(t.gapWide());
    scroll_->setWidget(body_);
    outer->addWidget(scroll_, 1);

    parking_ = new QWidget(this);
    parking_->hide();

    budgetGroup_ = new ExportBudgetGroup(parking_);
    connect(budgetGroup_, &ExportBudgetGroup::budgetEdited, this, &ExportPanel::budgetEdited);
    connect(budgetGroup_, &ExportBudgetGroup::qualityTargetPicked, this, &ExportPanel::qualityTargetPicked);
    budgetList_ = new ExportBudgetList(parking_);
    choicesGroup_ = new ExportChoicesGroup(parking_);
    connect(choicesGroup_, &ExportChoicesGroup::budgetEdited, this, &ExportPanel::budgetEdited);
    qualityCheck_ = new QualityCheckGroup(parking_);

    plainStatus_ = new QStackedWidget(parking_);
    plainStatusLine_ = new QLabel(plainStatus_);
    plainStatusLine_->setTextFormat(Qt::PlainText);
    plainStatusLine_->setWordWrap(true);
    t.setText(plainStatusLine_, TextRole::Small);
    plainStatusLine_->setToolTip(tr("How the last export or check went"));
    exportProgress_ = new ProgressLine(plainStatus_);
    plainStatus_->addWidget(plainStatusLine_);
    plainStatus_->addWidget(exportProgress_);

    // Not parented to the panel: the page hands it to the inspector. The panel frees it.
    detailsScroll_ = new QScrollArea;
    detailsScroll_->setWidgetResizable(true);
    detailsScroll_->setFrameShape(QFrame::NoFrame);
    detailsScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    detailsScroll_->viewport()->setAutoFillBackground(false);
    detailsBody_ = new QWidget(body_);
    detailsBody_->setAutoFillBackground(false);
    // The details take the inspector's width, so their fields never run past its edge.
    detailsBody_->setSizePolicy(QSizePolicy::Ignored, detailsBody_->sizePolicy().verticalPolicy());
    detailsColumn_ = new QVBoxLayout(detailsBody_);
    detailsColumn_->setContentsMargins(0, 0, 0, 0);
    detailsColumn_->setSpacing(t.gapWide());
    detailsInside_ = true;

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
    connect(unreal_, &UnrealLinkSection::statusChanged, this, &ExportPanel::updateMainAction);
    connect(unreal_, &UnrealLinkSection::busyChanged, this, &ExportPanel::linkBusyChanged);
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
        // A hidden panel is reviewed as a whole when it shows.
        if (waiting_)
            return;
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

// Frees the list, the Unreal Engine section and the details, which are not always inside the panel. They go first,
// as they use the guard.
ExportPanel::~ExportPanel()
{
    delete unreal_;
    delete groups_;
    delete detailsScroll_.data();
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
void ExportPanel::addLockLine(InspectorSection* section)
{
    const Theme& t = Theme::instance();
    lockLine_ = new QLabel(section);
    lockLine_->setWordWrap(true);
    t.setText(lockLine_, TextRole::Small);
    Theme::setTone(lockLine_, Tone::Warning);
    lockLine_->setToolTip(tr("Why editing is locked, or why the last edit was not saved"));
    section->addWide(lockLine_);
    lockLine_->hide();
}

// Keeps the project and the state of the work for later.
void ExportPanel::waitForShow(const std::filesystem::path& projectFolder, bool running)
{
    running_ = running;
    missedFolderEvent_ = false;
    waiting_ = true;
    lockTimer_->stop();
    watchTimer_->stop();
    if (projectFolder == projectFolder_)
        return;
    guard_.show({}, plynth::Project(), plynth::ExportGroupReview(), plynth::sessionNow());
    projectFolder_.clear();
    watchFolder({});
    updateLock();
}

// Asks for a fresh review each time the page is shown, and starts looking for the Unreal editor. A body from before a
// change made while the panel was hidden stays out of sight until the review is in, one event later.
void ExportPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (waiting_)
        body_->hide();
    unreal_->setWatching(true);
    askForReview();
}

// Stops looking for the Unreal editor while the page is hidden.
void ExportPanel::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    unreal_->setWatching(false);
}

// Puts the target cards in one or two columns when the width changes enough.
void ExportPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (cardsGrid_ != nullptr && cardColumns() != shownColumns_)
        layoutCards();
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

// Lets the Unreal Engine section show a plan edit in the linked project.
void ExportPanel::planChanged()
{
    if (unreal_ != nullptr)
        unreal_->planChanged();
}

// True while the Unreal Engine link sends or syncs.
bool ExportPanel::linkBusy() const
{
    return unreal_ != nullptr && unreal_->busy();
}

// Asks the link's running send or sync to stop.
void ExportPanel::cancelLink()
{
    if (unreal_ != nullptr)
        unreal_->cancelRun();
}

// Says whether the Unreal Engine section has its first answer, for screenshots.
void ExportPanel::scrollToUnrealForCheck()
{
    QWidget* card = unreal_->parentWidget() != nullptr ? unreal_->parentWidget() : unreal_;
    scroll_->verticalScrollBar()->setValue(card->mapTo(body_, QPoint(0, 0)).y());
}

void ExportPanel::sendToUnrealForCheck()
{
    unreal_->sendForCheck();
}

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

// Gives the groups tree the height of its visible rows, so the page scrolls instead of the tree.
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
    const int rowHeight = hint > 0 ? hint : groupsTree_->fontMetrics().height() + Theme::instance().unit();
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

// The details widget, in its scroll area, for the inspector.
QWidget* ExportPanel::details() const
{
    return detailsScroll_.data();
}

// Moves the details between the bottom of the panel and their own scroll area.
void ExportPanel::setDetailsInside(bool inside)
{
    if (inside == detailsInside_)
        return;
    const Theme& t = Theme::instance();
    detailsInside_ = inside;
    if (inside) {
        if (detailsScroll_ && detailsScroll_->widget() == detailsBody_)
            detailsScroll_->takeWidget();
        detailsColumn_->setContentsMargins(0, 0, 0, 0);
        detailsBody_->setParent(body_);
        column_->insertWidget(std::max(0, column_->count() - 1), detailsBody_);
        detailsBody_->show();
        return;
    }
    column_->removeWidget(detailsBody_);
    detailsColumn_->setContentsMargins(t.panelPadding(), t.panelPadding(), t.panelPadding(), t.panelPadding());
    if (detailsScroll_)
        detailsScroll_->setWidget(detailsBody_);
    detailsBody_->show();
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

// Adds a short note in the Small role, coloured by its tone unless neutral, to a layout.
QLabel* ExportPanel::addNote(QVBoxLayout* layout, QWidget* parent, const QString& text, Tone tone, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    t.setText(label, TextRole::Small);
    if (tone != Tone::Neutral)
        Theme::setTone(label, tone);
    label->setToolTip(tip);
    layout->addWidget(label);
    return label;
}

// A row with a muted label in the label column and a field beside it. An empty label keeps the field on the grid.
QWidget* ExportPanel::fieldRow(QWidget* parent, const QString& label, QWidget* field, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* row = new QWidget(parent);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.gap());
    auto* name = new QLabel(label, row);
    t.setText(name, TextRole::Label);
    Theme::setRole(name, Role::Hint);
    name->setFixedWidth(t.labelColumn());
    name->setMinimumHeight(t.controlHeight());
    name->setToolTip(tip);
    name->setBuddy(field);
    line->addWidget(name);
    line->addWidget(field, 1);
    return row;
}

// Adds the checkbox that switches the license report on, with the file it writes in mono below it.
void ExportPanel::addLicensesSwitch(InspectorSection* section, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(tr("Also write the license report"), section);
    licensesBox_ = box;
    t.setText(box, TextRole::Body);
    box->setChecked(state.licensesEnabled);
    box->setToolTip(tr("Also write a list of every asset and material the last build used, with its source, author "
                       "and license. It is not legal advice."));
    connect(box, &QCheckBox::clicked, this, [this](bool on) { setLicensesEnabled(on); });
    section->addWide(box);
    if (!state.licensesFile.isEmpty()) {
        auto* file = new ElideLabel(state.licensesFile, section);
        t.setText(file, TextRole::Mono);
        Theme::setRole(file, Role::Hint);
        file->setToolTip(plainToolTip(tr("The license report the next export writes, beside a plain text copy: %1")
                                          .arg(state.licensesFile)));
        file->setEnabled(state.licensesEnabled);
        section->addWide(file);
    }
    if (!licensesError_.isEmpty()) {
        auto* error = new QLabel(licensesError_, section);
        error->setWordWrap(true);
        t.setText(error, TextRole::Small);
        Theme::setTone(error, Tone::Danger);
        error->setToolTip(tr("Why the license report switch was not saved"));
        section->addWide(error);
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
void ExportPanel::addPackOrmSwitch(InspectorSection* section, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(tr("Pack occlusion, roughness and metallic into one image"), section);
    packOrmBox_ = box;
    t.setText(box, TextRole::Body);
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
    section->addWide(box);
}

// Ticks or clears the keep box for the next export.
void ExportPanel::setKeepHiddenFaces(bool on)
{
    keepHiddenFaces_ = on;
    if (keepHiddenBox_)
        keepHiddenBox_->setChecked(on);
}

// Adds the box that keeps the faces nobody can see in the next plain export. Off by default: the export removes
// them, so the files are lighter and look the same.
void ExportPanel::addKeepHiddenFacesSwitch(InspectorSection* section)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(tr("Keep faces nobody can see"), section);
    keepHiddenBox_ = box;
    t.setText(box, TextRole::Body);
    box->setChecked(keepHiddenFaces_);
    box->setToolTip(tr("For the next export: keep wall ends inside walls, undersides of furniture, backs of wall "
                       "items. Tick it when you edit the file in another program "
                       "and need closed shapes"));
    connect(box, &QCheckBox::clicked, this, [this](bool on) { keepHiddenFaces_ = on; });
    section->addWide(box);
}

// Saves the shared export options through the guard and asks for a new review, which shows what is saved.
void ExportPanel::setSharedOptions(const plynth::SharedExportOptions& shared)
{
    shared_ = shared;
    const plynth::ExportEditResult result = guard_.setShared(plynth::sessionNow(), shared);
    const bool failed = result.decision == plynth::ExportEditDecision::Allowed && !result.status.ok();
    sharedError_ = failed ? fromCore(result.status.message) : QString();
    afterWrite();
}

// Adds the six boxes both targets use: texture atlas, trim sheets, wear from the shape, rooms apart, the outside only
// version and shell only. They are saved with the project. A quality target whose extras name one shows it ticked and cannot
// clear it.
void ExportPanel::addSharedSwitches(QVBoxLayout* layout, QWidget* parent, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    const plynth::QualityTarget* target =
        state.project != nullptr ? plynth::findQualityTarget(state.project->settings.qualityTarget) : nullptr;
    const auto byTarget = [&](const char* extra) {
        return target != nullptr && std::find(target->extras.begin(), target->extras.end(), extra) != target->extras.end();
    };
    const bool canSave = !state.projectFolder.empty() && !state.readOnly && state.optionsProblem.isEmpty();
    const auto add = [&](const QString& text, const QString& tip, const char* extra, bool plynth::SharedExportOptions::*member) {
        auto* box = new QCheckBox(text, parent);
        t.setText(box, TextRole::Body);
        const bool forced = extra != nullptr && byTarget(extra);
        box->setChecked(forced || shared_.*member);
        box->setEnabled(canSave && !forced);
        box->setToolTip(forced ? tr("The quality target %1 switches this on in every export").arg(fromCore(target->name)) : tip);
        connect(box, &QCheckBox::clicked, this, [this, member](bool on) {
            plynth::SharedExportOptions next = shared_;
            next.*member = on;
            setSharedOptions(next);
        });
        layout->addWidget(box);
    };
    add(tr("Texture atlas for small parts"),
        tr("The pictures of small fittings and props go on shared pages, so they need fewer materials. No picture is "
           "made smaller, and a page is only made when it saves memory. Used by every export and every send. The same "
           "as \"plynth export options set --atlas\""),
        "atlas", &plynth::SharedExportOptions::atlas);
    add(tr("Trim sheets"),
        tr("The pictures of skirtings, sills, casings, cornices, railings and guards go on shared sheets. No picture is "
           "made smaller. Used by every export and every send"),
        "trim_sheet", &plynth::SharedExportOptions::trimSheets);
    add(tr("Wear from the building's shape"),
        tr("A vertex colour layer with occlusion, edge and thickness baked from the real shape of the building, for "
           "materials that put dirt in corners and wear on edges. Used by every export and every send"),
        "bake_wear", &plynth::SharedExportOptions::bakeWear);
    add(tr("Rooms as separate meshes"),
        tr("Cut every mesh into the faces that look into rooms and the rest, and write them as separate meshes (the "
           "rooms end in _Inside), so a game can hide the rooms while the player is outside. No triangle is lost. "
           "Used by every export and every send"),
        nullptr, &plynth::SharedExportOptions::splitInterior);
    add(tr("Also make an outside only version"),
        tr("Also write the outside faces of the building as one mesh with every window closed by a flat back, for "
           "buildings that are never entered. The full building is not changed. Used by every export and every send"),
        nullptr, &plynth::SharedExportOptions::exteriorVersion);
    add(tr("Shell only, for buildings nobody enters"),
        tr("Make nothing but the outside of the building, with pictures of its rooms behind the windows. No furniture, "
           "inside walls or inside lights are written or sent, and the two choices above do nothing. Switch it off and "
           "export or send again to get the whole building back. Used by every export and every send. The same as "
           "\"plynth export options set --shell-only on\""),
        nullptr, &plynth::SharedExportOptions::shellOnly);
    if (!sharedError_.isEmpty()) {
        auto* error = new QLabel(sharedError_, parent);
        error->setWordWrap(true);
        t.setText(error, TextRole::Small);
        Theme::setTone(error, Tone::Danger);
        error->setToolTip(tr("Why the export options were not saved"));
        layout->addWidget(error);
    }
}

// Adds what the last export wrote as a license report, with its warnings in the warning colour.
void ExportPanel::addLicensesReport(const plynth::ExportReport& report)
{
    const plynth::ExportLicenseReport& licenses = report.licenses;
    if (!licenses.enabled)
        return;
    InspectorSection* section = addSection(tr("License report"));
    if (!licenses.written) {
        addRow(section, tr("Not written"), fromCore(licenses.reason), false);
        return;
    }
    addRow(section, tr("File"), nativePath(licenses.jsonFile), true);
    addRow(section, tr("Text"), nativePath(licenses.textFile), true);
    addRow(section, tr("Items"), QLocale().toString(licenses.items), true);
    if (licenses.warnings > 0) {
        const Theme& t = Theme::instance();
        auto* warn = new QLabel(tr("Warnings: %1. They are listed in the report.").arg(licenses.warnings), section);
        warn->setWordWrap(true);
        t.setText(warn, TextRole::Small);
        Theme::setTone(warn, Tone::Warning);
        warn->setToolTip(tr("Items with an unknown license, a missing author or other notes"));
        section->addWide(warn);
    }
}

// Adds what the last export wrote as gameplay data: the file and the counts. A plain export has none, so this
// shows only for a report written before the plain export.
void ExportPanel::addGameplayReport(const plynth::ExportReport& report)
{
    const plynth::ExportGameplayReport& gameplay = report.gameplay;
    if (gameplay.file.empty())
        return;
    InspectorSection* section = addSection(tr("Gameplay data"));
    addRow(section, tr("File"), nativePath(gameplay.file), true);
    addRow(section, tr("Rooms"), QLocale().toString(gameplay.rooms), true);
    addRow(section, tr("Doors"), QLocale().toString(gameplay.doors), true);
    addRow(section, tr("Lights"), QLocale().toString(gameplay.lights), true);
}

// Adds what the last export did with the kit: its files and counts, or why it was left out. A plain export has no
// kit, so this shows only for a report written before the plain export.
void ExportPanel::addKitReport(const plynth::ExportReport& report)
{
    const Theme& t = Theme::instance();
    const plynth::ExportKitReport& kit = report.kit;
    if (!kit.asked || (!kit.written && kit.skipped.empty()))
        return;
    InspectorSection* section = addSection(tr("Modular kit"));
    if (kit.written) {
        addRow(section, tr("Kit"), nativePath(kit.file), true);
        addRow(section, tr("Layout"), nativePath(kit.layoutFile), true);
        addRow(section, tr("Pieces"), QLocale().toString(kit.pieces), true);
        addRow(section, tr("Placements"), QLocale().toString(kit.placements), true);
    } else if (!kit.skipped.empty()) {
        auto* line = new QLabel(fromCore(kit.skipped), section);
        line->setWordWrap(true);
        t.setText(line, TextRole::Small);
        Theme::setTone(line, Tone::Warning);
        line->setToolTip(tr("Why the kit was left out of the last export"));
        section->addWide(line);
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

// Shows why the options file cannot be read, with a button that throws it away after asking.
void ExportPanel::addOptionsProblem(InspectorSection* section, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    if (state.notice != state.optionsProblem) {
        auto* line = new QLabel(state.optionsProblem, section);
        line->setWordWrap(true);
        t.setText(line, TextRole::Body);
        Theme::setTone(line, Tone::Warning);
        line->setToolTip(tr("Why the groups cannot be shown"));
        section->addWide(line);
    }
    addLockLine(section);
    if (!state.optionsRepairable)
        return;
    auto* row = new QWidget(section);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* reset = new QPushButton(tr("Reset groups"), row);
    Theme::setRole(reset, Role::Danger);
    reset->setToolTip(tr("Keep a copy of the unreadable export options file and go back to the automatic groups"));
    repairButton_ = reset;
    layout->addWidget(reset);
    layout->addStretch(1);
    // Queued, because a refresh can delete the button while the question is open.
    connect(reset, &QPushButton::clicked, this, &ExportPanel::resetOptions, Qt::QueuedConnection);
    section->addWide(row);
}

// Fills the Groups section for a grouped project, or the one line for a single project.
void ExportPanel::addGroups(InspectorSection* section, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    if (!state.optionsProblem.isEmpty()) {
        addOptionsProblem(section, state);
        return;
    }
    if (!state.grouped) {
        auto* line = new QLabel(tr("Single: one file for the whole building. Switch to grouped under Export mode in Export options."), section);
        line->setWordWrap(true);
        t.setText(line, TextRole::Small);
        line->setToolTip(tr("This project exports one file. Choose Grouped files under Export mode in the Export options "
                            "block on this page"));
        section->addWide(line);
        addLockLine(section);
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
    section->addWide(groups_);
    groups_->show();
    fitGroupsTree();
}

// Starts a details section with a Caption header and returns it to fill.
InspectorSection* ExportPanel::addSection(const QString& title)
{
    auto* section = new InspectorSection(title, detailsBody_);
    detailsColumn_->addWidget(section);
    return section;
}

// Adds a name and a value in the next row of a section. Numbers and paths use the mono role.
void ExportPanel::addRow(InspectorSection* section, const QString& name, const QString& value, bool mono)
{
    const Theme& t = Theme::instance();
    auto* shown = new ElideLabel(value, section);
    t.setText(shown, mono ? TextRole::Mono : TextRole::Body);
    shown->setToolTip(plainToolTip(value));
    section->addRow(name, shown);
}

// Hides the kept parts in the parking widget and frees everything else of the last redraw. Freed later, because a
// button that asked for the redraw may still be in its click.
void ExportPanel::clearBody()
{
    for (QWidget* kept : std::initializer_list<QWidget*>{groups_, unreal_, plainStatus_,
                                                        budgetGroup_, choicesGroup_, budgetList_, qualityCheck_}) {
        if (kept == nullptr)
            continue;
        kept->hide();
        kept->setParent(parking_);
    }
    while (QLayoutItem* item = column_->takeAt(0)) {
        QWidget* widget = item->widget();
        if (widget != nullptr && widget != detailsBody_) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    while (QLayoutItem* item = detailsColumn_->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    targetCards_.clear();
    cardsHost_ = nullptr;
    cardsGrid_ = nullptr;
    shownColumns_ = 0;
    unrealCard_ = nullptr;
    checksCard_ = nullptr;
    exportButton_ = nullptr;
    buildButton_ = nullptr;
    licensesBox_ = nullptr;
    packOrmBox_ = nullptr;
    keepHiddenBox_ = nullptr;
    repairButton_ = nullptr;
    lockLine_ = nullptr;
}

// Rebuilds the page from a report and the state around it.
void ExportPanel::setReport(const plynth::ExportReport* report, const ExportPanelState& state)
{
    waiting_ = false;
    body_->show();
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
    shared_ = state.shared;
    clearBody();
    watchFolder(state.projectFolder);
    if (projectFolder_ != state.projectFolder)
        licensesError_.clear();
    projectFolder_ = state.projectFolder;

    addChecksLine(report, state);
    addNotices(state);
    addCards(report, state);
    addChecksCard(report, state);
    if (report != nullptr)
        addSlotsCard(*report, state);
    addDetails(report, state);
    if (detailsInside_) {
        column_->addWidget(detailsBody_);
        detailsBody_->show();
    }
    column_->addStretch(1);
    updatePlainStatus(report, state);
    updateLock();
    updateMainAction();
    column_->activate();
}

// Adds the line of four checks: whether the plan is saved, built, free of failed checks and exported. Build and
// Exported act when clicked where they can; Problems scrolls to the quality checks.
void ExportPanel::addChecksLine(const plynth::ExportReport* report, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* row = new QWidget(body_);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.gapTight());
    const auto chip = [&](Tone tone, const QString& text, const QString& tip, bool busy = false) {
        auto* made = new StateChip(row);
        made->setState(tone, text, busy);
        made->setToolTip(tip);
        line->addWidget(made);
        return made;
    };

    const bool saved = !state.projectFolder.empty();
    makeInert(chip(saved ? Tone::Success : Tone::Warning, saved ? tr("Plan saved") : tr("Plan not saved"),
                   saved ? tr("The plan is saved in its project folder")
                         : tr("Save the project in a folder before it can be built and exported")));

    const bool building = state.running && !state.exporting;
    if (building) {
        makeInert(chip(Tone::Working, tr("Building"), tr("The building is being built"), true));
    } else if (state.built) {
        makeInert(chip(Tone::Success, tr("Built"), tr("The project has a build to export")));
    } else {
        StateChip* build = chip(Tone::Neutral, tr("Not built yet"), tr("Build the building first (Ctrl+B)"));
        if (state.running)
            makeInert(build);
        else
            connect(build, &QPushButton::clicked, this, &ExportPanel::buildRequested);
    }

    if (report == nullptr) {
        makeInert(chip(Tone::Neutral, tr("Not checked"),
                       tr("No quality checks ran yet. Check runs them and writes nothing (Ctrl+Shift+E)")));
    } else {
        const int fails = report->failCount();
        const int warnings = warningCount(*report);
        StateChip* problems =
            fails > 0      ? chip(Tone::Danger, fails == 1 ? tr("1 check failed") : tr("%1 checks failed").arg(fails),
                                  tr("Show the quality checks of the last export"))
            : warnings > 0 ? chip(Tone::Warning, warnings == 1 ? tr("1 warning") : tr("%1 warnings").arg(warnings),
                                  tr("Show the quality checks of the last export"))
                           : chip(Tone::Success, tr("No problems"), tr("Show the quality checks of the last export"));
        connect(problems, &QPushButton::clicked, this, [this]() {
            if (checksCard_)
                scroll_->ensureWidgetVisible(checksCard_.data());
        });
    }

    if (state.exporting) {
        makeInert(chip(Tone::Working, tr("Exporting"), tr("The plain export runs"), true));
    } else if (report != nullptr && report->exported) {
        StateChip* exported =
            state.reportOutOfDate
                ? chip(Tone::Warning, tr("Out of date"), tr("The last export was made from an older build. Open the export folder"))
                : chip(Tone::Success, tr("Exported"), tr("Open the export folder in Explorer"));
        if (state.folderExists)
            connect(exported, &QPushButton::clicked, this, &ExportPanel::openFolderRequested);
        else
            makeInert(exported);
    } else {
        makeInert(chip(Tone::Neutral, tr("Not exported"), tr("Nothing has been exported from this build yet")));
    }
    line->addStretch(1);
    column_->addWidget(row);
}

// Adds why an export cannot start, with Build beside it when a build helps, and the error of the last export.
void ExportPanel::addNotices(const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    if (!state.notice.isEmpty()) {
        auto* row = new QWidget(body_);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(t.gap());
        auto* label = new QLabel(row);
        label->setTextFormat(Qt::PlainText);
        label->setText(state.notice);
        label->setWordWrap(true);
        t.setText(label, TextRole::Body);
        if (state.notice == state.optionsProblem)
            Theme::setTone(label, Tone::Warning);
        label->setToolTip(tr("Why an export cannot start yet"));
        layout->addWidget(label, 1);
        if (state.offerBuild) {
            auto* build = new QPushButton(tr("Build"), row);
            Theme::setRole(build, Role::Primary);
            build->setToolTip(tr("Build the building first (Ctrl+B)"));
            build->setEnabled(!state.running);
            connect(build, &QPushButton::clicked, this, &ExportPanel::buildRequested);
            buildButton_ = build;
            layout->addWidget(build, 0, Qt::AlignTop);
        }
        column_->addWidget(row);
    }
    if (!state.error.isEmpty()) {
        QLabel* error = addNote(column_, body_, state.error, Tone::Danger, tr("Why the last export failed"));
        t.setText(error, TextRole::Body);
        Theme::setTone(error, Tone::Danger);
    }
}

// Adds the three target cards in their grid.
void ExportPanel::addCards(const plynth::ExportReport* report, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    cardsHost_ = new QWidget(body_);
    cardsGrid_ = new QGridLayout(cardsHost_);
    cardsGrid_->setContentsMargins(0, 0, 0, 0);
    cardsGrid_->setHorizontalSpacing(t.gapWide());
    cardsGrid_->setVerticalSpacing(t.gapWide());
    column_->addWidget(makeOptionsCard(state));
    targetCards_ = {makeUnrealCard(state), makePlainCard(report, state), makePackCard(state)};
    layoutCards();
    column_->addWidget(cardsHost_);
}

// How many card columns the width holds: two on a wide page, one otherwise.
int ExportPanel::cardColumns() const
{
    const Theme& t = Theme::instance();
    const QMargins margins = column_->contentsMargins();
    const int width = scroll_->viewport()->width() - margins.left() - margins.right();
    return width >= t.dialogWidth() * 2 ? 2 : 1;
}

// Puts the target cards on the grid in reading order: Unreal Engine and the plain export, then the pack.
void ExportPanel::layoutCards()
{
    if (cardsGrid_ == nullptr)
        return;
    const int columns = cardColumns();
    for (const QPointer<Card>& card : std::as_const(targetCards_))
        if (card)
            cardsGrid_->removeWidget(card.data());
    int index = 0;
    for (const QPointer<Card>& card : std::as_const(targetCards_)) {
        if (!card)
            continue;
        cardsGrid_->addWidget(card.data(), index / columns, index % columns);
        ++index;
    }
    cardsGrid_->setColumnStretch(0, 1);
    cardsGrid_->setColumnStretch(1, columns > 1 ? 1 : 0);
    shownColumns_ = columns;
}

// The Export options block: the choices both targets use, saved with the project. Export mode, the five shared
// switches (texture atlas, trim sheets, wear, rooms apart, outside only version) and the game budget with its
// choices. The Unreal Engine card and the plain export card both read them.
Card* ExportPanel::makeOptionsCard(const ExportPanelState& state)
{
    auto* card = new Card(body_);
    card->setTitle(tr("Export options"), "settings");
    card->setToolTip(tr("Choices for every export and every send to an engine. They are saved with the project"));
    QVBoxLayout* body = card->body();
    addNote(body, card, tr("One set of choices for the Unreal Engine send and the plain export."), Tone::Neutral,
            tr("What this block is for"));

    auto* mode = new QComboBox(card);
    const QString modeTip = tr("Single file writes one file. Grouped files writes one file for each group, which you "
                               "review under Groups in the plain export card. Changing it does not make the build "
                               "out of date.");
    mode->setToolTip(modeTip);
    mode->addItem(tr("Single file"), static_cast<int>(plynth::ExportMode::Single));
    mode->addItem(tr("Grouped files"), static_cast<int>(plynth::ExportMode::Grouped));
    mode->setCurrentIndex(mode->findData(static_cast<int>(state.exportMode)));
    mode->setEnabled(state.project != nullptr && !state.readOnly && !state.running);
    connect(mode, &QComboBox::activated, this, [this, mode](int index) {
        emit exportModeEdited(static_cast<plynth::ExportMode>(mode->itemData(index).toInt()));
    });
    body->addWidget(fieldRow(card, tr("Export mode"), mode, modeTip));

    addSharedSwitches(body, card, state);

    const plynth::Project noProject;
    const plynth::ProjectSettings& settings = (state.project != nullptr ? *state.project : noProject).settings;
    const bool editable = state.project != nullptr && !state.readOnly;
    budgetGroup_->setBudget(settings.budget, settings.qualityTarget, editable);
    budgetGroup_->setParent(card);
    body->addWidget(budgetGroup_);
    budgetGroup_->show();
    choicesGroup_->setBudget(settings.budget, editable);
    choicesGroup_->setParent(card);
    body->addWidget(choicesGroup_);
    choicesGroup_->show();
    return card;
}

// The Unreal Engine card: the link section with the editor's state in the header chip.
Card* ExportPanel::makeUnrealCard(const ExportPanelState& state)
{
    auto* card = new Card(cardsHost_);
    card->setTitle(tr("Unreal Engine"), "external");
    card->setToolTip(tr("The Unreal Engine link: sends the building into the open Unreal project and keeps it up to date"));
    unrealCard_ = card;
    UnrealSectionState link;
    link.projectFolder = state.projectFolder;
    if (state.project != nullptr)
        link.projectName = state.project->settings.name;
    link.notice = state.notice;
    link.running = state.running;
    unreal_->setState(link);
    card->body()->addWidget(unreal_);
    unreal_->show();
    card->setState(unreal_->statusTone(), unreal_->statusText());
    return card;
}

// The plain export card: what it writes, the file format, the weight, the groups and file options folded, the
// last export's sentence or the progress line, and Check and Export with Export anyway after a blocked export.
Card* ExportPanel::makePlainCard(const plynth::ExportReport* report, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    auto* card = new Card(cardsHost_);
    QStringList formats;
    for (const plynth::ExportFormat* format : plynth::allExportFormats()) {
        if (format->id() != "fbx")
            formats.append(fromCore(std::string(format->name())));
    }
    card->setTitle(tr("Plain %1").arg(formats.join(tr(" or "))), "export");
    card->setToolTip(tr("Export writes a plain file in the chosen format that any 3D tool or game engine can open"));
    QVBoxLayout* body = card->body();
    addNote(body, card,
            tr("The building with its materials in the file format chosen below. Plain names, no collision meshes "
               "and no engine rules."),
            Tone::Neutral, tr("What Export writes into the project's export folder"));
    addFormatRow(body, card, state);

    // The weight in one row near the top, so it shows without scrolling; the Weight section of the details has
    // every count.
    if (report != nullptr && report->weight) {
        const plynth::ExportWeight& weight = *report->weight;
        const QLocale locale;
        const auto span = [](const QString& before, const QString& after) {
            return before == after ? after : tr("%1 to %2").arg(before, after);
        };
        auto* line = new QLabel(card);
        line->setTextFormat(Qt::PlainText);
        line->setWordWrap(true);
        t.setText(line, TextRole::Body);
        line->setText(tr("Weight: draw calls %1, textures %2, memory %3")
                          .arg(span(locale.toString(weight.before.materialSlots), locale.toString(weight.after.materialSlots)),
                               span(locale.toString(weight.before.textures), locale.toString(weight.after.textures)),
                               span(locale.formattedDataSize(weight.before.textureMemory),
                                    locale.formattedDataSize(weight.after.textureMemory))));
        line->setToolTip(tr("What the last export costs an engine, before and after the cuts that change nothing you "
                            "see. The Weight section of the details has every count"));
        body->addWidget(line);
    }

    auto* groups = new InspectorSection(tr("Groups"), card);
    groups->setToolTip(tr("The files an export writes"));
    addGroups(groups, state);
    groups->setAdvanced(true);
    if (groupsExpanded_ || !state.optionsProblem.isEmpty())
        groups->setFolded(false);
    body->addWidget(groups);

    auto* options = new InspectorSection(tr("File options"), card);
    options->setToolTip(tr("The license report, texture packing and hidden faces of the plain export"));
    addLicensesSwitch(options, state);
    addPackOrmSwitch(options, state);
    addKeepHiddenFacesSwitch(options);
    options->setAdvanced(true);
    if (state.licensesEnabled || packOrm_ || keepHiddenFaces_ || !licensesError_.isEmpty())
        options->setFolded(false);
    body->addWidget(options);

    body->addStretch(1);
    body->addWidget(plainStatus_);
    plainStatus_->show();

    if (report != nullptr && exportBlocked(*report)) {
        QPushButton* anyway = card->addAction(tr("Export anyway..."), Role::Danger);
        anyway->setToolTip(tr("Export with the failed checks left as they are. Asks first"));
        anyway->setEnabled(state.canRun && !state.running);
        connect(anyway, &QPushButton::clicked, this, &ExportPanel::exportAnywayRequested);
    }
    QPushButton* check = card->addAction(tr("Check"), Role::Secondary);
    check->setToolTip(tr("Run the quality checks and write nothing (Ctrl+Shift+E)"));
    check->setEnabled(state.canRun && !state.running);
    connect(check, &QPushButton::clicked, this, &ExportPanel::checkRequested);
    QPushButton* write = card->addAction(tr("Export"), Role::Primary);
    write->setToolTip(tr("Write the plain export and its textures into the export folder (Ctrl+E)"));
    write->setEnabled(state.canRun && !state.running);
    connect(write, &QPushButton::clicked, this, &ExportPanel::exportRequested);
    exportButton_ = write;
    return card;
}

// The Project pack card: what a pack is and the button that opens the Pack project dialog.
Card* ExportPanel::makePackCard(const ExportPanelState& state)
{
    auto* card = new Card(cardsHost_);
    card->setTitle(tr("Project pack"), "folder");
    card->setToolTip(tr("Everything the project needs, to move it to another machine"));
    addNote(card->body(), card,
            tr("Copies the library items the project uses into its pack folder, so the project opens on another "
               "machine as it is here."),
            Tone::Neutral, tr("What Pack project does"));
    card->body()->addStretch(1);
    QPushButton* pack = card->addAction(tr("Pack project..."), Role::Secondary);
    pack->setToolTip(tr("Copy the library items the project uses into its pack folder, to move it to another machine"));
    pack->setEnabled(!state.running);
    connect(pack, &QPushButton::clicked, this, &ExportPanel::packRequested);
    return card;
}

// Adds the Quality checks card: one row per check, failed first, or an empty state with Check when none ran.
void ExportPanel::addChecksCard(const plynth::ExportReport* report, const ExportPanelState& state)
{
    auto* card = new Card(body_);
    card->setTitle(tr("Quality checks"), "check");
    card->setToolTip(tr("The quality checks of the last export or check"));
    checksCard_ = card;
    column_->addWidget(card);
    if (report == nullptr) {
        auto* empty = new EmptyState("check", tr("No checks yet. Check runs them and writes nothing."), card);
        if (state.canRun && !state.running) {
            QPushButton* run = empty->setAction(tr("Check"), Role::Secondary);
            run->setToolTip(tr("Run the quality checks and write nothing (Ctrl+Shift+E)"));
            connect(run, &QPushButton::clicked, this, &ExportPanel::checkRequested);
        }
        card->body()->addWidget(empty);
        return;
    }
    const int fails = report->failCount();
    const int warnings = warningCount(*report);
    if (fails > 0)
        card->setState(Tone::Danger, fails == 1 ? tr("1 failed") : tr("%1 failed").arg(fails));
    else if (warnings > 0)
        card->setState(Tone::Warning, warnings == 1 ? tr("1 warning") : tr("%1 warnings").arg(warnings));
    else if (!report->checks.empty())
        card->setState(Tone::Success, tr("All passed"));
    if (report->checks.empty()) {
        addNote(card->body(), card, tr("No checks ran."), Tone::Neutral, tr("The last export ran no quality checks"));
        return;
    }
    // Failed checks come first, then checks that broke, then warnings, so what needs attention is at the top.
    std::vector<const plynth::QualityCheckResult*> ordered;
    for (const plynth::QualityCheckResult& check : report->checks)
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
        auto* row = new CheckRow(check, open, card);
        row->onFinding = [this](const QString& planId) { emit findingActivated(planId); };
        row->onToggled = [this, id](bool now) { expanded_.insert(id, now); };
        card->body()->addWidget(row);
    }
}

// Adds the material slots the last export made, so each can be found in the engine's Details panel.
void ExportPanel::addSlotsCard(const plynth::ExportReport& report, const ExportPanelState& state)
{
    if (report.partSlots.empty())
        return;
    auto* card = new Card(body_);
    card->setTitle(tr("Material slots"), "materials");
    card->setToolTip(tr("The material slots of the last export"));
    addNote(card->body(), card,
            tr("Each slot is one surface. Find its name in the engine's Details panel, under Materials, and put your "
               "own material on it."),
            Tone::Neutral, tr("What the slot names are for"));
    auto* list = new ExportSlotsList(card);
    list->setSlots(report.partSlots, state.slotLabels);
    card->body()->addWidget(list);
    column_->addWidget(card);
}

// Fills the details: the last export's numbers, format, weight, budget measure, quality
// check, kit, gameplay and license reports, and its files with Open folder.
void ExportPanel::addDetails(const plynth::ExportReport* report, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    choicesGroup_->setReport(report != nullptr && (report->exported || report->checkedOnly) ? report->budget : plynth::ExportBudgetReport{});
    if (report == nullptr) {
        detailsColumn_->addStretch(1);
        return;
    }

    const QLocale locale;
    InspectorSection* summary = addSection(tr("Last export"));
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
    if (report->objects > 0) {
        addRow(summary, tr("Objects"), locale.toString(report->objects), true);
        addRow(summary, tr("Triangles"), locale.toString(report->triangles), true);
        // The plain export writes no collision; a report from before it does.
        if (report->profile != plynth::ExportProfile::Plain)
            addRow(summary, tr("Collision"), locale.toString(report->collisionObjects), true);
    }
    if (report->exported)
        addRow(summary, tr("Texture files"), locale.toString(report->textureCount), true);
    if (report->shellOnly) {
        addRow(summary, tr("Shell only"),
               tr("%1 triangles in %2 meshes with %3 textures")
                   .arg(locale.toString(report->shellOnly->triangles), locale.toString(report->shellOnly->meshes),
                        locale.toString(report->shellOnly->textures)),
               false);
        addRow(summary, tr("Left out"), tr("%1 triangles nobody outside sees").arg(locale.toString(report->shellOnly->leftOutTriangles)), false);
    }
    addFormatReport(*report);
    addWeightReport(*report);

    const bool listBudget = (report->exported || report->checkedOnly) && ExportBudgetList::worthShowing(report->budget);
    budgetList_->setReport(listBudget ? report->budget : plynth::ExportBudgetReport{});
    if (budgetList_->hasContent()) {
        budgetList_->setParent(detailsBody_);
        detailsColumn_->addWidget(budgetList_);
        budgetList_->show();
    }
    if (!state.projectFolder.empty() && state.project != nullptr) {
        qualityCheck_->showCheck(state.projectFolder, state.project->settings);
        qualityCheck_->setParent(detailsBody_);
        detailsColumn_->addWidget(qualityCheck_);
        qualityCheck_->show();
    }

    addKitReport(*report);
    addGameplayReport(*report);
    addLicensesReport(*report);

    if (report->exported || !report->reportFile.empty()) {
        InspectorSection* files = addSection(tr("Files"));
        const plynth::ExportFormat* written = plynth::findExportFormat(report->format);
        const QString fileKind = written != nullptr ? fromCore(std::string(written->name()))
                                                    : fromCore(report->format).toUpper();
        for (const std::filesystem::path& file : report->files)
            addRow(files, fileKind, nativePath(file), true);
        if (!report->texturesFolder.empty())
            addRow(files, tr("Textures"), nativePath(report->texturesFolder), true);
        if (!report->reportFile.empty())
            addRow(files, tr("Report"), nativePath(report->reportFile), true);
        auto* row = new QWidget(files);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, t.unit(), 0, 0);
        auto* folder = new QPushButton(tr("Open folder"), row);
        Theme::setRole(folder, Role::Secondary);
        folder->setToolTip(tr("Open the export folder in Explorer"));
        folder->setEnabled(state.folderExists);
        connect(folder, &QPushButton::clicked, this, &ExportPanel::openFolderRequested);
        layout->addWidget(folder);
        layout->addStretch(1);
        files->addWide(row);
    }
    detailsColumn_->addStretch(1);
}

// Shows the last export's sentence under the plain export, or its progress line while it runs.
void ExportPanel::updatePlainStatus(const plynth::ExportReport* report, const ExportPanelState& state)
{
    if (state.exporting && !exportRunning_) {
        exportRunning_ = true;
        exportProgress_->start(tr("Export"));
        exportProgress_->setStep(tr("Starting"));
        exportProgress_->setCancel([this]() { emit cancelRequested(); });
    } else if (!state.exporting && exportRunning_) {
        exportRunning_ = false;
        exportProgress_->finish();
        exportProgress_->setCancel({});
    }
    plainStatus_->setCurrentWidget(exportRunning_ ? static_cast<QWidget*>(exportProgress_) : plainStatusLine_);

    QString text;
    Tone tone = Tone::Neutral;
    if (report == nullptr) {
        text = tr("No export yet. Press Check to run the quality checks, or Export (Ctrl+E).");
    } else if (exportBlocked(*report)) {
        const int fails = report->failCount();
        text = fails == 1 ? tr("Export blocked: 1 check failed.") : tr("Export blocked: %1 checks failed.").arg(fails);
        tone = Tone::Danger;
    } else if (!report->status.ok() && state.error.isEmpty()) {
        text = fromCore(report->status.message);
        tone = Tone::Warning;
    } else if (state.reportOutOfDate) {
        text = tr("This export was made from an older build. Export again to bring the files up to date.");
        tone = Tone::Warning;
    } else {
        const QDateTime when = QDateTime::fromSecsSinceEpoch(report->startedAt.time_since_epoch().count()).toLocalTime();
        const QString at = when.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        if (report->exported) {
            text = report->forced ? tr("Exported anyway at %1.").arg(at) : tr("Exported at %1.").arg(at);
            tone = Tone::Success;
        } else if (report->checkedOnly) {
            text = tr("Checked at %1. Nothing was written.").arg(at);
        } else {
            text = tr("Nothing was written.");
        }
    }
    plainStatusLine_->setText(text);
    Theme::setTone(plainStatusLine_, tone);
}

// Shows a step of the running export on its progress line, starting the line if the export began without a redraw.
void ExportPanel::showExportStep(const QString& step, int index, int count, int percent)
{
    if (!exportRunning_) {
        exportRunning_ = true;
        exportProgress_->start(tr("Export"));
        exportProgress_->setCancel([this]() { emit cancelRequested(); });
        plainStatus_->setCurrentWidget(exportProgress_);
    }
    exportProgress_->setStep(step, index, count, percent);
}

// Keeps one main action on the page: Build when a build is needed, else Send to Unreal when an editor is open,
// else Export. Also puts the editor's state on the Unreal Engine card.
void ExportPanel::updateMainAction()
{
    const bool buildFirst = !buildButton_.isNull();
    if (exportButton_)
        Theme::setRole(exportButton_, !buildFirst && !unreal_->sendIsMain() ? Role::Primary : Role::Secondary);
    if (unrealCard_)
        unrealCard_->setState(unreal_->statusTone(), unreal_->statusText());
}

// Saves the plain export's file settings through the guard and asks for a new review, which shows what is saved.
void ExportPanel::setPlainOptions(const plynth::PlainExportOptions& plain)
{
    const plynth::ExportEditResult result = guard_.setPlain(plynth::sessionNow(), plain);
    const bool failed = result.decision == plynth::ExportEditDecision::Allowed && !result.status.ok();
    plainError_ = failed ? fromCore(result.status.message) : QString();
    afterWrite();
}

// Adds the File format row from the export format registry, the box that puts the textures inside the file, which
// only a format that can embed offers, and the box for the distance versions (LOD groups) in the files. A format that
// always embeds shows the first box ticked and fixed. A change that was not saved says why under the row.
void ExportPanel::addFormatRow(QVBoxLayout* layout, QWidget* parent, const ExportPanelState& state)
{
    const Theme& t = Theme::instance();
    const QString tip = tr("The file the plain export writes. The same choice as \"plynth export --format\". It is "
                           "saved with the project");
    auto* formats = new QComboBox(parent);
    formats->setToolTip(tip);
    const plynth::ExportFormat* chosen = plynth::findExportFormat(state.plain.format);
    if (chosen != nullptr && chosen->id() == "fbx")
        chosen = plynth::findExportFormat("glb");
    for (const plynth::ExportFormat* format : plynth::allExportFormats()) {
        if (format->id() == "fbx")
            continue;
        formats->addItem(fromCore(std::string(format->name())), fromCore(std::string(format->id())));
        formats->setItemData(formats->count() - 1, plainToolTip(fromCore(std::string(format->description()))),
                             Qt::ToolTipRole);
        if (format == chosen)
            formats->setCurrentIndex(formats->count() - 1);
    }
    formats->setEnabled(!state.projectFolder.empty() && !state.readOnly && !state.running);
    layout->addWidget(fieldRow(parent, tr("File format"), formats, tip));

    auto* embed = new QCheckBox(tr("Textures inside the file"), parent);
    t.setText(embed, TextRole::Body);
    const bool always = chosen != nullptr && chosen->alwaysEmbeds();
    const bool can = chosen != nullptr && chosen->canEmbed();
    embed->setChecked(always || (can && state.plain.embedTextures));
    embed->setEnabled(can && !always && formats->isEnabled());
    embed->setToolTip(always ? tr("This format always holds its textures inside the file")
                      : can  ? tr("Put every texture inside the file, so the export is one file and no Textures "
                                  "folder is written. The same as \"plynth export --embed-textures\"")
                             : tr("This format cannot hold its textures inside the file"));
    layout->addWidget(fieldRow(parent, QString(), embed, embed->toolTip()));

    auto* lods = new QCheckBox(tr("Distance versions"), parent);
    t.setText(lods, TextRole::Body);
    lods->setChecked(state.plain.lods);
    lods->setEnabled(formats->isEnabled());
    lods->setToolTip(tr("Write a half and a quarter version of each mesh that is worth it into the file as an LOD "
                        "group, for engines that do not draw with Nanite. The full mesh is never changed. The same as "
                        "\"plynth export --lods\""));
    layout->addWidget(fieldRow(parent, QString(), lods, lods->toolTip()));

    connect(formats, &QComboBox::activated, this, [this, formats, embed, lods](int index) {
        plynth::PlainExportOptions plain;
        plain.format = formats->itemData(index).toString().toStdString();
        const plynth::ExportFormat* format = plynth::findExportFormat(plain.format);
        plain.embedTextures = format != nullptr && format->canEmbed() && !format->alwaysEmbeds() && embed->isChecked();
        plain.lods = lods->isChecked();
        setPlainOptions(plain);
    });
    connect(embed, &QCheckBox::clicked, this, [this, formats, lods](bool on) {
        plynth::PlainExportOptions plain;
        plain.format = formats->currentData().toString().toStdString();
        plain.embedTextures = on;
        plain.lods = lods->isChecked();
        setPlainOptions(plain);
    });
    connect(lods, &QCheckBox::clicked, this, [this, formats, embed](bool on) {
        plynth::PlainExportOptions plain;
        plain.format = formats->currentData().toString().toStdString();
        plain.embedTextures = embed->isChecked() && embed->isEnabled();
        plain.lods = on;
        setPlainOptions(plain);
    });
    if (!plainError_.isEmpty()) {
        auto* error = new QLabel(plainError_, parent);
        error->setWordWrap(true);
        t.setText(error, TextRole::Small);
        Theme::setTone(error, Tone::Danger);
        error->setToolTip(tr("Why the file format was not saved"));
        layout->addWidget(fieldRow(parent, QString(), error, error->toolTip()));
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
    InspectorSection* section =
        addSection(report.embedded ? tr("%1 file, textures inside").arg(name) : tr("%1 file").arg(name));
    section->setToolTip(tr("What common tools read from a file of this format"));
    for (const std::string& note : report.formatNotes) {
        auto* line = new QLabel(section);
        line->setTextFormat(Qt::PlainText);
        line->setText(fromCore(note));
        line->setWordWrap(true);
        t.setText(line, TextRole::Small);
        line->setToolTip(tr("What common tools read from a file of this format"));
        section->addWide(line);
    }
}

// Adds the weight of the last export: each count before and after the lossless cuts (issue 182).
void ExportPanel::addWeightReport(const plynth::ExportReport& report)
{
    if (!report.weight)
        return;
    const plynth::ExportWeight& weight = *report.weight;
    const QLocale locale;
    InspectorSection* section = addSection(tr("Weight"));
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
