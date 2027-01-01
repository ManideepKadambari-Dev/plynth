#include "LighterCompare.h"

#include "catalog/CatalogLook.h"
#include "dialogs/Prompts.h"
#include "optimize/DisplayScene.h"
#include "optimize/LighterDetail.h"
#include "preview/GraphicsProbe.h"
#include "preview/ModelView.h"
#include "theme/Theme.h"
#include "theme/WheelGuard.h"
#include "widgets/ProgressLine.h"
#include "window/BackgroundTask.h"
#include "window/WindowWork.h"

// Qt gives the word slots its own meaning, which this header uses as a name.
#pragma push_macro("slots")
#undef slots
#include <plynth/core/native/LibraryGlb.h>
#pragma pop_macro("slots")

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <stop_token>
#include <utility>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString shortText(long long count)
{
    return fromCore(shortCount(count));
}

QString millimetres(double value)
{
    return QObject::tr("%1 mm").arg(value, 0, 'f', 2);
}

}

// Builds the window, shows what is known about the copy and starts reading the models.
LighterCompare::LighterCompare(const plynth::LibraryPaths& library, const plynth::AssetRecord& record, QWidget* parent)
    : DialogFrame(tr("Lighter copy of %1").arg(fromCore(record.name)),
                  tr("Make a copy with fewer triangles and compare it with the original. The original always stays in the "
                     "library, and nothing changes until you press Use lighter copy."),
                  parent, true),
      library_(library.root), folder_(record.folder), assetId_(record.id), id_(fromCore(record.id)),
      name_(fromCore(record.name)), recordTriangles_(record.triangles)
{
    const Theme& t = Theme::instance();
    setModal(false);
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(t.gap());
    grid->setVerticalSpacing(t.unit());
    grid->setRowStretch(2, 1);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    buildSide(original_, grid, 0, tr("Original"), tr("The model as it was imported"));
    buildSide(copy_, grid, 1, tr("Lighter copy"), tr("The copy with fewer triangles. Materials and textures stay the same"));
    link(original_, copy_);
    link(copy_, original_);
    content()->addLayout(grid, 1);

    auto* row = new QHBoxLayout();
    row->setSpacing(t.gap());
    wireframe_ = new QCheckBox(tr("Wireframe"), this);
    wireframe_->setStyle(t.controlStyle());
    wireframe_->setToolTip(tr("Show the edges of the triangles on both models instead of their materials"));
    connect(wireframe_, &QCheckBox::toggled, this, [this](bool on) {
        for (Side* side : {&original_, &copy_})
            if (side->view != nullptr)
                side->view->setWireframe(on);
    });
    row->addWidget(wireframe_);
    row->addSpacing(t.gap());
    const QString detailTip = tr("How close the copy stays to the original. To the right it keeps more detail and more "
                                 "triangles. The number is how far the surface may move");
    QLabel* detailName = quietLabel(tr("Detail"), TextRole::Label, this);
    detailName->setToolTip(detailTip);
    row->addWidget(detailName);
    detail_ = new QSlider(Qt::Horizontal, this);
    detail_->setStyle(t.controlStyle());
    detail_->setRange(0, kDetailMost);
    detail_->setPageStep(10);
    detail_->setToolTip(detailTip);
    detail_->setAccessibleName(tr("Detail"));
    WheelGuard::guard(detail_);
    row->addWidget(detail_, 1);
    limit_ = textLabel(QString(), TextRole::Mono, this);
    limit_->setToolTip(detailTip);
    limit_->setMinimumWidth(limit_->fontMetrics().horizontalAdvance(millimetres(8.88)));
    row->addWidget(limit_);
    make_ = new QPushButton(tr("Make"), this);
    Theme::setRole(make_, Role::Secondary);
    make_->setAutoDefault(false);
    connect(make_, &QPushButton::clicked, this, &LighterCompare::make);
    row->addWidget(make_);
    content()->addLayout(row);
    connect(detail_, &QSlider::valueChanged, this, &LighterCompare::updateDetail);

    state_ = new QStackedWidget(this);
    text_ = textLabel(QString(), TextRole::Small, state_);
    text_->setWordWrap(true);
    text_->setMinimumHeight(2 * t.textStyle(TextRole::Small).lineHeight);
    text_->setToolTip(tr("What is known about the lighter copy"));
    progress_ = new ProgressLine(state_);
    state_->addWidget(text_);
    state_->addWidget(progress_);
    state_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    content()->addWidget(state_);

    use_ = setMainAction(tr("Use lighter copy"));
    keep_ = setCancel(tr("Keep original"));
    back_ = setSecondaryAction(tr("Go back to original"));
    back_->setToolTip(tr("Use the original in builds, exports, sends and the 3D view again. The copy stays, so you can choose it later"));
    connect(back_, &QPushButton::clicked, this, [this]() { choose(false); });

    maker_ = new BackgroundTask(windowWork(), tr("Make a lighter copy"), this);
    connect(maker_, &BackgroundTask::progress, this,
            [this](const QString& text, int percent) { progress_->setStep(text, 0, 0, percent); });
    connect(maker_, &BackgroundTask::finished, this,
            [this](const QVariant& result, bool cancelled) { made(cancelled, result.isValid()); });
    chooser_ = new BackgroundTask(nullptr, tr("Choose the model of an asset"), this);
    connect(chooser_, &BackgroundTask::finished, this, [this](const QVariant& result, bool) {
        const plynth::Status status =
            result.isValid() ? *chosen_ : plynth::fail(plynth::ErrorCode::CannotWrite, "The choice could not be saved.");
        takeInfo(plynth::lighterInfo(library_, assetId_));
        if (closing_) {
            leaveWhenIdle();
        } else if (status.ok()) {
            closeNow();
        } else {
            say(tr("Nothing was changed. %1").arg(fromCore(status.message)), Tone::Danger);
        }
    });

    const plynth::LighterInfo info = plynth::lighterInfo(library_, assetId_);
    inUse_ = info.state == plynth::LighterState::Accepted;
    detail_->setValue(info.state == plynth::LighterState::None ? kDetailDefault : detailForSettings(info.settings));
    updateDetail();
    takeInfo(info);

    const QSize room = parentWidget() != nullptr ? parentWidget()->screen()->availableGeometry().size()
                                                 : screen()->availableGeometry().size();
    resize(std::min(t.toolWindowWidth(), room.width() - 2 * t.dialogMargin()),
           std::min(t.toolWindowHeight(), room.height() - 2 * t.dialogMargin()));

    original_.file = folder_ / std::filesystem::path(plynth::kAssetGlbFileName);
    read(original_, tr("Reading the original"));
    loadCopy();
}

// Builds one half: the heading, the numbers, the model and the line that says when the view is not the full model.
void LighterCompare::buildSide(Side& side, QGridLayout* grid, int column, const QString& heading, const QString& tip)
{
    const Theme& t = Theme::instance();
    QLabel* title = textLabel(heading, TextRole::Heading, this);
    title->setToolTip(tip);
    grid->addWidget(title, 0, column);
    side.facts = quietElided(TextRole::Mono, this);
    side.facts->setToolTip(tr("How many triangles the file has and how large it is on disk"));
    grid->addWidget(side.facts, 1, column);
    if (appGraphics().ok) {
        side.view = new ModelView(true, false, this);
        side.view->setMinimumSize(t.thumbnailLarge(), t.unit() * 50);
        side.view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        side.view->setToolTip(tr("Drag to orbit, middle button to pan, wheel to zoom, F to frame. Both models move together"));
        grid->addWidget(side.view, 2, column);
    } else {
        QLabel* none = quietLabel(tr("The 3D view is not available on this PC. The numbers still show."), TextRole::Body, this);
        none->setWordWrap(true);
        none->setAlignment(Qt::AlignCenter);
        grid->addWidget(none, 2, column);
    }
    side.note = textLabel(QString(), TextRole::Small, this);
    side.note->setWordWrap(true);
    side.note->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    side.note->setMinimumHeight(2 * t.textStyle(TextRole::Small).lineHeight);
    side.note->setToolTip(tr("Says when the view cannot show every triangle of the file"));
    Theme::setTone(side.note, Tone::Warning);
    grid->addWidget(side.note, 3, column);
    side.reader = new BackgroundTask(nullptr, tr("Read an asset"), this);
    connect(side.reader, &BackgroundTask::finished, this,
            [this, &side](const QVariant&, bool cancelled) { showRead(side, cancelled); });
}

// Lets one view take every camera move of the other.
void LighterCompare::link(Side& from, Side& to)
{
    if (from.view == nullptr || to.view == nullptr)
        return;
    connect(from.view, &ModelView::orbitChanged, this, [this, &from, &to]() {
        if (!syncing_ && from.shown)
            to.view->followOrbit(from.view->orbit());
    });
}

// Starts reading the file of a side on a worker thread.
void LighterCompare::read(Side& side, const QString& text)
{
    if (side.view == nullptr)
        return;
    side.shown = false;
    side.note->clear();
    side.view->clearModel(QString());
    side.view->setLoadingText(text);
    if (side.reader->running()) {
        side.again = true;
        side.reader->cancel();
        return;
    }
    side.load = std::make_shared<DisplayLoad>();
    DisplayOptions options;
    options.mostTriangles = kMostComparedTriangles;
    options.textureCache = assetViewCache(folder_);
    options.graphicsMemory = graphicsMemoryBytes() / 2;
    side.reader->start([load = side.load, file = side.file, options](std::stop_token stop,
                                                                     const std::function<void(const QString&, int)>&) {
        *load = loadDisplayScene(file, options, stop);
        return QVariant(true);
    });
}

// Shows a model that was read, from where the other view looks.
void LighterCompare::showRead(Side& side, bool cancelled)
{
    if (closing_) {
        leaveWhenIdle();
        return;
    }
    if (side.again) {
        side.again = false;
        if (side.file.empty())
            loadCopy();
        else
            read(side, side.view->loadingText());
        return;
    }
    const std::shared_ptr<DisplayLoad> load = std::move(side.load);
    if (cancelled || !load)
        return;
    if (!load->status.ok() || !load->view.scene) {
        side.view->clearModel(tr("The model cannot be shown. %1").arg(fromCore(load->status.message)));
        return;
    }
    syncing_ = true;
    side.view->setNativeModel(std::shared_ptr<const plynth::ViewScene>(load, &load->view),
                              QUrl::fromLocalFile(QString::fromStdWString(side.file.wstring())),
                              QVector3D(load->low.x, load->low.z, -load->high.y),
                              QVector3D(load->high.x, load->high.z, -load->low.y));
    syncing_ = false;
    side.shown = true;
    const Side& other = &side == &original_ ? copy_ : original_;
    if (other.shown)
        side.view->followOrbit(other.view->orbit());
    if (close_ && other.shown) {
        ModelView::Orbit closer = original_.view->orbit();
        closer.distance *= 0.12;
        closer.moved = true;
        original_.view->followOrbit(closer);
        copy_.view->followOrbit(closer);
    }
    if (load->reduced())
        side.note->setText(tr("This view shows a reduced display version with %1 of the %2 triangles, because the full model is "
                              "too heavy to turn smoothly. Fine detail can look rougher here than it is.")
                               .arg(shortText(load->shownTriangles), shortText(load->triangles)));
}

// Reads the copy when there is one, or says that there is none.
void LighterCompare::loadCopy()
{
    if (copy_.view == nullptr)
        return;
    if (info_.state == plynth::LighterState::None) {
        copy_.file.clear();
        copy_.shown = false;
        copy_.note->clear();
        if (copy_.reader->running()) {
            copy_.again = true;
            copy_.reader->cancel();
        }
        copy_.view->clearModel(tr("There is no lighter copy yet. Choose the detail and press Make."));
        return;
    }
    copy_.file = folder_ / std::filesystem::path(plynth::kLighterGlbFileName);
    read(copy_, tr("Reading the lighter copy"));
}

// Makes the copy with the slider's limits on a worker thread.
void LighterCompare::make()
{
    if (maker_->running() || chooser_->running())
        return;
    result_ = std::make_shared<plynth::LighterInfo>();
    const plynth::LighterSettings settings = settingsForDetail(detail_->value());
    const QString step = tr("Making the lighter copy");
    progress_->start();
    progress_->setStep(step);
    progress_->setCancel([this]() { maker_->cancel(); });
    state_->setCurrentWidget(progress_);
    maker_->start([result = result_, library = library_, id = assetId_, settings,
                   step](std::stop_token stop, const std::function<void(const QString&, int)>& report) {
        // The parts of the model report from their own threads, so only a higher percent is passed on.
        std::atomic<int> last{-1};
        const auto progress = [&](double part) {
            const int percent = std::clamp(static_cast<int>(part * 100.0), 0, 100);
            int before = last.load();
            while (percent > before && !last.compare_exchange_weak(before, percent)) {
            }
            if (percent > before)
                report(step, percent);
        };
        *result = plynth::makeLighterCopy(library, id, settings, progress, stop);
        return QVariant(true);
    });
    updateChoices();
}

// Shows the new copy, or says why there is none.
void LighterCompare::made(bool cancelled, bool ended)
{
    progress_->finish();
    state_->setCurrentWidget(text_);
    const bool ok = ended && result_->status.ok();
    const QString reason = ended ? fromCore(result_->status.message) : tr("The PC may be short of memory.");
    takeInfo(plynth::lighterInfo(library_, assetId_));
    if (closing_) {
        leaveWhenIdle();
        return;
    }
    if (ok)
        loadCopy();
    else if (cancelled)
        say(tr("Stopped. The asset is as it was."), Tone::Neutral);
    else
        say(tr("The lighter copy could not be made, and the asset is as it was. %1").arg(reason), Tone::Danger);
}

// Uses the copy or the original from now on. The window closes when that is saved.
void LighterCompare::choose(bool useCopy)
{
    if (maker_->running() || chooser_->running())
        return;
    chosen_ = std::make_shared<plynth::Status>();
    chooser_->start([status = chosen_, library = library_, id = assetId_,
                     useCopy](std::stop_token, const std::function<void(const QString&, int)>&) {
        *status = useCopy ? plynth::acceptLighterCopy(library, id) : plynth::useOriginalAsset(library, id);
        return QVariant(true);
    });
    updateChoices();
}

// Keeps what core knows about the copy, shows it, and tells the library when another model is in use.
void LighterCompare::takeInfo(const plynth::LighterInfo& info)
{
    info_ = info;
    const QLocale locale;
    const long long triangles = info.originalTriangles > 0 ? info.originalTriangles : recordTriangles_;
    original_.facts->setText(info.originalBytes > 0
                                 ? tr("%1 triangles, %2").arg(locale.toString(triangles), locale.formattedDataSize(info.originalBytes))
                                 : tr("%1 triangles").arg(locale.toString(triangles)));
    if (info.state == plynth::LighterState::None) {
        copy_.facts->setText(tr("Not made yet"));
    } else {
        const double share = triangles > 0 ? 100.0 * double(info.lighterTriangles) / double(triangles) : 0.0;
        copy_.facts->setText(tr("%1 triangles (%2%), %3")
                                 .arg(locale.toString(info.lighterTriangles))
                                 .arg(share, 0, 'f', share < 10.0 ? 1 : 0)
                                 .arg(locale.formattedDataSize(info.lighterBytes)));
    }

    const QString numbers = tr("Made with a limit of %1. The largest difference measured from the original is %2.")
                                .arg(millimetres(info.settings.distanceMm), millimetres(info.worstDistanceMm));
    switch (info.state) {
    case plynth::LighterState::None:
        if (!info.status.ok())
            say(fromCore(info.status.message), Tone::Warning);
        else
            say(tr("Choose the detail and press Make. A very heavy model can take some minutes, and you can go on working."),
                Tone::Neutral);
        break;
    case plynth::LighterState::Made:
        say(numbers + QLatin1Char(' ') + tr("Nothing uses the copy until you press Use lighter copy."), Tone::Neutral);
        break;
    case plynth::LighterState::Accepted:
        say(numbers + QLatin1Char(' ') +
                tr("Builds, exports, sends and the 3D view use the copy. If you make it again, they use the original until you accept the new one."),
            Tone::Neutral);
        break;
    case plynth::LighterState::Stale:
        say(tr("The original changed after this copy was made, so the original is in use. Press Make to make the copy again."),
            Tone::Warning);
        break;
    }
    updateChoices();

    const bool lighter = info.state == plynth::LighterState::Accepted;
    if (lighter != inUse_) {
        inUse_ = lighter;
        emit modelChanged(id_, lighter);
    }
}

// Shows how far the surface may move at the slider's place.
void LighterCompare::updateDetail()
{
    limit_->setText(millimetres(settingsForDetail(detail_->value()).distanceMm));
}

// Turns the buttons on and off for the state of the copy and the running work.
void LighterCompare::updateChoices()
{
    const bool busy = maker_->running() || chooser_->running();
    const LighterActions actions = lighterActions(info_.state);
    use_->setVisible(!actions.goBack);
    use_->setEnabled(actions.useCopy && !busy);
    use_->setToolTip(actions.useCopy ? tr("Use the copy in builds, exports, sends and the 3D view. You can go back at any time")
                                     : tr("Make a lighter copy first"));
    back_->setVisible(actions.goBack);
    back_->setEnabled(!busy);
    keep_->setText(actions.goBack ? tr("Close") : tr("Keep original"));
    keep_->setToolTip(actions.goBack ? tr("Close the window. The lighter copy stays in use")
                                     : tr("Close the window and go on with the original"));
    detail_->setEnabled(!busy);
    make_->setEnabled(!busy);
    make_->setText(info_.state == plynth::LighterState::None ? tr("Make") : tr("Make again"));
    make_->setToolTip(busy ? tr("Wait for the running work to end") : tr("Make the lighter copy with this detail"));
}

// Puts one sentence under the models.
void LighterCompare::say(const QString& text, Tone tone)
{
    text_->setText(text);
    Theme::setTone(text_, tone);
}

bool LighterCompare::making() const
{
    return maker_->running();
}

void LighterCompare::setWireframe(bool on)
{
    wireframe_->setChecked(on);
}

// Ready when no model is being read and every shown one is drawn.
bool LighterCompare::pictureReady() const
{
    for (const Side* side : {&original_, &copy_})
        if (side->reader->running() || (side->shown && !side->view->pictureReady()))
            return false;
    return true;
}

// The main button: use the copy from now on.
void LighterCompare::accept()
{
    if (use_->isVisible() && use_->isEnabled())
        choose(true);
}

// Keep original, Esc and the close button. A copy that is being made is only stopped after a question.
void LighterCompare::reject()
{
    if (chooser_->running())
        return;
    if (making() && !parts::confirmDanger(this, tr("Stop making the copy"),
                                          tr("The lighter copy of %1 is not finished. Stop and close the window?").arg(name_),
                                          tr("Stop and close"), tr("Stop the work. The asset stays as it was"),
                                          tr("Keep working")))
        return;
    closeNow();
}

// Hides the window at once. It is deleted when the threads that still read or make something have ended, so closing
// never holds the app.
void LighterCompare::closeNow()
{
    if (closing_)
        return;
    closing_ = true;
    maker_->cancel();
    original_.reader->cancel();
    copy_.reader->cancel();
    QDialog::reject();
    leaveWhenIdle();
}

void LighterCompare::leaveWhenIdle()
{
    if (!maker_->running() && !chooser_->running() && !original_.reader->running() && !copy_.reader->running())
        deleteLater();
}

}
