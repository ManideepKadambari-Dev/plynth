#include "ModelView.h"

#include "NativeView.h"
#include "ShaderStore.h"
#include "ThemeQml.h"
#include "theme/Theme.h"

#include <plynth/core/Build.h>

#include <QFileInfo>
#include <QDebug>
#include <QImageReader>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickWindow>
#include <QSet>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>
#include <cmath>

namespace plynth::app {

namespace {

constexpr int kFramesAfterLoad = 3;

// In a Debug build, prints once how large each texture file is, to check that none is over the preview size.
void logTextureSizes(const QVariantList& list)
{
#ifndef NDEBUG
    static QSet<QString> seen;
    for (const QVariant& item : list) {
        const QVariantMap entry = item.toMap();
        for (const char* name : {"baseColor", "normal", "roughness", "metallic", "opacity", "occlusion"}) {
            const QString file = QUrl(entry.value(QLatin1String(name)).toString()).toLocalFile();
            if (file.isEmpty() || seen.contains(file))
                continue;
            seen.insert(file);
            const QSize size = QImageReader(file).size();
            qDebug().noquote() << "preview texture" << size.width() << "x" << size.height() << file;
        }
    }
#else
    Q_UNUSED(list)
#endif
}

// The one theme object every scene shares.
ThemeQml* sharedTheme()
{
    static ThemeQml* theme = new ThemeQml(nullptr);
    return theme;
}

}

// A view for the plan overlay.
ModelView::ModelView(double orthoScale, QWidget* parent) : ModelView(false, false, parent, orthoScale)
{
}

// Makes the scene, gives it the theme and itself as "scene", and starts the QML.
ModelView::ModelView(bool interactive, bool shadows, QWidget* parent, double orthoScale)
    : QQuickWidget(parent), interactive_(interactive), orthoScale_(orthoScale), shadows_(shadows)
{
    setResizeMode(QQuickWidget::SizeRootObjectToView);
    if (interactive)
        setFocusPolicy(Qt::StrongFocus);
    if (orthoScale > 0) {
        setAttribute(Qt::WA_TranslucentBackground);
        setClearColor(Qt::transparent);
    } else {
        setClearColor(Theme::instance().ground());
    }
    rootContext()->setContextProperty(QStringLiteral("Theme"), sharedTheme());
    rootContext()->setContextProperty(QStringLiteral("scene"), this);
    connect(quickWindow(), &QQuickWindow::sceneGraphInitialized, this, [this]() { reuseCompiledShaders(quickWindow()); });
    connect(this, &ModelView::pictureDrawn, this, [this]() { keepCompiledShaders(quickWindow()); });
    connect(quickWindow(), &QQuickWindow::afterRendering, this, [this]() {
        if (holding_ || parts_.isEmpty())
            emptyFrames_ = std::min(emptyFrames_ + 1, kEmptyFramesBeforeLoad);
        else
            emptyFrames_ = 0;
        if (holding_) {
            QTimer::singleShot(0, this, &ModelView::continueHold);
            return;
        }
        if (state_ == State::Ready && settled() && framesSinceLoad_ < kFramesAfterLoad && ++framesSinceLoad_ == kFramesAfterLoad)
            emit pictureDrawn();
    });
    // PLYNTH_DEV_SCENE can name a BuildScene.qml on disk, so the 3D view can be tuned without a rebuild.
    const QString devScene = qEnvironmentVariable("PLYNTH_DEV_SCENE");
    setSource(!devScene.isEmpty() && QFileInfo::exists(devScene) ? QUrl::fromLocalFile(devScene)
                                                                 : QUrl(QStringLiteral("qrc:/qml/BuildScene.qml")));
    if (status() == QQuickWidget::Error) {
        state_ = State::Failed;
        error_ = tr("The 3D view could not start.");
        const QList<QQmlError> problems = errors();
        if (!problems.isEmpty())
            error_ += QLatin1Char(' ') + problems.first().description();
    }
}

// Makes one entry of the material list from absolute image paths.
QVariantMap ModelView::materialEntry(const std::filesystem::path& baseColor, const std::filesystem::path& normal,
                                     const std::filesystem::path& roughness, const std::filesystem::path& metallic,
                                     const std::filesystem::path& opacity, const std::filesystem::path& occlusion,
                                     bool blend)
{
    auto url = [](const std::filesystem::path& path) {
        return path.empty() ? QString() : QUrl::fromLocalFile(QString::fromStdWString(path.wstring())).toString();
    };
    QString key = QString::fromStdWString(baseColor.wstring());
    key.replace(QLatin1Char('\\'),QLatin1Char('/'));
    QVariantMap entry;
    entry.insert(QStringLiteral("key"), key.toLower());
    entry.insert(QStringLiteral("baseColor"), url(baseColor));
    entry.insert(QStringLiteral("normal"), url(normal));
    entry.insert(QStringLiteral("roughness"), url(roughness));
    entry.insert(QStringLiteral("metallic"), url(metallic));
    entry.insert(QStringLiteral("opacity"), url(opacity));
    entry.insert(QStringLiteral("occlusion"), url(occlusion));
    entry.insert(QStringLiteral("blend"), blend);
    return entry;
}

// Keeps the materials of an asset for the next model load.
void ModelView::setAssetMaterials(const QVariantList& list)
{
    assetMaterials_ = true;
    materials_ = list;
    logTextureSizes(materials_);
    emit materialsChanged();
}

// Reads materials.json of the project that holds the loaded model, which sits in the build folder. A
// missing or broken file leaves the list empty, so the FBX keeps its own materials. Furniture entries are
// included, so furniture shows its maps too.
void ModelView::readMaterials()
{
    if (assetMaterials_)
        return;
    QVariantList list;
    if (useMaterials_ && file_.isLocalFile()) {
        const std::filesystem::path fbx = file_.toLocalFile().toStdWString();
        const std::filesystem::path buildFolder = fbx.parent_path();
        const plynth::BuiltMaterialsRead read = plynth::readBuiltMaterials(buildFolder.parent_path());
        if (read.status.ok()) {
            for (const plynth::BuiltMaterial& m : read.materials)
                list.append(materialEntry(m.baseColor, m.normal, m.roughness, m.metallic, m.opacity, m.occlusion,
                                          m.alphaMode == plynth::AlphaMode::Blend));
        }
    }
    materials_ = list;
    logTextureSizes(materials_);
    emit materialsChanged();
}

// The text the QML shows in amber: the message of a failed load.
QString ModelView::failure() const
{
    return state_ == State::Failed ? error_ : QString();
}

// Starts loading one file and tells the scene how big the model is.
void ModelView::setModel(const QUrl& file, const QVector3D& boundsMin, const QVector3D& boundsMax)
{
    setParts({Part{file, 0, false}}, boundsMin, boundsMax);
}

// Starts loading the parts and tells the scene how big the model is.
void ModelView::setParts(const QList<Part>& parts, const QVector3D& boundsMin, const QVector3D& boundsMax)
{
    if (state_ == State::Failed && status() == QQuickWidget::Error)
        return;
    if (parts.isEmpty())
        return;
    if (nativeShown_) {
        nativeShown_ = false;
        native_->setScene(nullptr);
    }
    boundsMin_ = boundsMin;
    boundsMax_ = boundsMax;
    const bool same = parts == parts_;
    parts_ = parts;
    file_ = parts.first().file;
    readMaterials();
    updateVisibility();
    state_ = State::Loading;
    error_.clear();
    framesSinceLoad_ = 0;
    emit stateChanged();
    emit boundsChanged();
    if (!same)
        emit modelFileChanged();
    startLoad();
}

// Gives the parts to the scene, after the frames without a model the renderer needs to forget the last ones.
void ModelView::startLoad()
{
    if (emptyFrames_ >= kEmptyFramesBeforeLoad) {
        holding_ = false;
        emit partsChanged();
        return;
    }
    const bool wasHolding = holding_;
    holding_ = true;
    if (!wasHolding)
        emit partsChanged();
    quickWindow()->update();
}

// Asks for another frame while the scene waits empty, and loads the parts once enough have been drawn.
void ModelView::continueHold()
{
    if (!holding_)
        return;
    if (emptyFrames_ >= kEmptyFramesBeforeLoad) {
        holding_ = false;
        emit partsChanged();
    } else {
        quickWindow()->update();
    }
}

// Says which parts show for the roof switch, the cut floor and the hidden floors, then frames what is left.
void ModelView::setPartFilter(bool showRoofs, int cutFloorIndex, const QVector3D& boundsMin, const QVector3D& boundsMax,
                              const QSet<int>& hiddenFloors)
{
    showRoofs_ = showRoofs;
    cutFloorIndex_ = cutFloorIndex;
    hiddenFloors_ = hiddenFloors;
    if (nativeActive())
        native_->setFilter(showRoofs, cutFloorIndex, hiddenFloors);
    updateVisibility();
    if (boundsMin != boundsMin_ || boundsMax != boundsMax_) {
        boundsMin_ = boundsMin;
        boundsMax_ = boundsMax;
        emit boundsChanged();
    }
}

// Works out the visible flag of every part.
void ModelView::updateVisibility()
{
    QVariantList flags;
    for (const Part& part : parts_) {
        bool show = !hiddenFloors_.contains(part.floorIndex);
        if (part.roof && (!showRoofs_ || (cutFloorIndex_ >= 0 && part.floorIndex >= cutFloorIndex_)))
            show = false;
        if (part.slab && cutFloorIndex_ >= 0 && part.floorIndex >= cutFloorIndex_)
            show = false;
        if (!part.slab && cutFloorIndex_ >= 0 && part.floorIndex > cutFloorIndex_)
            show = false;
        flags.append(show);
    }
    if (flags == partVisible_)
        return;
    partVisible_ = flags;
    emit partVisibleChanged();
    if (state_ == State::Ready) {
        framesSinceLoad_ = 0;
        startFrameCount();
    }
}

// The file addresses of the parts, for the scene.
QVariantList ModelView::partUrls() const
{
    QVariantList list;
    if (holding_)
        return list;
    for (const Part& part : parts_)
        list.append(part.file);
    return list;
}

// Loads the current file again.
void ModelView::reloadModel()
{
    if (file_.isEmpty())
        return;
    readMaterials();
    state_ = State::Loading;
    framesSinceLoad_ = 0;
    emit stateChanged();
    startLoad();
}

// Drops the model and shows the text.
void ModelView::clearModel(const QString& emptyText)
{
    if (status() == QQuickWidget::Error)
        return;
    file_.clear();
    parts_.clear();
    partVisible_.clear();
    holding_ = false;
    if (nativeShown_) {
        nativeShown_ = false;
        native_->setScene(nullptr);
    }
    state_ = State::Empty;
    setLoadingText(QString());
    error_.clear();
    emptyText_ = emptyText;
    emit modelFileChanged();
    emit partsChanged();
    emit emptyTextChanged();
    emit stateChanged();
}

// Turns the key light to the sun's place and sets how strong the sun and the sky light are.
void ModelView::setLighting(const plynth::Lighting& lighting)
{
    setLighting(plynth::resolveLighting(lighting));
}

// Same, from lighting that is already worked out, as a render has it.
void ModelView::setLighting(const plynth::ResolvedLighting& light)
{
    // Build world is X plan x, Y minus plan y, Z up. The scene is X right, Y up, Z toward the front of the plan.
    const double x = light.direction[0];
    const double y = light.direction[2];
    const double z = -light.direction[1];
    constexpr double kDegrees = 57.29577951308232;
    const double pitch = std::asin(std::clamp(y, -1.0, 1.0)) * kDegrees;
    const double yaw = std::atan2(-x, -z) * kDegrees;
    const QVector3D euler(static_cast<float>(pitch), static_cast<float>(yaw), 0.0f);
    const double sun = light.sun ? light.sunEnergy / plynth::kSunEnergy : 0.0;
    const double sky = light.sky ? light.skyStrength : 0.0;
    if (euler == sunEuler_ && sun == sunScale_ && sky == skyScale_)
        return;
    sunEuler_ = euler;
    sunScale_ = sun;
    skyScale_ = sky;
    emit lightingChanged();
}

// Switches to a named view and frames the model.
void ModelView::setPreset(Preset preset)
{
    preset_ = preset;
    cameraSet_ = false;
    customAngle_ = false;
    emit presetChanged();
}

// Switches to a free angle and frames the model.
void ModelView::setAngle(double yaw, double pitch)
{
    customAngle_ = true;
    cameraSet_ = false;
    angleYaw_ = yaw;
    anglePitch_ = pitch;
    emit presetChanged();
}

// Puts the camera at a position the host worked out.
void ModelView::setCamera(const QVector3D& position, const QVector3D& target, double fieldOfView)
{
    cameraSet_ = true;
    cameraPosition_ = position;
    cameraTarget_ = target;
    cameraFov_ = fieldOfView;
    emit cameraChanged();
}

// Returns to the orbit camera and frames the model.
void ModelView::clearCamera()
{
    if (!cameraSet_)
        return;
    cameraSet_ = false;
    emit cameraChanged();
}

// Hands the orbit to the scene, whose own report of it is then not sent on.
void ModelView::followOrbit(const Orbit& orbit)
{
    following_ = true;
    emit orbitGiven(orbit.yaw, orbit.pitch, orbit.distance, orbit.target, orbit.moved, orbit.flown);
    following_ = false;
}

// Keeps where the camera is and tells the views that follow this one.
void ModelView::reportOrbit(double yaw, double pitch, double distance, const QVector3D& target, bool moved, bool flown)
{
    orbit_ = Orbit{yaw, pitch, distance, target, moved, flown};
    if (!following_)
        emit orbitChanged();
}

// Switches between the materials and the bare edges.
void ModelView::setWireframe(bool on)
{
    if (on == wireframe_)
        return;
    wireframe_ = on;
    emit wireframeChanged();
    if (state_ == State::Ready)
        startFrameCount();
}

// Build world is X plan x, Y minus plan y, Z up. The scene is X right, Y up, Z toward the front of the plan.
QVector3D ModelView::fromBuildWorld(double x, double y, double z)
{
    return QVector3D(static_cast<float>(x), static_cast<float>(z), static_cast<float>(-y));
}

// Remembers which nodes to show and lets the scene apply it.
void ModelView::setShowOnly(const QStringList& names)
{
    if (names == showOnly_)
        return;
    showOnly_ = names;
    showOnlyMatched_ = -1;
    emit showOnlyChanged();
    if (!nativeActive())
        return;
    const int matched = native_->setShowOnly(names);
    if (state_ == State::Ready)
        startFrameCount();
    reportShowOnly(names.isEmpty() ? -1 : matched);
}

// Keeps how many objects carry one of the names.
void ModelView::reportShowOnly(int matched)
{
    showOnlyMatched_ = matched;
    emit showOnlyApplied(matched);
}

// Shows a native building with instancing. The batches load a few at a time, so the window stays responsive.
void ModelView::setNativeModel(std::shared_ptr<const plynth::ViewScene> view, const QUrl& file,
                               const QVector3D& boundsMin, const QVector3D& boundsMax)
{
    if (state_ == State::Failed && status() == QQuickWidget::Error)
        return;
    if (native_ == nullptr) {
        native_ = new NativeViewModel(this);
        connect(native_, &NativeViewModel::batchesChanged, this, &ModelView::nativeChanged);
        connect(native_, &NativeViewModel::closeChanged, this, &ModelView::nativeCloseChanged);
        connect(native_, &NativeViewModel::lightsChanged, this, &ModelView::nativeLightsChanged);
        connect(native_, &NativeViewModel::warningChanged, this, &ModelView::nativeWarningChanged);
        connect(native_, &NativeViewModel::loadProgress, this, [this](int done, int total) {
            if (state_ == State::Loading)
                reportLoadProgress(done, total);
        });
        connect(native_, &NativeViewModel::ready, this, [this]() {
            if (nativeShown_)
                reportStatus(1, QString());
        });
    }
    parts_.clear();
    partVisible_.clear();
    holding_ = false;
    boundsMin_ = boundsMin;
    boundsMax_ = boundsMax;
    file_ = file;
    nativeShown_ = true;
    state_ = State::Loading;
    error_.clear();
    framesSinceLoad_ = 0;
    emit stateChanged();
    emit boundsChanged();
    emit modelFileChanged();
    emit partsChanged();
    native_->setFilter(showRoofs_, cutFloorIndex_, hiddenFloors_);
    native_->setScene(std::move(view));
    const int matched = native_->setShowOnly(showOnly_);
    if (!showOnly_.isEmpty())
        reportShowOnly(matched);
}

QAbstractItemModel* ModelView::nativeBatches() const
{
    return native_ != nullptr && nativeShown_ ? native_->batches() : nullptr;
}

QVariantList ModelView::nativeMaterials() const
{
    return native_ != nullptr && nativeShown_ ? native_->materials() : QVariantList();
}

bool ModelView::nativeInside() const
{
    return native_ != nullptr && nativeShown_ && native_->inside();
}

QStringList ModelView::nativeFullMaps() const
{
    return native_ != nullptr && nativeShown_ ? native_->fullMaps() : QStringList();
}

QVariantList ModelView::nativeLights() const
{
    return native_ != nullptr && nativeShown_ ? native_->lights() : QVariantList();
}

// Keeps whether the scene is still putting maps on its materials.
void ModelView::reportNativeBusy(bool busy)
{
    if (busy == nativeBusy_)
        return;
    nativeBusy_ = busy;
    framesSinceLoad_ = 0;
    if (state_ == State::Ready)
        startFrameCount();
}

QString ModelView::nativeWarning() const
{
    return native_ != nullptr && nativeShown_ ? native_->warning() : QString();
}

// Passes the camera to the native view, which loads and swaps what the camera needs.
void ModelView::reportCamera(const QVector3D& position)
{
    if (nativeActive())
        native_->setCamera(position);
}

// Asks the scene to frame the model again.
void ModelView::fit()
{
    emit fitRequested();
}

bool ModelView::settled() const
{
    return !nativeBusy_ && !(nativeActive() && native_->pending());
}

// Ready once the model has been drawn a few times, or when there is nothing to wait for.
bool ModelView::pictureReady() const
{
    if (state_ == State::Loading || !settled())
        return false;
    if (state_ == State::Ready)
        return framesSinceLoad_ >= kFramesAfterLoad;
    return true;
}

// Sets the loading note.
void ModelView::setLoadingText(const QString& text)
{
    if (text == loadingText_)
        return;
    loadingText_ = text;
    emit loadingTextChanged();
}

// Turns the scene's own loading note on or off.
void ModelView::setLoadingNote(bool on)
{
    if (on == loadingNote_)
        return;
    loadingNote_ = on;
    emit loadingNoteChanged();
}

// Shows which part loads now. The scene loads one part at a time so the window can draw between them.
void ModelView::reportLoadProgress(int loaded, int total)
{
    emit loadProgress(loaded, total);
    if (total > 1 && loaded < total)
        setLoadingText(tr("Loading 3D preview, part %1 of %2").arg(loaded + 1).arg(total));
    else if (loaded < total)
        setLoadingText(tr("Loading 3D preview"));
}

// Takes the loader's state from the QML and asks for frames so a loaded model is drawn.
void ModelView::reportStatus(int status, const QString& error)
{
    if (status == 1 || status == 2)
        setLoadingText(QString());
    if (status == 1) {
        if (state_ == State::Ready)
            return;
        state_ = State::Ready;
        error_.clear();
        startFrameCount();
    } else if (status == 2) {
        state_ = State::Failed;
        error_ = tr("The 3D model could not be loaded. %1").arg(error);
    } else if (!file_.isEmpty()) {
        state_ = State::Loading;
    } else {
        state_ = State::Empty;
    }
    emit stateChanged();
}

// Keeps asking the window to redraw until enough frames have passed after the load.
void ModelView::startFrameCount()
{
    framesSinceLoad_ = 0;
    auto* timer = new QTimer(this);
    timer->setInterval(30);
    connect(timer, &QTimer::timeout, this, [this, timer]() {
        quickWindow()->update();
        if (state_ != State::Ready || framesSinceLoad_ >= kFramesAfterLoad) {
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start();
}

}
