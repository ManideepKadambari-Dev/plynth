#pragma once

#include <plynth/core/native/ViewScene.h>

#include <QByteArray>
#include <QAbstractListModel>
#include <QObject>
#include <QPointer>
#include <QQuick3DGeometry>
#include <QQuick3DInstancing>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVector3D>

#include <array>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

namespace plynth::app {

// One unique mesh as Qt Quick 3D geometry, in scene axes (X right, Y up, Z toward the front of the plan). It keeps
// one level of detail at a time, so the vertex data is shared and only the index data changes when the view swaps.
class ViewGeometry : public QQuick3DGeometry {
    Q_OBJECT
public:
    ViewGeometry(std::shared_ptr<const plynth::ViewScene> view, std::size_t viewMesh, QObject* parent);

    int level() const { return level_; }
    // Draws this level of the mesh. A level the mesh does not have gives the nearest one it has.
    void setLevel(int level);

private:
    void fill();

    std::shared_ptr<const plynth::ViewScene> view_;
    std::size_t mesh_ = 0;
    QByteArray vertices_;
    int stride_ = 0;
    bool tangents_ = false;
    bool painted_ = false; // the vertices carry the shade of painted weathering
    int level_ = -1;
};

// The instance table of one batch: one entry per placement, in scene axes.
class ViewInstancing : public QQuick3DInstancing {
    Q_OBJECT
public:
    explicit ViewInstancing(QObject* parent) : QQuick3DInstancing(nullptr) { setParent(parent); }

    // Replaces the table. count entries of InstanceTableEntry in data.
    void setTable(const QByteArray& data, int count);

protected:
    QByteArray getInstanceBuffer(int* instanceCount) override;

private:
    QByteArray table_;
    int count_ = 0;
};

// One draw of the 3D view: a mesh with its materials and instance table. The scene's QML makes one Model of it.
class NativeBatch : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuick3DGeometry* geometry READ geometry NOTIFY changed)
    Q_PROPERTY(QQuick3DInstancing* instancing READ instancing NOTIFY changed)
    Q_PROPERTY(QStringList materialKeys READ materialKeys CONSTANT)
    Q_PROPERTY(bool painted READ painted CONSTANT)
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    Q_PROPERTY(bool castsShadow READ castsShadow NOTIFY changed)
public:
    explicit NativeBatch(QObject* parent) : QObject(parent) {}

    QQuick3DGeometry* geometry() const { return geometry_.data(); }
    QQuick3DInstancing* instancing() const { return instancing_.data(); }
    QStringList materialKeys() const { return materialKeys_; }
    // True when the mesh carries painted weathering as vertex colours, which its materials multiply.
    bool painted() const { return painted_; }
    bool shown() const { return shown_; }
    bool castsShadow() const { return castsShadow_; }

    // Set by NativeViewModel only.
    std::size_t group = 0;
    std::size_t batch = 0;
    std::size_t mesh = 0;
    std::array<float, 3> boxLow{0, 0, 0};   // Plynth world box of every instance
    std::array<float, 3> boxHigh{0, 0, 0};
    bool realized = false;

signals:
    void changed();

private:
    friend class NativeViewModel;
    QPointer<QQuick3DGeometry> geometry_;
    QPointer<ViewInstancing> instancing_;
    QStringList materialKeys_;
    bool painted_ = false;
    bool shown_ = false;
    bool castsShadow_ = true;
    bool interior_ = false;
};

// The batches the view draws now, as a list model, so the scene makes and drops one Model at a time as batches load and
// leave instead of all of them at once.
class NativeBatchList : public QAbstractListModel {
    Q_OBJECT
public:
    explicit NativeBatchList(QObject* parent) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : static_cast<int>(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole + 1, "modelData"}}; }

    void add(NativeBatch* batch);
    void remove(NativeBatch* batch);
    void clear();

private:
    std::vector<NativeBatch*> rows_;
};

// The native building in the 3D view: the view scene core worked out (ViewScene.h) turned into Qt Quick 3D batches.
// It loads the shell, the site and the far version at once and an interior group only while the camera is inside that
// floor or the view is cut to it, swaps view levels of detail by distance, shows textures at the display size until
// the camera is close, and passes core's memory warning on. It only shows things, it never changes the plan.
class NativeViewModel : public QObject {
    Q_OBJECT
public:
    explicit NativeViewModel(QObject* parent = nullptr);
    ~NativeViewModel() override;

    // Takes a finished view scene and starts realizing the groups that show now.
    void setScene(std::shared_ptr<const plynth::ViewScene> view);

    QAbstractItemModel* batches() const { return list_; }
    // One map per material: key, baseColor (r, g, b, a), metallic, roughness, emission, alpha, alphaCutoff,
    // doubleSided and the image urls of the maps at the display size and in full ("" when none).
    const QVariantList& materials() const { return materialList_; }
    bool close() const { return close_; }
    // True while the camera is inside the building shell, where the sky must not light the rooms.
    bool inside() const { return inside_; }
    // The keys of the materials of the batches the camera is close to, which show their maps at full size.
    const QStringList& closeMaterials() const { return closeMaterials_; }
    // The few lights nearest the camera, one map each: x, y, z (scene metres), r, g, b, brightness, range, spot (bool),
    // angle (outer cone in degrees) and the aim as aimX, aimY, aimZ.
    const QVariantList& lights() const { return lights_; }
    QString warning() const;

    // Where the camera is, in scene metres (X right, Y up, Z toward the front of the plan).
    void setCamera(const QVector3D& scenePosition);
    // The roof switch, the floor the view is cut to (-1 for none) and the hidden floors, as the parts filter has them.
    void setFilter(bool showRoofs, int cutFloorIndex, const QSet<int>& hiddenFloors);

    // For checks: how many batches hold geometry now.
    int realizedBatches() const;

signals:
    // The first groups are in: the building can be drawn.
    void ready();
    void loadProgress(int done, int total);
    void batchesChanged();
    void closeChanged();
    void lightsChanged();
    void warningChanged();

private:
    void clearAll();
    void refresh();
    void pump();
    void realize(NativeBatch& batch);
    void release(NativeBatch& batch);
    void buildTable(NativeBatch& batch);
    void rebuildTables();
    void applyLevels();
    void pickLights();
    bool instanceWithin(const NativeBatch& batch, double reach) const;
    bool batchShown(const plynth::ViewBatch& batch) const;

    std::shared_ptr<const plynth::ViewScene> view_;
    std::vector<NativeBatch*> items_;
    std::vector<std::vector<NativeBatch*>> byGroup_;
    NativeBatchList* list_ = nullptr;
    QVariantList materialList_;
    struct Geometry {
        QPointer<ViewGeometry> geometry;
        int users = 0;
    };
    std::unordered_map<std::size_t, Geometry> geometries_;
    std::vector<bool> wanted_;
    std::deque<NativeBatch*> queue_;
    QTimer* refreshTimer_ = nullptr;
    QTimer* pumpTimer_ = nullptr;
    plynth::Vec3 camera_{0, 0, 1000};
    bool haveCamera_ = false;
    bool close_ = false;
    bool inside_ = false;
    std::array<double, 6> insideBox_{};
    QStringList closeMaterials_;
    QVariantList lights_;
    struct LightSpot {
        QVector3D position;
        QVector3D aim;
        std::array<float, 3> colour{1, 1, 1};
        float brightness = 1.0f;
        float range = 8.0f;
        bool spot = false;
        float angle = 40.0f;
        Id floor;
    };
    std::vector<LightSpot> lightSpots_;
    QStringList lightKeys_;
    bool readySent_ = false;
    int queued_ = 0;
    bool showRoofs_ = true;
    int cutFloor_ = -1;
    QSet<int> hidden_;
};

}
