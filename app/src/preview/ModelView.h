#pragma once

#include <plynth/core/Lighting.h>
#include <plynth/core/native/ViewScene.h>

#include <QAbstractItemModel>
#include <QQuickWidget>
#include <QString>
#include <QStringList>
#include <QSet>
#include <QUrl>
#include <QVariantList>
#include <QVector3D>

#include <filesystem>
#include <memory>

namespace plynth::app {

class NativeViewModel;
class ThemeQml;

// One 3D scene in a widget: a model loaded from an FBX file, lit, with a camera that orbits it. It is the
// QML scene of app/qml/BuildScene.qml and only shows things, it never changes the plan.
class ModelView : public QQuickWidget {
    Q_OBJECT
    Q_PROPERTY(QString modelFile READ modelFileText NOTIFY modelFileChanged)
    Q_PROPERTY(QVariantList parts READ partUrls NOTIFY partsChanged)
    Q_PROPERTY(QVariantList partVisible READ partVisible NOTIFY partVisibleChanged)
    Q_PROPERTY(QVector3D boundsMin READ boundsMin NOTIFY boundsChanged)
    Q_PROPERTY(QVector3D boundsMax READ boundsMax NOTIFY boundsChanged)
    Q_PROPERTY(bool interactive READ interactive CONSTANT)
    Q_PROPERTY(bool shadows READ shadows CONSTANT)
    Q_PROPERTY(double orthoScale READ orthoScale CONSTANT)
    Q_PROPERTY(bool transparent READ transparent CONSTANT)
    Q_PROPERTY(int preset READ presetIndex NOTIFY presetChanged)
    Q_PROPERTY(bool customAngle READ customAngle NOTIFY presetChanged)
    Q_PROPERTY(double angleYaw READ angleYaw NOTIFY presetChanged)
    Q_PROPERTY(double anglePitch READ anglePitch NOTIFY presetChanged)
    Q_PROPERTY(QString emptyText READ emptyText NOTIFY emptyTextChanged)
    Q_PROPERTY(QString loadingText READ loadingText NOTIFY loadingTextChanged)
    Q_PROPERTY(bool loadingNote READ loadingNote NOTIFY loadingNoteChanged)
    Q_PROPERTY(QString failure READ failure NOTIFY stateChanged)
    Q_PROPERTY(QVariantList builtMaterials READ builtMaterials NOTIFY materialsChanged)
    Q_PROPERTY(QVector3D sunEuler READ sunEuler NOTIFY lightingChanged)
    Q_PROPERTY(double sunScale READ sunScale NOTIFY lightingChanged)
    Q_PROPERTY(double skyScale READ skyScale NOTIFY lightingChanged)
    Q_PROPERTY(bool cameraSet READ cameraSet NOTIFY cameraChanged)
    Q_PROPERTY(QVector3D cameraPosition READ cameraPosition NOTIFY cameraChanged)
    Q_PROPERTY(QVector3D cameraTarget READ cameraTarget NOTIFY cameraChanged)
    Q_PROPERTY(double cameraFov READ cameraFov NOTIFY cameraChanged)
    Q_PROPERTY(QStringList showOnly READ showOnly NOTIFY showOnlyChanged)
    Q_PROPERTY(QAbstractItemModel* nativeBatches READ nativeBatches NOTIFY nativeChanged)
    Q_PROPERTY(QVariantList nativeMaterials READ nativeMaterials NOTIFY nativeChanged)
    Q_PROPERTY(bool nativeInside READ nativeInside NOTIFY nativeCloseChanged)
    Q_PROPERTY(QStringList nativeFullMaps READ nativeFullMaps NOTIFY nativeCloseChanged)
    Q_PROPERTY(QVariantList nativeLights READ nativeLights NOTIFY nativeLightsChanged)
    Q_PROPERTY(bool wireframe READ wireframe NOTIFY wireframeChanged)
public:
    enum class Preset { ThreeQuarter = 0, Top = 1 };
    enum class State { Empty, Loading, Ready, Failed };

    // One FBX of a preview: a floor's storey, the slab above it or its roofs. floorIndex is the floor's place in the plan.
    struct Part {
        QUrl file;
        int floorIndex = 0;
        bool roof = false;
        bool slab = false;
        bool operator==(const Part&) const = default;
    };

    // interactive lets the mouse orbit, pan and zoom. shadows turns on the key light's shadows.
    explicit ModelView(bool interactive, bool shadows, QWidget* parent = nullptr, double orthoScale = 0.0);
    // A view for the plan overlay: flat from above, clear background, at this many pixels per metre. The
    // model's bounds then say which part of the plan is seen.
    ModelView(double orthoScale, QWidget* parent);

    QUrl modelFile() const { return file_; }
    QString modelFileText() const { return file_.toString(); }
    QVector3D boundsMin() const { return boundsMin_; }
    QVector3D boundsMax() const { return boundsMax_; }
    bool interactive() const { return interactive_; }
    // Pixels per metre of the flat top view used for the plan overlay, 0 for the normal orbit camera.
    double orthoScale() const { return orthoScale_; }
    // True when the background is clear instead of the Ground color.
    bool transparent() const { return orthoScale_ > 0; }
    bool shadows() const { return shadows_; }
    int presetIndex() const { return static_cast<int>(preset_); }
    QString emptyText() const { return emptyText_; }
    // The note the scene shows while files are read or parts load, empty when nothing loads.
    QString loadingText() const { return loadingText_; }
    void setLoadingText(const QString& text);
    // True when the scene shows the loading text itself; false when the widget around it shows the progress.
    bool loadingNote() const { return loadingNote_; }
    void setLoadingNote(bool on);
    QString failure() const;

    // Makes the view read build/materials.json from the project folder each time the model loads, and show the
    // building with those materials. Off by default, so asset models keep their own look.
    void useBuiltMaterials(bool on) { useMaterials_ = on; }
    // Shows an asset model with the materials of its info.json (the preview maps), instead of the ones the FBX
    // loader makes. Call before setModel. An empty list leaves the FBX look.
    void setAssetMaterials(const QVariantList& list);
    // The entry of one material as the QML wants it, from absolute image paths (empty when none).
    static QVariantMap materialEntry(const std::filesystem::path& baseColor, const std::filesystem::path& normal,
                                     const std::filesystem::path& roughness, const std::filesystem::path& metallic,
                                     const std::filesystem::path& opacity, const std::filesystem::path& occlusion,
                                     bool blend);
    // One map per built material: key, baseColor, normal, roughness, metallic, opacity, occlusion (urls, empty
    // when none) and blend. Empty when there is no materials.json.
    QVariantList builtMaterials() const { return materials_; }
    int builtMaterialCount() const { return static_cast<int>(materials_.size()); }

    // Lights the scene like the project does: the key light turns to the sun's place, its brightness follows the
    // sun's strength and the sky light follows the sky's strength. A view that never gets this keeps its fixed light.
    void setLighting(const plynth::Lighting& lighting);
    void setLighting(const plynth::ResolvedLighting& light);
    // The key light's rotation in degrees, and the factors for its brightness and the sky light's exposure.
    QVector3D sunEuler() const { return sunEuler_; }
    double sunScale() const { return sunScale_; }
    double skyScale() const { return skyScale_; }

    // Loads these FBX files side by side, each by its own loader, all in scene metres. Same bounds rule as
    // setModel. The first part is the modelFile.
    void setParts(const QList<Part>& parts, const QVector3D& boundsMin, const QVector3D& boundsMax);
    // Hides roof parts when showRoofs is off, and when cutFloorIndex is 0 or more every part of a floor above it
    // plus the roofs of that floor and the floors above. Roofs of lower floors stay. New bounds frame what is left. A single model without parts is never hidden.
    void setPartFilter(bool showRoofs, int cutFloorIndex, const QVector3D& boundsMin, const QVector3D& boundsMax,
                       const QSet<int>& hiddenFloors = {});
    QVariantList partUrls() const;
    QVariantList partVisible() const { return partVisible_; }
    int partCount() const { return static_cast<int>(parts_.size()); }
    // Shows a native building (ViewScene.h) with Qt Quick 3D instancing instead of FBX parts. The file is only the
    // name of what is shown. Bounds as for setModel. The state turns Ready when the first groups are in.
    void setNativeModel(std::shared_ptr<const plynth::ViewScene> view, const QUrl& file, const QVector3D& boundsMin,
                        const QVector3D& boundsMax);
    bool nativeActive() const { return native_ != nullptr && nativeShown_; }
    QAbstractItemModel* nativeBatches() const;
    QVariantList nativeMaterials() const;
    bool nativeInside() const;
    QStringList nativeFullMaps() const;
    QVariantList nativeLights() const;
    // The scene tells whether it still has maps to put on materials; a picture waits for that.
    Q_INVOKABLE void reportNativeBusy(bool busy);
    // The plain sentence core gives when the building is over the view's memory budget, empty otherwise.
    QString nativeWarning() const;
    // Called by the QML scene when its camera moves, in scene metres.
    Q_INVOKABLE void reportCamera(const QVector3D& position);
    // Loads this FBX file. The bounds are the box of the model in scene metres (X right, Y up, Z toward the
    // front of the plan), worked out by the caller because the loader reports them wrongly.
    void setModel(const QUrl& file, const QVector3D& boundsMin, const QVector3D& boundsMax);
    // Loads the same file again, after a new build wrote it.
    void reloadModel();
    // Shows nothing and the text instead.
    void clearModel(const QString& emptyText);
    void setPreset(Preset preset);
    Preset preset() const { return preset_; }
    // Puts the camera at this yaw and pitch in degrees instead of a named view, then frames the model. A later
    // setPreset goes back to the named view.
    void setAngle(double yaw, double pitch);
    bool customAngle() const { return customAngle_; }
    double angleYaw() const { return angleYaw_; }
    double anglePitch() const { return anglePitch_; }
    // Frames the whole model again.
    void fit();

    // Puts the camera exactly here, in scene metres (X right, Y up, Z toward the front of the plan), looking at
    // target, with this vertical field of view in degrees. It stays until clearCamera, setPreset or setAngle.
    void setCamera(const QVector3D& position, const QVector3D& target, double fieldOfView);
    // Goes back to the orbit of the named view or the free angle.
    void clearCamera();
    bool cameraSet() const { return cameraSet_; }
    QVector3D cameraPosition() const { return cameraPosition_; }
    QVector3D cameraTarget() const { return cameraTarget_; }
    double cameraFov() const { return cameraFov_; }
    // A point of the build's world (X plan x, Y minus plan y, Z up) as a scene point.
    static QVector3D fromBuildWorld(double x, double y, double z);

    // Where the orbit camera is: the angles in degrees, the distance to the target in metres and the target in scene
    // metres. moved is true once the user moved it and flown once it flew.
    struct Orbit {
        double yaw = 45.0;
        double pitch = 25.0;
        double distance = 10.0;
        QVector3D target;
        bool moved = false;
        bool flown = false;
    };
    const Orbit& orbit() const { return orbit_; }
    // Puts the camera where another view has it, so two views move as one. It does not send orbitChanged.
    void followOrbit(const Orbit& orbit);
    // Called by the QML scene each time its orbit camera moves.
    Q_INVOKABLE void reportOrbit(double yaw, double pitch, double distance, const QVector3D& target, bool moved, bool flown);

    // Draws only the edges of the triangles.
    void setWireframe(bool on);
    bool wireframe() const { return wireframe_; }

    // Shows only the objects of the building with these names, or the nodes of loaded FBX files with their children.
    // Every other one is hidden. An empty list shows everything. When nothing has any of the names nothing is hidden
    // and showOnlyMatched is 0.
    void setShowOnly(const QStringList& names);
    QStringList showOnly() const { return showOnly_; }
    // How many objects carried one of the names after the last load: -1 before a load or with no names.
    int showOnlyMatched() const { return showOnlyMatched_; }
    // Called by the QML scene after it applied the names.
    Q_INVOKABLE void reportShowOnly(int matched);

    State state() const { return state_; }
    // True when the loaded model has been drawn, or nothing is loaded, or the load failed.
    bool pictureReady() const;
    // The message of a failed load, empty otherwise.
    QString errorText() const { return error_; }

    // Called by the QML scene when the loader changes: 0 empty, 1 loaded, 2 failed.
    Q_INVOKABLE void reportStatus(int status, const QString& error);
    // Called by the QML scene while it loads the parts one after another: how many have loaded out of all.
    Q_INVOKABLE void reportLoadProgress(int loaded, int total);

signals:
    void modelFileChanged();
    void boundsChanged();
    void presetChanged();
    void emptyTextChanged();
    void loadingTextChanged();
    void loadingNoteChanged();
    // The parts load one after another: loaded of total are in.
    void loadProgress(int loaded, int total);
    void stateChanged();
    // The loaded model has been drawn.
    void pictureDrawn();
    void partsChanged();
    void partVisibleChanged();
    void fitRequested();
    void materialsChanged();
    void lightingChanged();
    void cameraChanged();
    // The user or a fit moved the orbit camera of this view.
    void orbitChanged();
    // Tells the scene to take this orbit.
    void orbitGiven(double yaw, double pitch, double distance, const QVector3D& target, bool moved, bool flown);
    void wireframeChanged();
    void showOnlyChanged();
    void nativeChanged();
    void nativeCloseChanged();
    void nativeLightsChanged();
    void nativeWarningChanged();
    // The scene counted the nodes that matched the showOnly names.
    void showOnlyApplied(int matched);

private:
    void startFrameCount();
    void startLoad();
    void continueHold();
    // True when no part, camera move or map still waits to be shown.
    bool settled() const;

    // The renderer keeps a mesh or texture by its file path until a frame is drawn without it, so a file loaded
    // again at the same path waits for a few frames without any model, or the old building shows again.
    static constexpr int kEmptyFramesBeforeLoad = 3;
    void readMaterials();
    void updateVisibility();

    bool interactive_;
    double orthoScale_ = 0.0;
    bool shadows_;
    QUrl file_;
    QList<Part> parts_;
    QVariantList partVisible_;
    bool showRoofs_ = true;
    int cutFloorIndex_ = -1;
    QSet<int> hiddenFloors_;
    QVector3D boundsMin_;
    QVector3D boundsMax_{1.0f, 1.0f, 1.0f};
    Preset preset_ = Preset::ThreeQuarter;
    bool customAngle_ = false;
    double angleYaw_ = 45.0;
    double anglePitch_ = 25.0;
    QString emptyText_;
    QString loadingText_;
    bool loadingNote_ = true;
    QString error_;
    State state_ = State::Empty;
    int framesSinceLoad_ = 0;
    // Frames drawn in a row with no model in the scene, counted up to the number a new load waits for.
    int emptyFrames_ = kEmptyFramesBeforeLoad;
    // True while the scene is kept empty so the renderer forgets the last files before they load again.
    bool holding_ = false;
    bool useMaterials_ = false;
    bool assetMaterials_ = false;
    QVariantList materials_;
    QVector3D sunEuler_{-48.0f, 28.0f, 0.0f};
    double sunScale_ = 1.0;
    double skyScale_ = 1.0;
    bool cameraSet_ = false;
    QVector3D cameraPosition_;
    QVector3D cameraTarget_;
    double cameraFov_ = 40.0;
    Orbit orbit_;
    bool following_ = false;
    bool wireframe_ = false;
    QStringList showOnly_;
    int showOnlyMatched_ = -1;
    NativeViewModel* native_ = nullptr;
    bool nativeShown_ = false;
    bool nativeBusy_ = false;
};

}
