#include "SetupCheckDialog.h"

#include "catalog/LibraryHost.h"
#include "dialogs/DialogParts.h"
#include "dialogs/Prompts.h"
#include "preview/GraphicsProbe.h"
#include "theme/Icons.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "update/UpdateController.h"
#include "widgets/Card.h"
#include "widgets/ProgressLine.h"
#include "widgets/StateChip.h"
#include "window/BackgroundTask.h"
#include "window/WindowWork.h"

#include <plynth/core/Library.h>
#include <plynth/core/SettingsChecks.h>
#include <plynth/core/Version.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaObject>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string_view>
#include <vector>

namespace plynth::app {

namespace {

constexpr double kMegabyte = 1024.0 * 1024.0;
constexpr int kDownloadSteps = 4;
constexpr int kSpeedEveryMs = 1000;
constexpr auto kProgressEvery = std::chrono::milliseconds(100);
constexpr long long kCannedZipBytes = 401653760;
constexpr long long kCannedDoneBytes = 168820736;

// The made up state the next dialog shows, empty for a real one.
QString& cannedDownloadName()
{
    static QString name;
    return name;
}

// A size in megabytes with one decimal.
QString megabytes(long long bytes)
{
    return QString::number(static_cast<double>(bytes) / kMegabyte, 'f', 1);
}

// The Blender series Plynth downloads, for example "5.2".
QString testedSeries()
{
    return QStringLiteral("%1.%2").arg(plynth::kTestedBlenderVersion.major).arg(plynth::kTestedBlenderVersion.minor);
}

// The offer shown in a check, shaped like one blender.org gives.
plynth::BlenderOffer cannedOffer()
{
    plynth::BlenderOffer offer;
    offer.version = {plynth::kTestedBlenderVersion.major, plynth::kTestedBlenderVersion.minor, 3};
    const std::string name = "blender-" + plynth::formatBlenderVersion(offer.version) + "-windows-x64.zip";
    offer.zipUrl = std::string(plynth::kBlenderReleaseFolder) + "Blender" + testedSeries().toStdString() + "/" + name;
    offer.zipName = name;
    offer.sha256 = std::string(64, '0');
    offer.size = static_cast<std::uint64_t>(kCannedZipBytes);
    return offer;
}

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A path for display, with a break allowed after each separator so long paths wrap.
QString displayPath(const std::filesystem::path& path)
{
    QString text = QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
    text.replace(QLatin1Char('\\'), QStringLiteral("\\​"));
    return text;
}

// The word shown for a state.
QString stateWord(plynth::CheckState state)
{
    switch (state) {
    case plynth::CheckState::Found:
        return QObject::tr("Found");
    case plynth::CheckState::Missing:
        return QObject::tr("Missing");
    case plynth::CheckState::TooOld:
        return QObject::tr("Too old");
    case plynth::CheckState::NeedsAttention:
        return QObject::tr("Needs attention");
    case plynth::CheckState::NotChecked:
        return QObject::tr("Not checked");
    }
    return QString();
}

// What a state means on its card: found is good, a required item that blocks is bad, one that wants a look is a
// warning, and an optional item that is missing or was not checked stays quiet.
Tone stateTone(const plynth::SetupItem& item)
{
    if (item.state == plynth::CheckState::Found)
        return Tone::Success;
    if (item.blocks())
        return Tone::Danger;
    if (item.state == plynth::CheckState::NeedsAttention)
        return Tone::Warning;
    return Tone::Neutral;
}

// The icon on the card of an item.
std::string_view cardIcon(const std::string& id)
{
    if (id == plynth::kCheckBlender)
        return "build";
    if (id == plynth::kCheckBlenderVersion)
        return "info";
    if (id == plynth::kCheckLibrary || id == plynth::kCheckProjects)
        return "folder";
    if (id == plynth::kCheckGraphics)
        return "view-3d";
    if (id == plynth::kCheckBlenderKit)
        return "sources";
    return "plus";
}

// A download speed in MB/s with one decimal, or in whole KB/s below one MB/s.
QString speedText(long long bytesPerSecond)
{
    if (bytesPerSecond >= 1024 * 1024)
        return QCoreApplication::translate("SetupCheckDialog", "%1 MB/s").arg(megabytes(bytesPerSecond));
    return QCoreApplication::translate("SetupCheckDialog", "%1 KB/s").arg(std::max<long long>(1, bytesPerSecond / 1024));
}

// A button on a card or in the download box. Enter never presses it by accident.
QPushButton* cardButton(Card* card, const QString& text, Role role, const QString& tip)
{
    QPushButton* button = card->addAction(text, role);
    button->setToolTip(tip);
    button->setAutoDefault(false);
    return button;
}


// How far up the list a card goes: items that block first, then ones that want a look, then the rest.
int cardRank(const plynth::SetupItem& item)
{
    if (item.blocks())
        return 0;
    if (item.state == plynth::CheckState::NeedsAttention)
        return 1;
    return 2;
}

// The cards of a report: the Blender and Blender version items become one card that shows the version, and
// the cards that fail come first. Items of the same rank keep the order core gave them.
std::vector<plynth::SetupItem> cardsToShow(const std::vector<plynth::SetupItem>& items)
{
    std::vector<plynth::SetupItem> cards;
    const plynth::SetupItem* version = nullptr;
    for (const plynth::SetupItem& item : items)
        if (item.id == plynth::kCheckBlenderVersion)
            version = &item;
    for (const plynth::SetupItem& item : items) {
        if (item.id == plynth::kCheckBlenderVersion)
            continue;
        cards.push_back(item);
        if (item.id != plynth::kCheckBlender || version == nullptr)
            continue;
        plynth::SetupItem& merged = cards.back();
        if (!version->version.empty())
            merged.version = version->version;
        if (version->state != plynth::CheckState::Found && version->state != plynth::CheckState::NotChecked) {
            merged.state = version->state;
            merged.detail = version->detail;
            merged.action = version->action;
        } else if (merged.state == plynth::CheckState::Found && version->state == plynth::CheckState::Found &&
                   !version->detail.empty()) {
            merged.detail = version->detail;
        }
    }
    std::stable_sort(cards.begin(), cards.end(),
                     [](const plynth::SetupItem& a, const plynth::SetupItem& b) { return cardRank(a) < cardRank(b); });
    return cards;
}

}

// Builds the summary, the scrolling list of rows and the two buttons, then starts the first check.
SetupCheckDialog::SetupCheckDialog(LibraryHost& host, QWidget* parent, UpdateController* updates)
    : DialogFrame(tr("Setup check"),
                  tr("What Plynth needs on this computer. Required items block Build, Export and import until they pass."),
                  parent, true),
      host_(host), updates_(updates), canned_(cannedDownloadName())
{
    const Theme& t = Theme::instance();
    setModal(true);
    if (canned_ == QStringLiteral("looking")) {
        getStep_ = GetStep::Looking;
    } else if (canned_ == QStringLiteral("question")) {
        offer_ = cannedOffer();
        getStep_ = GetStep::Question;
    } else if (canned_ == QStringLiteral("downloading") || canned_ == QStringLiteral("checking")) {
        offer_ = cannedOffer();
        progress_.stage = canned_ == QStringLiteral("checking") ? plynth::BlenderDownloadStage::Checking
                                                                : plynth::BlenderDownloadStage::Downloading;
        progress_.done = canned_ == QStringLiteral("checking") ? kCannedZipBytes : kCannedDoneBytes;
        progress_.total = kCannedZipBytes;
        getStep_ = GetStep::Downloading;
    } else if (canned_ == QStringLiteral("failed")) {
        offer_ = cannedOffer();
        showGetFailure(plynth::fail(plynth::ErrorCode::NetworkFailed,
                                    "The connection to download.blender.org was lost."), false);
    } else if (canned_ == QStringLiteral("checksum")) {
        offer_ = cannedOffer();
        showGetFailure(plynth::fail(plynth::ErrorCode::ChecksumFailed,
                                    "The SHA-256 of the download is not the one blender.org publishes."), false);
    } else if (canned_ == QStringLiteral("stopped")) {
        offer_ = cannedOffer();
        getStep_ = GetStep::Stopped;
    }

    auto* head = new QHBoxLayout();
    head->setContentsMargins(0, 0, 0, 0);
    summary_ = new StateChip(this);
    summary_->setFocusPolicy(Qt::NoFocus);
    summary_->setToolTip(tr("The result of the check"));
    head->addWidget(summary_);
    head->addStretch(1);
    QPushButton* moreSettings =
        parts::button(tr("Open settings"), Role::Ghost, tr("Open Settings to change the folders and the Blender path"), this);
    moreSettings->setAutoDefault(false);
    connect(moreSettings, &QPushButton::clicked, this, &SetupCheckDialog::settingsRequested);
    head->addWidget(moreSettings);
    content()->addLayout(head);

    // The note and the progress of a running check share one place, so nothing moves when a check starts or ends.
    top_ = new QStackedWidget(this);
    note_ = parts::hint(QString(), TextRole::Body, top_);
    note_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    note_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight);
    top_->addWidget(note_);
    checkLine_ = new ProgressLine(top_);
    top_->addWidget(checkLine_);
    top_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    content()->addWidget(top_);

    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFocusPolicy(Qt::NoFocus);
    rowsHost_ = new QWidget();
    rows_ = new QVBoxLayout(rowsHost_);
    rows_->setContentsMargins(0, 0, t.gapTight(), 0);
    rows_->setSpacing(t.gap());
    scroll_->setWidget(rowsHost_);
    parts::clearBackground(scroll_, rowsHost_);
    content()->addWidget(scroll_, 1);

    // The line for a refusal is always there, so nothing moves when one shows.
    problem_ = parts::text(QString(), TextRole::Body, this);
    Theme::setTone(problem_, Tone::Danger);
    problem_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight);
    problem_->setToolTip(tr("Why the last change was refused"));
    content()->addWidget(problem_);

    again_ = setCancel(tr("Check again"));
    again_->setToolTip(tr("Run every check again without restarting Plynth"));
    disconnect(again_, &QPushButton::clicked, this, &QDialog::reject);
    connect(again_, &QPushButton::clicked, this, &SetupCheckDialog::recheck);
    done_ = setMainAction(tr("Continue"));
    done_->setToolTip(tr("Close the setup check (Enter). When everything required is found, it will not open by itself again"));
    disconnect(done_, &QPushButton::clicked, this, &QDialog::accept);
    connect(done_, &QPushButton::clicked, this, &SetupCheckDialog::finish);

    const int room = parent != nullptr ? parent->height() - t.sectionGap() * 2 : t.windowMinHeight();
    resize(width(), std::clamp(room, t.windowMinHeight() / 2, t.windowMinHeight()));
    setMinimumWidth(width());
    recheck();
}

// Shows why the last change was refused under the cards; empty text clears the line.
void SetupCheckDialog::showProblem(const QString& text)
{
    problem_->setText(text);
}

// Stops a running check and a running download before the dialog goes away.
SetupCheckDialog::~SetupCheckDialog()
{
    stop_.request_stop();
    downloadStop_.request_stop();
    if (pickTask_ != nullptr && pickTask_->running())
        QApplication::restoreOverrideCursor();
    workers_.joinAll();
    downloadWorker_ = std::jthread();
}

// For checks only: makes the dialogs opened from now on show a made up "Get Blender for me" state.
void SetupCheckDialog::useCannedDownload(const QString& name)
{
    cannedDownloadName() = name;
}

// The made up states a check can ask for.
QStringList SetupCheckDialog::cannedDownloadNames()
{
    return {QStringLiteral("offer"),    QStringLiteral("looking"),  QStringLiteral("question"),
            QStringLiteral("downloading"), QStringLiteral("checking"), QStringLiteral("failed"),
            QStringLiteral("checksum"), QStringLiteral("stopped")};
}

// Runs the setup check on the worker thread and shows the result when it arrives.
void SetupCheckDialog::recheck()
{
    stop_.request_stop();
    stop_ = std::stop_source();
    const int generation = ++generation_;
    checking_ = true;
    updateSummary();
    const plynth::MachineSettings settings = host_.settings();
    plynth::SetupCheckOptions options;
    options.settingsExist = host_.settingsExisted();
    options.graphics = appGraphics();
    const bool canned = !canned_.isEmpty();
    if (canned) {
        // An empty path means no Blender is looked for or started, which is the made up missing Blender.
        options.blender = std::filesystem::path();
        options.probeAddons = false;
    }
    const std::stop_token token = stop_.get_token();
    // The older check was asked to stop above and is not waited for here.
    workers_.start([this, generation, settings, options, token, canned]() {
        plynth::SetupReport report = plynth::runSetupCheck(settings, options, token);
        if (canned)
            for (plynth::SetupItem& item : report.items)
                if (item.id == plynth::kCheckBlender) {
                    item.detail = "No Blender was found on this computer.";
                    item.offerDownload = true;
                }
        QMetaObject::invokeMethod(
            this,
            [this, generation, report]() {
                if (generation == generation_)
                    showReport(report);
            },
            Qt::QueuedConnection);
    });
}

// Shows a finished report.
void SetupCheckDialog::showReport(const plynth::SetupReport& report)
{
    report_ = report;
    checking_ = false;
    rebuildRows();
    updateSummary();
}

// Builds the rows again from the shown report, for a new report or a new step of "Get Blender for me".
void SetupCheckDialog::rebuildRows()
{
    if (!report_)
        return;
    getLine_ = nullptr;
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget())
            w->deleteLater();
        delete item;
    }
    for (const plynth::SetupItem& item : cardsToShow(report_->items))
        addRow(item);
    addUpdateRow();
    rows_->addStretch(1);
}

// Sets the state chip, the note or the progress line under it and the button states.
void SetupCheckDialog::updateSummary()
{
    // A check during a download could see a half unpacked copy, so it waits.
    again_->setEnabled(!checking_ && !downloadBusy());
    if (checking_ || !report_) {
        // Core's check reports no steps, so the line names the stage and shows a moving bar.
        summary_->setState(Tone::Working, tr("Checking"), true);
        if (!checkLineRuns_) {
            checkLine_->start();
            checkLineRuns_ = true;
        }
        checkLine_->setStep(tr("Looking for Blender, BlenderKit, the folders and the graphics"));
        top_->setCurrentWidget(checkLine_);
        return;
    }
    if (checkLineRuns_) {
        checkLine_->finish();
        checkLineRuns_ = false;
    }
    top_->setCurrentWidget(note_);
    long long blocking = 0;
    for (const plynth::SetupItem& item : report_->items)
        if (item.blocks())
            ++blocking;
    if (blocking == 0)
        summary_->setState(Tone::Success, tr("Ready"));
    else
        summary_->setState(Tone::Danger, blocking == 1 ? tr("1 item needs you") : tr("%1 items need you").arg(blocking));
    QString note;
    if (report_->firstRun)
        note = tr("This is the first run. Choose or create the folders, then press Continue.");
    else if (report_->updated)
        note = tr("Plynth was updated. Check that everything still works, then press Continue.");
    else if (blocking == 0)
        note = tr("Everything Plynth needs is here.");
    if (!getDone_.isEmpty())
        note += (note.isEmpty() ? QString() : QStringLiteral(" ")) + getDone_;
    note_->setText(note);
}

// Adds the card of one item: its name and state, what was found, and the actions that fix it. The action that
// fixes a missing item is the last one, at the right; the others are quiet.
void SetupCheckDialog::addRow(const plynth::SetupItem& item)
{
    const Theme& t = Theme::instance();
    auto* card = new Card(rowsHost_);
    card->setToolTip(plainToolTip(fromCore(item.name)));
    card->setTitle(fromCore(item.name) + (item.required ? QString() : tr(" (optional)")), cardIcon(item.id));
    card->setState(stateTone(item), stateWord(item.state));
    QVBoxLayout* box = card->body();
    const bool needsFix = item.state != plynth::CheckState::Found;
    const Role fixRole = needsFix ? Role::Secondary : Role::Ghost;

    QString facts = fromCore(item.version);
    if (!item.path.empty())
        facts += (facts.isEmpty() ? QString() : QStringLiteral("   ")) + displayPath(item.path);
    if (!facts.isEmpty()) {
        QLabel* mono = parts::text(facts, TextRole::Mono, card);
        mono->setToolTip(tr("The version and the place that was found"));
        box->addWidget(mono);
    }
    if (!item.detail.empty())
        box->addWidget(parts::text(fromCore(item.detail), TextRole::Small, card));
    if (!item.action.empty())
        box->addWidget(parts::text(fromCore(item.action), TextRole::Small, card));
    if (!item.affects.empty()) {
        QStringList affects;
        for (const std::string& what : item.affects)
            affects << fromCore(what);
        box->addWidget(parts::text(tr("Stays off without it: %1").arg(affects.join(QStringLiteral(", "))),
                                   TextRole::Small, card));
    }

    if (item.id == plynth::kCheckBlender) {
        if (report_ && !report_->blenderInstalls.empty()) {
            auto* combo = new QComboBox(card);
            combo->setFont(t.font(TextRole::Mono));
            combo->setStyle(t.controlStyle());
            combo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            combo->setToolTip(tr("Every Blender found on this computer. Pick the one Plynth should use"));
            for (std::size_t i = 0; i < report_->blenderInstalls.size(); ++i) {
                const plynth::BlenderInstall& install = report_->blenderInstalls[i];
                const QString version = install.version ? fromCore(plynth::formatBlenderVersion(*install.version))
                                                        : tr("unknown");
                QString label = version;
                for (std::size_t other = 0; other < report_->blenderInstalls.size(); ++other) {
                    const plynth::BlenderInstall& again = report_->blenderInstalls[other];
                    if (other != i && again.version == install.version) {
                        label += QStringLiteral("  (%1)").arg(
                            QString::fromStdWString(install.executable.parent_path().filename().wstring()));
                        break;
                    }
                }
                combo->addItem(label + (install.usable() ? QString() : tr("  cannot be used")),
                               QString::fromStdWString(install.executable.wstring()));
                combo->setItemData(static_cast<int>(i), plainToolTip(displayPath(install.executable)), Qt::ToolTipRole);
            }
            if (report_->selectedBlender)
                combo->setCurrentIndex(static_cast<int>(*report_->selectedBlender));
            connect(combo, &QComboBox::activated, this, [this, combo](int index) {
                pickBlender(std::filesystem::path(combo->itemData(index).toString().toStdWString()));
            });
            box->addWidget(combo);
        }
        const bool offersGet = item.offerDownload && getStep_ == GetStep::Idle;
        QPushButton* page = cardButton(card, tr("Get Blender"), Role::Ghost,
                                       tr("Open the official Blender download page in your browser"));
        page->setIcon(icon("external"));
        connect(page, &QPushButton::clicked, this,
                [this]() { openLink(QString::fromUtf8(plynth::kBlenderDownloadUrl.data())); });
        connect(cardButton(card, tr("Browse"), offersGet ? Role::Ghost : fixRole, tr("Pick blender.exe by hand")),
                &QPushButton::clicked, this, &SetupCheckDialog::browseBlender);
        if (offersGet) {
            QPushButton* getForMe = cardButton(
                card, tr("Get Blender for me"), Role::Secondary,
                tr("Download the official portable Blender %1 from blender.org after asking you, check it and use it")
                    .arg(testedSeries()));
            connect(getForMe, &QPushButton::clicked, this, &SetupCheckDialog::lookForOffer);
        }
    } else if (item.id == plynth::kCheckLibrary || item.id == plynth::kCheckProjects) {
        const bool library = item.id == plynth::kCheckLibrary;
        const bool canCreate = item.state == plynth::CheckState::Missing;
        connect(cardButton(card, tr("Choose folder"), canCreate ? Role::Ghost : fixRole,
                           library ? tr("Choose the folder that holds the library")
                                   : tr("Choose the folder for your projects")),
                &QPushButton::clicked, this, [this, library]() { chooseFolder(library); });
        if (canCreate)
            connect(cardButton(card, tr("Create"), Role::Secondary,
                               library ? tr("Create the library folder and its databases")
                                       : tr("Create the projects folder")),
                    &QPushButton::clicked, this, [this, library]() { createFolder(library); });
    } else if (!item.link.empty()) {
        const QString link = fromCore(item.link);
        QPushButton* open = cardButton(card, tr("Open page"), fixRole, tr("Open the official page in your browser"));
        open->setIcon(icon("external"));
        connect(open, &QPushButton::clicked, this, [this, link]() { openLink(link); });
    }
    if (item.id == plynth::kCheckBlender && item.offerDownload && getStep_ != GetStep::Idle)
        addDownloadPanel(box, card);
    rows_->addWidget(card);
}

// Adds "Get Blender for me" under the Blender facts: the question, the progress line or the result, with its own
// two buttons at the right.
void SetupCheckDialog::addDownloadPanel(QVBoxLayout* box, QWidget* row)
{
    const Theme& t = Theme::instance();
    auto* panel = new QWidget(row);
    auto* inner = new QVBoxLayout(panel);
    inner->setContentsMargins(0, t.gapTight(), 0, 0);
    inner->setSpacing(t.gapTight());

    const QString version = offer_ ? fromCore(plynth::formatBlenderVersion(offer_->version)) : testedSeries();
    const auto addTitle = [&](const QString& text, Tone tone) {
        QLabel* title = parts::text(text, TextRole::Label, panel);
        Theme::setTone(title, tone);
        inner->addWidget(title);
    };
    const auto addSmall = [&](const QString& text, TextRole role) {
        QLabel* label = parts::text(text, role, panel);
        inner->addWidget(label);
        return label;
    };
    const auto addLine = [&](const QString& title) {
        auto* line = new ProgressLine(panel);
        line->start(title);
        line->setCancel([this]() { stopDownload(); });
        inner->addWidget(line);
        return line;
    };

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(t.gapTight());
    buttons->addStretch(1);
    const auto addNotNow = [&]() {
        QPushButton* notNow = parts::button(tr("Not now"), Role::Ghost, tr("Close this box. Nothing is downloaded"), panel);
        buttons->addWidget(notNow);
        connect(notNow, &QPushButton::clicked, this, [this]() { setGetStep(GetStep::Idle); });
    };
    const auto addTryAgain = [&]() {
        QPushButton* again = parts::button(tr("Try again"), Role::Secondary,
                                           tr("Ask blender.org again for the newest Blender %1").arg(testedSeries()), panel);
        buttons->addWidget(again);
        connect(again, &QPushButton::clicked, this, &SetupCheckDialog::lookForOffer);
    };

    getLine_ = nullptr;
    switch (getStep_) {
    case GetStep::Idle:
        break;
    case GetStep::Looking:
        addLine(tr("Get Blender"))->setStep(tr("Asking blender.org for the newest Blender %1").arg(testedSeries()));
        break;
    case GetStep::Question: {
        addTitle(tr("Download Blender %1 from blender.org?").arg(version), Tone::Neutral);
        QString facts = offer_ ? fromCore(offer_->zipName) : QString();
        facts += QStringLiteral("   ") + (offer_ && offer_->size > 0 ? tr("%1 MB").arg(megabytes(static_cast<long long>(offer_->size)))
                                                                    : tr("size not given"));
        facts += QStringLiteral("   ") + QString::fromUtf8(plynth::kBlenderDownloadHost.data());
        addSmall(facts, TextRole::Mono)->setToolTip(tr("The file, its download size and the server it comes from"));
        addSmall(tr("This is the official portable Blender for Windows. Plynth checks the download against the "
                    "SHA-256 checksum blender.org publishes, unpacks it into %1 and selects it in the settings. "
                    "Nothing else on this computer changes.")
                     .arg(displayPath(plynth::downloadedBlenderRoot())),
                 TextRole::Small);
        addNotNow();
        QPushButton* download = parts::button(tr("Download"), Role::Secondary,
                                              tr("Download Blender %1 from blender.org, check it and use it").arg(version),
                                              panel);
        buttons->addWidget(download);
        connect(download, &QPushButton::clicked, this, &SetupCheckDialog::startDownload);
        break;
    }
    case GetStep::Downloading:
        getLine_ = addLine(tr("Blender %1").arg(version));
        refreshProgress();
        break;
    case GetStep::Failed:
        addTitle(getProblem_, Tone::Danger);
        if (!getDetail_.isEmpty())
            addSmall(getDetail_, TextRole::Small);
        addSmall(tr("You can try again, use Get Blender to install it yourself, or use Browse to pick blender.exe."),
                 TextRole::Small);
        addNotNow();
        addTryAgain();
        break;
    case GetStep::Stopped:
        addTitle(tr("The download was stopped. Nothing was kept."), Tone::Neutral);
        addNotNow();
        addTryAgain();
        break;
    }
    inner->addLayout(buttons);
    box->addWidget(panel);
}

// Moves "Get Blender for me" to another step and shows it.
void SetupCheckDialog::setGetStep(GetStep step)
{
    getStep_ = step;
    if (again_ == nullptr)
        return;
    rebuildRows();
    updateSummary();
}

// Asks blender.org for the newest portable Blender of the tested series on the download thread.
void SetupCheckDialog::lookForOffer()
{
    if (downloadBusy())
        return;
    getDone_.clear();
    if (!canned_.isEmpty()) {
        offer_ = cannedOffer();
        setGetStep(GetStep::Question);
        return;
    }
    downloadStop_ = std::stop_source();
    const std::stop_token token = downloadStop_.get_token();
    setGetStep(GetStep::Looking);
    downloadWorker_ = std::jthread([this, token]() {
        plynth::BlenderOfferCheck check = plynth::findBlenderOffer(token);
        QMetaObject::invokeMethod(this, [this, check]() { offerFound(check); }, Qt::QueuedConnection);
    });
}

// Shows the question when blender.org named a Blender, or why it did not.
void SetupCheckDialog::offerFound(const plynth::BlenderOfferCheck& check)
{
    if (getStep_ != GetStep::Looking)
        return;
    if (check.status.code == plynth::ErrorCode::Cancelled || downloadStop_.stop_requested()) {
        setGetStep(GetStep::Idle);
        return;
    }
    if (!check.status.ok() || !check.offer) {
        showGetFailure(check.status.ok() ? plynth::fail(plynth::ErrorCode::NetworkFailed,
                                                        "blender.org lists no portable Blender for Windows.")
                                         : check.status,
                       true);
        return;
    }
    offer_ = check.offer;
    setGetStep(GetStep::Question);
}

// Downloads, checks and unpacks the offer on the download thread, passing on its progress.
void SetupCheckDialog::startDownload()
{
    if (downloadBusy() || !offer_)
        return;
    getDone_.clear();
    progress_ = plynth::BlenderDownloadProgress();
    progress_.total = static_cast<long long>(offer_->size);
    speedClock_.invalidate();
    speedBytes_ = 0;
    speed_ = 0;
    if (!canned_.isEmpty()) {
        progress_.done = kCannedDoneBytes;
        setGetStep(GetStep::Downloading);
        return;
    }
    downloadStop_ = std::stop_source();
    const std::stop_token token = downloadStop_.get_token();
    setGetStep(GetStep::Downloading);
    const plynth::BlenderOffer offer = *offer_;
    downloadWorker_ = std::jthread([this, offer, token]() {
        std::optional<plynth::BlenderDownloadStage> lastStage;
        std::chrono::steady_clock::time_point lastPost;
        // Passes on a new stage at once and the bytes at most ten times a second.
        const auto onProgress = [&](const plynth::BlenderDownloadProgress& progress) {
            const auto now = std::chrono::steady_clock::now();
            if (lastStage == progress.stage && now - lastPost < kProgressEvery)
                return;
            lastStage = progress.stage;
            lastPost = now;
            QMetaObject::invokeMethod(this, [this, progress]() { showDownloadProgress(progress); }, Qt::QueuedConnection);
        };
        plynth::BlenderDownload result = plynth::downloadBlender(offer, onProgress, token);
        QMetaObject::invokeMethod(this, [this, result]() { downloadFinished(result); }, Qt::QueuedConnection);
    });
}

// Stops asking blender.org or stops the download. The download thread then reports that it stopped.
void SetupCheckDialog::stopDownload()
{
    if (!canned_.isEmpty()) {
        setGetStep(getStep_ == GetStep::Looking ? GetStep::Idle : GetStep::Stopped);
        return;
    }
    downloadStop_.request_stop();
}

// Takes new progress from the download thread and works out the speed about once a second.
void SetupCheckDialog::showDownloadProgress(const plynth::BlenderDownloadProgress& progress)
{
    if (getStep_ != GetStep::Downloading)
        return;
    if (progress.stage == plynth::BlenderDownloadStage::Downloading) {
        if (!speedClock_.isValid()) {
            speedClock_.start();
            speedBytes_ = progress.done;
        } else if (speedClock_.elapsed() >= kSpeedEveryMs) {
            speed_ = std::max(0LL, (progress.done - speedBytes_) * 1000 / speedClock_.elapsed());
            speedBytes_ = progress.done;
            speedClock_.restart();
        }
    }
    progress_ = progress;
    refreshProgress();
}

// Shows the step of the download in its progress line: megabytes, speed, the server and the percent while it
// downloads, then the name of each later step, always with its number of the four.
void SetupCheckDialog::refreshProgress()
{
    if (!getLine_)
        return;
    QString text;
    int index = 1;
    int percent = -1;
    switch (progress_.stage) {
    case plynth::BlenderDownloadStage::Downloading:
        text = progress_.total > 0
                   ? tr("%1 of %2 MB").arg(megabytes(progress_.done), megabytes(progress_.total))
                   : tr("%1 MB").arg(megabytes(progress_.done));
        if (speed_ > 0)
            text += QStringLiteral(", ") + speedText(speed_);
        text += QStringLiteral(", ") +
                tr("from %1").arg(QString::fromUtf8(plynth::kBlenderDownloadHost.data(),
                                                    static_cast<qsizetype>(plynth::kBlenderDownloadHost.size())));
        if (progress_.total > 0)
            percent = static_cast<int>(std::clamp(progress_.done * 100 / progress_.total, 0LL, 100LL));
        break;
    case plynth::BlenderDownloadStage::Checking:
        index = 2;
        text = tr("Checking it against the SHA-256 checksum blender.org publishes");
        break;
    case plynth::BlenderDownloadStage::Unpacking:
        index = 3;
        text = tr("Unpacking it into the Plynth Blender folder");
        break;
    case plynth::BlenderDownloadStage::Inspecting:
        index = 4;
        text = tr("Starting it once to read its version");
        break;
    }
    getLine_->setStep(text, index, kDownloadSteps, percent);
}

// Selects the new Blender in the settings and checks again, or says why the download failed.
void SetupCheckDialog::downloadFinished(const plynth::BlenderDownload& result)
{
    if (getStep_ != GetStep::Downloading)
        return;
    if (result.status.code == plynth::ErrorCode::Cancelled || (!result.status.ok() && downloadStop_.stop_requested())) {
        setGetStep(GetStep::Stopped);
        return;
    }
    if (!result.status.ok() || !result.install || !result.install->usable()) {
        plynth::Status status = result.status;
        if (status.ok())
            status = result.install ? result.install->status
                                    : plynth::fail(plynth::ErrorCode::BlenderFailed, "No Blender came out of the download.");
        if (status.ok())
            status = plynth::fail(plynth::ErrorCode::BlenderFailed, "The downloaded Blender cannot be used.");
        showGetFailure(status, false);
        return;
    }
    const plynth::BlenderInstall install = *result.install;
    const QString version = install.version ? fromCore(plynth::formatBlenderVersion(*install.version)) : QString();
    offer_.reset();
    getStep_ = GetStep::Idle;
    const plynth::Status saved = host_.apply([chosen = install.executable](plynth::MachineSettings& s) { s.blender = chosen; });
    if (saved.ok()) {
        getDone_ = tr("Blender %1 was downloaded from blender.org, matched its checksum and is now the Blender Plynth uses.")
                       .arg(version);
        showProblem(QString());
    } else {
        getDone_.clear();
        showProblem(tr("Blender %1 was downloaded to %2 but could not be selected: %3")
                        .arg(version, displayPath(install.executable), fromCore(saved.message)));
    }
    recheck();
}

// Says why "Get Blender for me" failed, in words for the kind of failure.
void SetupCheckDialog::showGetFailure(const plynth::Status& status, bool whileLooking)
{
    QString title;
    switch (status.code) {
    case plynth::ErrorCode::ChecksumFailed:
        title = tr("The download did not match the checksum blender.org publishes, so it was deleted. Nothing was installed.");
        break;
    case plynth::ErrorCode::CannotWrite:
        title = tr("Blender could not be saved on this computer. Check the free space, then try again.");
        break;
    case plynth::ErrorCode::BadFile:
        title = tr("The downloaded file could not be used, so it was deleted. Nothing was installed.");
        break;
    case plynth::ErrorCode::BlenderFailed:
        title = tr("The downloaded Blender did not start.");
        break;
    case plynth::ErrorCode::NetworkFailed:
        title = whileLooking ? tr("Plynth could not read the list of Blender downloads on blender.org. Check the "
                                  "internet connection, then try again.")
                             : tr("The download from blender.org failed. Nothing was installed. Check the internet "
                                  "connection, then try again.");
        break;
    default:
        title = tr("Getting Blender failed. Nothing was installed.");
        break;
    }
    getProblem_ = title;
    getDetail_ = fromCore(status.message);
    setGetStep(GetStep::Failed);
}

// Adds the card with the switch "Check for updates at start". It never blocks anything.
void SetupCheckDialog::addUpdateRow()
{
    if (updates_ == nullptr)
        return;
    const Theme& t = Theme::instance();
    auto* card = new Card(rowsHost_);
    card->setTitle(tr("Updates (optional)"), "info");
    const bool on = updates_->checkAtStart();
    card->setState(on ? Tone::Success : Tone::Neutral, on ? tr("On") : tr("Off"));
    QVBoxLayout* box = card->body();

    box->addWidget(parts::text(tr("Once per start, Plynth asks GitHub whether a newer signed release exists and shows a "
                                  "notice. GitHub sees your IP address and the time. Nothing about you, this computer "
                                  "or your projects is sent. Updating always waits for you."),
                               TextRole::Small, card));
    if (!updates_->installed())
        box->addWidget(parts::text(tr("This copy of Plynth was not installed, so it never checks. The switch is kept "
                                      "for an installed copy."),
                                   TextRole::Small, card));

    auto* check = new QCheckBox(tr("Check for updates at start"), card);
    check->setStyle(t.controlStyle());
    check->setChecked(on);
    check->setToolTip(tr("Once per start, ask GitHub for a newer signed release and show a notice"));
    connect(check, &QCheckBox::toggled, this, [this, card](bool checked) {
        const plynth::Status status = updates_->setCheckAtStart(checked);
        showProblem(status.ok() ? QString() : fromCore(status.message));
        const bool now = updates_->checkAtStart();
        card->setState(now ? Tone::Success : Tone::Neutral, now ? tr("On") : tr("Off"));
    });
    box->addWidget(check);
    rows_->addWidget(card);
}

// Saves new settings, shows a refusal, and checks again.
void SetupCheckDialog::applySettings(const std::function<void(plynth::MachineSettings&)>& change)
{
    const plynth::Status status = host_.apply(change);
    showProblem(status.ok() ? QString() : fromCore(status.message));
    recheck();
}

// Shows why a picked value was refused. True when it passed.
bool SetupCheckDialog::acceptChoice(const plynth::Status& status)
{
    showProblem(status.ok() ? QString() : fromCore(status.message));
    return status.ok();
}

// Checks a library folder as "plynth settings set library" does. A folder that is not a library can be made
// into one after asking, and is then checked again.
bool SetupCheckDialog::checkLibraryFolder(const std::filesystem::path& folder)
{
    plynth::Status status = plynth::checkLibraryChoice(folder);
    if (status.code == plynth::ErrorCode::NoLibrary) {
        if (!parts::confirmAction(this, tr("Choose the library folder"),
                                  fromCore(status.message) + QLatin1Char(' ') + tr("Make a new library in this folder?"),
                                  tr("Make library"), tr("Make the library folders and databases in this folder (Enter)"))) {
            acceptChoice(status);
            return false;
        }
        status = plynth::initLibrary(folder);
        if (status.ok())
            status = plynth::checkLibraryChoice(folder);
    }
    return acceptChoice(status);
}

// Checks a picked blender.exe as "plynth settings set blender" does, and saves it when it can be used.
// Blender is started once to read its version, on a worker thread so the dialog stays usable; the progress line
// at the top says so meanwhile.
void SetupCheckDialog::pickBlender(const std::filesystem::path& file)
{
    if (pickTask_ == nullptr)
        pickTask_ = new BackgroundTask(windowWork(), tr("Blender check"), this);
    if (pickTask_->running())
        return;
    auto check = std::make_shared<plynth::BlenderPickCheck>();
    connect(
        pickTask_, &BackgroundTask::finished, this,
        [this, file, check](const QVariant& done, bool cancelled) {
            QApplication::restoreOverrideCursor();
            if (cancelled || !done.toBool()) {
                updateSummary();
                return;
            }
            if (!acceptChoice(check->status)) {
                // Shows the Blender in use again in the list.
                recheck();
                return;
            }
            applySettings([file](plynth::MachineSettings& s) { s.blender = file; });
        },
        Qt::SingleShotConnection);
    QApplication::setOverrideCursor(Qt::BusyCursor);
    // The same line as a running check, in the same place, while Blender starts.
    summary_->setState(Tone::Working, tr("Checking"), true);
    if (!checkLineRuns_) {
        checkLine_->start();
        checkLineRuns_ = true;
    }
    checkLine_->setStep(tr("Starting the picked Blender once to read its version"));
    top_->setCurrentWidget(checkLine_);
    pickTask_->start([file, check](std::stop_token, const std::function<void(const QString&, int)>&) {
        *check = plynth::checkBlenderChoice(file);
        return QVariant(true);
    });
}

// Asks for a folder and makes it the library or the projects folder.
void SetupCheckDialog::chooseFolder(bool library)
{
    plynth::MachineSettings s = host_.settings();
    const std::optional<std::filesystem::path>& current = library ? s.library : s.projects;
    const std::filesystem::path suggested = library ? plynth::defaultLibraryFolder() : plynth::defaultProjectsFolder();
    QString start = QString::fromStdWString((current ? *current : suggested).wstring());
    while (!start.isEmpty() && !QDir(start).exists())
        start = QFileInfo(start).absolutePath() == start ? QString() : QFileInfo(start).absolutePath();
    const QString folder = QFileDialog::getExistingDirectory(
        this, library ? tr("Choose the library folder") : tr("Choose the projects folder"), start);
    if (folder.isEmpty())
        return;
    const std::filesystem::path chosen = std::filesystem::absolute(std::filesystem::path(folder.toStdWString()));
    if (library ? !checkLibraryFolder(chosen) : !acceptChoice(plynth::checkProjectsChoice(chosen)))
        return;
    applySettings([library, chosen](plynth::MachineSettings& settings) {
        (library ? settings.library : settings.projects) = chosen;
    });
}

// Creates the library or projects folder named in the settings, or the suggested one on first run.
void SetupCheckDialog::createFolder(bool library)
{
    plynth::MachineSettings s = host_.settings();
    std::optional<std::filesystem::path>& target = library ? s.library : s.projects;
    if (!target)
        target = library ? plynth::defaultLibraryFolder() : plynth::defaultProjectsFolder();
    plynth::Status status;
    if (library) {
        status = plynth::initLibrary(*target);
    } else {
        std::error_code error;
        std::filesystem::create_directories(*target, error);
        if (error)
            status = plynth::fail(plynth::ErrorCode::CannotWrite, "The folder could not be created: " + error.message());
    }
    if (status.ok())
        status = library ? plynth::checkLibraryChoice(*target) : plynth::checkProjectsChoice(*target);
    if (!acceptChoice(status))
        return;
    applySettings([library, folder = *target](plynth::MachineSettings& settings) {
        (library ? settings.library : settings.projects) = folder;
    });
}

// Asks for blender.exe and makes it the chosen Blender.
void SetupCheckDialog::browseBlender()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Choose blender.exe"), QString(),
                                                      tr("Blender (blender.exe);;Programs (*.exe)"));
    if (file.isEmpty())
        return;
    pickBlender(std::filesystem::absolute(std::filesystem::path(file.toStdWString())));
}

// Saves the version that passed when everything required is found, then closes.
void SetupCheckDialog::finish()
{
    if (ready()) {
        const plynth::Status status = host_.apply(
            [](plynth::MachineSettings& s) { s.setupCheckedVersion = std::string(plynth::version()); });
        if (!status.ok()) {
            showProblem(fromCore(status.message));
            return;
        }
    }
    accept();
}

// Opens an official page in the browser.
void SetupCheckDialog::openLink(const QString& link)
{
    QDesktopServices::openUrl(QUrl(link));
}

}

namespace plynth::app {

// For checks only: scrolls the list until the row whose title starts with this text is in view.
void SetupCheckDialog::scrollToItem(const QString& title)
{
    const QList<QLabel*> labels = rowsHost_->findChildren<QLabel*>();
    for (QLabel* label : labels)
        if (label->text().startsWith(title)) {
            scroll_->ensureWidgetVisible(label);
            return;
        }
}

}
