#include "AssetStage.h"

#include "GraphicsProbe.h"
#include "ModelView.h"
#include "optimize/DisplayScene.h"
#include "window/BackgroundTask.h"

#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/native/AssetOptimize.h>

#include <QApplication>
#include <QLabel>
#include <QUrl>

#include <filesystem>
#include <functional>
#include <stop_token>
#include <system_error>

namespace plynth::app {

// Makes the label that covers the square. The 3D view is made when the first model is asked for.
AssetStage::AssetStage(bool interactive, int side, QWidget* parent) : QWidget(parent), interactive_(interactive)
{
    setFixedSize(side, side);
    thumb_ = new QLabel(this);
    thumb_->setFixedSize(side, side);
    thumb_->setAlignment(Qt::AlignCenter);
}

// Hands a read that still runs to the application, which drops it when it ends, so closing a window never waits for it.
AssetStage::~AssetStage()
{
    if (!reading())
        return;
    disconnect(reader_, nullptr, this, nullptr);
    reader_->cancel();
    reader_->setParent(qApp);
    connect(reader_, &BackgroundTask::finished, reader_, &QObject::deleteLater);
}

// Makes the 3D view behind the label, once.
void AssetStage::ensureView()
{
    if (view_ != nullptr || !appGraphics().ok)
        return;
    view_ = new ModelView(interactive_, false, this);
    view_->setFixedSize(size());
    view_->move(0, 0);
    view_->hide();
    thumb_->raise();
    connect(view_, &ModelView::pictureDrawn, this, [this]() {
        if (view_->state() == ModelView::State::Ready)
            thumb_->hide();
    });
    reader_ = new BackgroundTask(nullptr, tr("Read an asset"), this);
    connect(reader_, &BackgroundTask::finished, this, [this](const QVariant&, bool cancelled) { glbRead(cancelled); });
}

// Shows a library GLB, read on a worker thread. The thumbnail stays until the model is drawn.
void AssetStage::showGlb(const std::filesystem::path& glb)
{
    std::error_code ignored;
    const auto size = std::filesystem::file_size(glb, ignored);
    const auto time = std::filesystem::last_write_time(glb, ignored).time_since_epoch().count();
    wantedGlb_ = glb;
    wantedKey_ = QStringLiteral("%1|%2|%3").arg(QString::fromStdWString(glb.wstring())).arg(size).arg(time);
    if (wantedKey_ == shownKey_) {
        view_->show();
        if (view_->state() == ModelView::State::Ready && view_->pictureReady())
            thumb_->hide();
        return;
    }
    shownKey_.clear();
    view_->clearModel(QString());
    view_->hide();
    if (!reader_->running())
        readGlb();
    else if (readKey_ != wantedKey_)
        reader_->cancel();
}

// Starts reading the wanted GLB.
void AssetStage::readGlb()
{
    readKey_ = wantedKey_;
    load_ = std::make_shared<DisplayLoad>();
    DisplayOptions options;
    options.textureCache = assetViewCache(wantedGlb_.parent_path());
    options.graphicsMemory = graphicsMemoryBytes();
    reader_->start([load = load_, glb = wantedGlb_, options](std::stop_token stop,
                                                             const std::function<void(const QString&, int)>&) {
        *load = loadDisplayScene(glb, options, stop);
        return QVariant(true);
    });
}

// Shows what was read, or reads again when another asset was chosen meanwhile.
void AssetStage::glbRead(bool cancelled)
{
    const std::shared_ptr<DisplayLoad> load = std::move(load_);
    if (wantedGlb_.empty())
        return;
    if (cancelled || readKey_ != wantedKey_) {
        readGlb();
        return;
    }
    if (!load || !load->status.ok() || !load->view.scene)
        return;
    shownKey_ = readKey_;
    view_->setNativeModel(std::shared_ptr<const plynth::ViewScene>(load, &load->view),
                          QUrl::fromLocalFile(QString::fromStdWString(wantedGlb_.wstring())),
                          QVector3D(load->low.x, load->low.z, -load->high.y),
                          QVector3D(load->high.x, load->high.z, -load->low.y));
    view_->setPreset(ModelView::Preset::ThreeQuarter);
    view_->show();
}

// The preview maps of the asset's materials from its info.json, as absolute paths. Empty when the asset has
// no maps yet, so the model keeps the FBX look until it is refreshed.
QVariantList AssetStage::assetMaterials(const plynth::AssetRecord& record)
{
    QVariantList list;
    const plynth::AssetInfoRead read = plynth::readAssetInfo(record.folder / "info.json");
    if (!read.status.ok())
        return list;
    auto full = [&](const plynth::MaterialMap& map) {
        if (map.file.empty())
            return std::filesystem::path();
        const std::u8string utf8(map.file.begin(), map.file.end());
        return record.folder / std::filesystem::path(utf8);
    };
    for (const plynth::AssetMaterial& m : read.info.materialMaps) {
        const plynth::MaterialMaps& p = m.previewMaps;
        list.append(ModelView::materialEntry(full(p.baseColor), full(p.normal), full(p.roughness), full(p.metallic),
                                             full(p.opacity), full(p.occlusion), !p.opacity.file.empty()));
    }
    return list;
}

// Loads the lighter copy in use or a heavy asset.glb in the background, or asset.fbx of the record, sized from the
// catalog's measurements (pivot at the bottom centre).
void AssetStage::showModel(const plynth::AssetRecord& record)
{
    thumb_->show();
    std::error_code ignored;
    const std::filesystem::path glb = plynth::assetGlbInUse(record.folder);
    const bool light = glb.filename() == std::filesystem::path(plynth::kLighterGlbFileName);
    if (record.state != plynth::AssetState::Broken && (light || record.triangles >= plynth::kHeavyAssetTriangles) &&
        std::filesystem::exists(glb, ignored)) {
        ensureView();
        if (view_ != nullptr)
            showGlb(glb);
        return;
    }
    dropGlb();
    const bool usable = record.state != plynth::AssetState::Broken && !record.fbxFile.empty() &&
                        std::filesystem::exists(record.fbxFile, ignored) && plynth::isMeasured(record.size);
    if (!usable) {
        clearModel();
        return;
    }
    ensureView();
    if (view_ == nullptr)
        return;
    view_->setAssetMaterials(assetMaterials(record));
    const float halfW = static_cast<float>(record.size.width / 2);
    const float halfD = static_cast<float>(record.size.depth / 2);
    view_->setModel(QUrl::fromLocalFile(QString::fromStdWString(record.fbxFile.wstring())),
                    QVector3D(-halfW, 0.0f, -halfD),
                    QVector3D(halfW, static_cast<float>(record.size.height), halfD));
    view_->setPreset(ModelView::Preset::ThreeQuarter);
    view_->show();
}

// Forgets the GLB that was asked for, so a reader that still runs shows nothing.
void AssetStage::dropGlb()
{
    wantedGlb_.clear();
    wantedKey_.clear();
    shownKey_.clear();
    if (reader_ != nullptr)
        reader_->cancel();
}

// Hides the 3D view and shows the label.
void AssetStage::clearModel()
{
    thumb_->show();
    dropGlb();
    if (view_ != nullptr) {
        view_->clearModel(QString());
        view_->hide();
    }
}

bool AssetStage::reading() const
{
    return reader_ != nullptr && reader_->running();
}

// True when the model is drawn, or none is wanted.
bool AssetStage::pictureReady() const
{
    if (reading() && !wantedGlb_.empty())
        return false;
    if (view_ == nullptr || view_->isHidden())
        return true;
    return view_->pictureReady();
}

}
