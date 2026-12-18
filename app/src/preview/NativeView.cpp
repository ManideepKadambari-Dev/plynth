#include "NativeView.h"

#include <QElapsedTimer>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace plynth::app {

namespace {

constexpr int kRefreshMs = 120;
constexpr int kPumpBudgetMs = 12;
constexpr double kCloseNear = 5.0;
constexpr double kCloseFar = 8.0;
// An instance that starts this far below a floor's top still belongs to that floor.
constexpr double kFloorSlack = 0.05;

// A Plynth world point (X plan x, Y minus plan y, Z up) as a scene point (X right, Y up, Z toward the plan's front).
QVector3D toScene(double x, double y, double z)
{
    return QVector3D(static_cast<float>(x), static_cast<float>(z), static_cast<float>(-y));
}

// The mesh's indices and submeshes at a level: the view's own LOD when it has one, else the mesh itself.
void levelData(const plynth::ViewScene& view, std::size_t viewMesh, int level, const std::vector<std::uint32_t>** indices,
               const std::vector<plynth::NativeSubmesh>** submeshes)
{
    const plynth::ViewMesh& vm = view.meshes[viewMesh];
    const plynth::NativeMesh& mesh = view.scene->meshes[vm.mesh];
    *indices = &mesh.indices;
    *submeshes = &mesh.submeshes;
    if (level > 0 && static_cast<std::size_t>(level) < vm.lods.size() && !vm.lods[static_cast<std::size_t>(level)].indices.empty()) {
        *indices = &vm.lods[static_cast<std::size_t>(level)].indices;
        *submeshes = &vm.lods[static_cast<std::size_t>(level)].submeshes;
    }
}

// The distance in metres from a point to a batch's box, 0 inside it.
double boxDistance(const NativeBatch& batch, const plynth::Vec3& p)
{
    const double dx = std::max({batch.boxLow[0] - p.x, 0.0, p.x - batch.boxHigh[0]});
    const double dy = std::max({batch.boxLow[1] - p.y, 0.0, p.y - batch.boxHigh[1]});
    const double dz = std::max({batch.boxLow[2] - p.z, 0.0, p.z - batch.boxHigh[2]});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// One instance table entry from a column major Plynth transform: the matrix is turned into scene axes (X, Z, -Y).
QQuick3DInstancing::InstanceTableEntry tableEntry(const std::array<float, 16>& m, const std::array<float, 4>* tint)
{
    constexpr int pick[3] = {0, 2, 1};
    constexpr float sign[3] = {1.0f, 1.0f, -1.0f};
    float rows[3][4];
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b)
            rows[a][b] = sign[a] * sign[b] * m[static_cast<std::size_t>(pick[b] * 4 + pick[a])];
        rows[a][3] = sign[a] * m[static_cast<std::size_t>(12 + pick[a])];
    }
    QQuick3DInstancing::InstanceTableEntry entry;
    entry.row0 = QVector4D(rows[0][0], rows[0][1], rows[0][2], rows[0][3]);
    entry.row1 = QVector4D(rows[1][0], rows[1][1], rows[1][2], rows[1][3]);
    entry.row2 = QVector4D(rows[2][0], rows[2][1], rows[2][2], rows[2][3]);
    entry.color = QVector4D(1.0f, 1.0f, 1.0f, 1.0f);
    if (tint != nullptr) {
        const float r = (*tint)[0];
        const float g = (*tint)[1];
        const float b = (*tint)[2];
        if (r > 0.0f || g > 0.0f || b > 0.0f)
            entry.color = QVector4D(r, g, b, 1.0f);
    }
    entry.instanceData = QVector4D(0.0f, 0.0f, 0.0f, 0.0f);
    return entry;
}

QString urlOf(const std::filesystem::path& file)
{
    return file.empty() ? QString() : QUrl::fromLocalFile(QString::fromStdWString(file.wstring())).toString();
}

}

// Keeps the vertex data in scene axes and waits for a level.
ViewGeometry::ViewGeometry(std::shared_ptr<const plynth::ViewScene> view, std::size_t viewMesh, QObject* parent)
    : QQuick3DGeometry(nullptr), view_(std::move(view)), mesh_(viewMesh)
{
    setParent(parent);
    const plynth::NativeMesh& mesh = view_->scene->meshes[view_->meshes[mesh_].mesh];
    const std::size_t count = mesh.positions.size();
    tangents_ = !mesh.tangents.empty() && mesh.tangents.size() == count;
    const int floats = 8 + (tangents_ ? 6 : 0);
    stride_ = floats * static_cast<int>(sizeof(float));
    vertices_.resize(static_cast<qsizetype>(count) * stride_);
    float* out = reinterpret_cast<float*>(vertices_.data());
    const std::vector<plynth::Float2>* uv = mesh.uvs.empty() ? nullptr : &mesh.uvs[0];
    for (std::size_t i = 0; i < count; ++i) {
        const plynth::Float3& p = mesh.positions[i];
        const plynth::Float3 n = i < mesh.normals.size() ? mesh.normals[i] : plynth::Float3{0.0f, 0.0f, 1.0f};
        *out++ = p.x;
        *out++ = p.z;
        *out++ = -p.y;
        *out++ = n.x;
        *out++ = n.z;
        *out++ = -n.y;
        if (uv != nullptr && i < uv->size()) {
            *out++ = (*uv)[i].x;
            *out++ = (*uv)[i].y;
        } else {
            *out++ = 0.0f;
            *out++ = 0.0f;
        }
        if (tangents_) {
            const plynth::Float4& t = mesh.tangents[i];
            const QVector3D normal(n.x, n.z, -n.y);
            const QVector3D tangent(t.x, t.z, -t.y);
            const QVector3D binormal = QVector3D::crossProduct(normal, tangent) * (t.w < 0.0f ? -1.0f : 1.0f);
            *out++ = tangent.x();
            *out++ = tangent.y();
            *out++ = tangent.z();
            *out++ = binormal.x();
            *out++ = binormal.y();
            *out++ = binormal.z();
        }
    }
}

// Rebuilds the index data and subsets for a level. The vertex data is shared between levels.
void ViewGeometry::setLevel(int level)
{
    const plynth::ViewMesh& vm = view_->meshes[mesh_];
    const int top = std::max<int>(0, static_cast<int>(vm.lods.size()) - 1);
    level = std::clamp(level, 0, top);
    if (level == level_)
        return;
    level_ = level;
    clear();
    const std::vector<std::uint32_t>* indices = nullptr;
    const std::vector<plynth::NativeSubmesh>* submeshes = nullptr;
    levelData(*view_, mesh_, level, &indices, &submeshes);
    const plynth::NativeMesh& mesh = view_->scene->meshes[vm.mesh];
    setVertexData(vertices_);
    setStride(stride_);
    setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);
    addAttribute(QQuick3DGeometry::Attribute::PositionSemantic, 0, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::NormalSemantic, 3 * static_cast<int>(sizeof(float)),
                 QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::TexCoord0Semantic, 6 * static_cast<int>(sizeof(float)),
                 QQuick3DGeometry::Attribute::F32Type);
    if (tangents_) {
        addAttribute(QQuick3DGeometry::Attribute::TangentSemantic, 8 * static_cast<int>(sizeof(float)),
                     QQuick3DGeometry::Attribute::F32Type);
        addAttribute(QQuick3DGeometry::Attribute::BinormalSemantic, 11 * static_cast<int>(sizeof(float)),
                     QQuick3DGeometry::Attribute::F32Type);
    }
    addAttribute(QQuick3DGeometry::Attribute::IndexSemantic, 0, QQuick3DGeometry::Attribute::U32Type);
    setIndexData(QByteArray(reinterpret_cast<const char*>(indices->data()),
                            static_cast<qsizetype>(indices->size() * sizeof(std::uint32_t))));
    const QVector3D low = toScene(mesh.boundsMin.x, mesh.boundsMin.y, mesh.boundsMin.z);
    const QVector3D high = toScene(mesh.boundsMax.x, mesh.boundsMax.y, mesh.boundsMax.z);
    const QVector3D boxLow(std::min(low.x(), high.x()), std::min(low.y(), high.y()), std::min(low.z(), high.z()));
    const QVector3D boxHigh(std::max(low.x(), high.x()), std::max(low.y(), high.y()), std::max(low.z(), high.z()));
    setBounds(boxLow, boxHigh);
    for (const plynth::NativeSubmesh& sub : *submeshes)
        addSubset(static_cast<int>(sub.firstIndex), static_cast<int>(sub.indexCount), boxLow, boxHigh,
                  QString::fromStdString(sub.slot));
}

// Replaces the table and tells the renderer.
void ViewInstancing::setTable(const QByteArray& data, int count)
{
    table_ = data;
    count_ = count;
    markDirty();
}

QByteArray ViewInstancing::getInstanceBuffer(int* instanceCount)
{
    *instanceCount = count_;
    return table_;
}

NativeViewModel::NativeViewModel(QObject* parent) : QObject(parent)
{
    refreshTimer_ = new QTimer(this);
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(kRefreshMs);
    connect(refreshTimer_, &QTimer::timeout, this, &NativeViewModel::refresh);
    pumpTimer_ = new QTimer(this);
    pumpTimer_->setSingleShot(true);
    pumpTimer_->setInterval(0);
    connect(pumpTimer_, &QTimer::timeout, this, &NativeViewModel::pump);
}

NativeViewModel::~NativeViewModel() = default;

QString NativeViewModel::warning() const
{
    return view_ ? QString::fromStdString(view_->warning) : QString();
}

int NativeViewModel::realizedBatches() const
{
    return static_cast<int>(std::count_if(items_.begin(), items_.end(), [](const NativeBatch* b) { return b->realized; }));
}

// Drops every batch and geometry of the last scene.
void NativeViewModel::clearAll()
{
    queue_.clear();
    pumpTimer_->stop();
    refreshTimer_->stop();
    const std::vector<NativeBatch*> old = items_;
    items_.clear();
    byGroup_.clear();
    batchList_.clear();
    materialList_.clear();
    wanted_.clear();
    emit batchesChanged();
    for (NativeBatch* item : old) {
        if (item->instancing_)
            item->instancing_->deleteLater();
        item->deleteLater();
    }
    for (auto& entry : geometries_)
        if (entry.second.geometry)
            entry.second.geometry->deleteLater();
    geometries_.clear();
    readySent_ = false;
    queued_ = 0;
}

// Takes a finished view scene: makes the batch objects and the material list, then loads what shows now.
void NativeViewModel::setScene(std::shared_ptr<const plynth::ViewScene> view)
{
    clearAll();
    view_ = std::move(view);
    emit warningChanged();
    if (!view_ || !view_->scene) {
        emit closeChanged();
        emit ready();
        return;
    }

    std::unordered_map<std::string, const plynth::ViewTexture*> textures;
    for (const plynth::ViewTexture& texture : view_->textures)
        textures[texture.hash] = &texture;
    for (const plynth::NativeMaterial& material : view_->scene->materials) {
        QVariantMap entry;
        entry.insert(QStringLiteral("key"), QString::fromStdString(material.key));
        entry.insert(QStringLiteral("baseColor"),
                     QVariantList{material.baseColour[0], material.baseColour[1], material.baseColour[2], material.baseColour[3]});
        entry.insert(QStringLiteral("metallic"), material.metallic);
        entry.insert(QStringLiteral("roughness"), material.roughness);
        entry.insert(QStringLiteral("emission"),
                     QVariantList{material.emission[0] * material.emissionStrength,
                                  material.emission[1] * material.emissionStrength,
                                  material.emission[2] * material.emissionStrength});
        entry.insert(QStringLiteral("alpha"), material.alpha == plynth::NativeAlpha::Blend  ? QStringLiteral("blend")
                                              : material.alpha == plynth::NativeAlpha::Mask ? QStringLiteral("mask")
                                                                                            : QStringLiteral("opaque"));
        entry.insert(QStringLiteral("alphaCutoff"), material.alphaCutoff);
        entry.insert(QStringLiteral("doubleSided"), material.doubleSided);
        for (const plynth::LibraryTexture& texture : material.textures) {
            QString name;
            if (texture.role == "base_color")
                name = QStringLiteral("baseColorMap");
            else if (texture.role == "normal")
                name = QStringLiteral("normalMap");
            else if (texture.role == "orm")
                name = QStringLiteral("ormMap");
            else if (texture.role == "emission")
                name = QStringLiteral("emissionMap");
            else
                continue;
            const auto found = textures.find(texture.hash);
            const std::filesystem::path full = found != textures.end() ? found->second->full : texture.file;
            const std::filesystem::path display = found != textures.end() ? found->second->display : texture.file;
            entry.insert(name + QStringLiteral("Full"), urlOf(full.empty() ? texture.file : full));
            entry.insert(name + QStringLiteral("Display"), urlOf(display.empty() ? texture.file : display));
        }
        materialList_.append(entry);
    }

    byGroup_.resize(view_->groups.size());
    for (std::size_t g = 0; g < view_->groups.size(); ++g) {
        const plynth::ViewGroup& group = view_->groups[g];
        for (std::size_t b = 0; b < group.batches.size(); ++b) {
            const plynth::ViewBatch& source = group.batches[b];
            if (source.mesh >= view_->meshes.size() || source.transforms.empty())
                continue;
            auto* item = new NativeBatch(this);
            item->group = g;
            item->batch = b;
            item->mesh = source.mesh;
            for (const std::string& key : source.materials)
                item->materialKeys_.append(QString::fromStdString(key));
            const plynth::NativeMesh& mesh = view_->scene->meshes[view_->meshes[source.mesh].mesh];
            float low[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                            std::numeric_limits<float>::max()};
            float high[3] = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                             std::numeric_limits<float>::lowest()};
            item->lowZ.reserve(source.transforms.size());
            item->highZ.reserve(source.transforms.size());
            for (const std::array<float, 16>& m : source.transforms) {
                float zLow = std::numeric_limits<float>::max();
                float zHigh = std::numeric_limits<float>::lowest();
                for (int corner = 0; corner < 8; ++corner) {
                    const float x = (corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x;
                    const float y = (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y;
                    const float z = (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z;
                    const float wx = m[0] * x + m[4] * y + m[8] * z + m[12];
                    const float wy = m[1] * x + m[5] * y + m[9] * z + m[13];
                    const float wz = m[2] * x + m[6] * y + m[10] * z + m[14];
                    low[0] = std::min(low[0], wx);
                    high[0] = std::max(high[0], wx);
                    low[1] = std::min(low[1], wy);
                    high[1] = std::max(high[1], wy);
                    low[2] = std::min(low[2], wz);
                    high[2] = std::max(high[2], wz);
                    zLow = std::min(zLow, wz);
                    zHigh = std::max(zHigh, wz);
                }
                item->lowZ.push_back(zLow);
                item->highZ.push_back(zHigh);
            }
            for (int axis = 0; axis < 3; ++axis) {
                item->boxLow[static_cast<std::size_t>(axis)] = low[axis];
                item->boxHigh[static_cast<std::size_t>(axis)] = high[axis];
            }
            items_.push_back(item);
            byGroup_[g].push_back(item);
            batchList_.append(QVariant::fromValue(static_cast<QObject*>(item)));
        }
    }
    wanted_.assign(view_->groups.size(), false);
    emit batchesChanged();
    // The first look is from far away until the scene reports where its camera is.
    if (!haveCamera_) {
        double reach = 100.0;
        for (const NativeBatch* item : items_)
            reach = std::max<double>({reach, item->boxHigh[0] * 3.0, item->boxHigh[1] * 3.0, item->boxHigh[2] * 3.0});
        camera_ = plynth::Vec3{0.0, 0.0, reach};
    }
    refresh();
}

// Where the camera is: a refresh follows a moment after the last move.
void NativeViewModel::setCamera(const QVector3D& scenePosition)
{
    camera_ = plynth::Vec3{scenePosition.x(), -static_cast<double>(scenePosition.z()), scenePosition.y()};
    haveCamera_ = true;
    if (view_ && !refreshTimer_->isActive())
        refreshTimer_->start();
}

// Keeps the roof, cut and hidden floor choices and rebuilds the tables of the loaded batches.
void NativeViewModel::setFilter(bool showRoofs, int cutFloorIndex, const QSet<int>& hiddenFloors)
{
    if (showRoofs == showRoofs_ && cutFloorIndex == cutFloor_ && hiddenFloors == hidden_)
        return;
    const bool cutChanged = cutFloorIndex != cutFloor_;
    showRoofs_ = showRoofs;
    cutFloor_ = cutFloorIndex;
    hidden_ = hiddenFloors;
    if (!view_)
        return;
    rebuildTables();
    if (cutChanged)
        refresh();
}

// True when an instance stays visible for the roof switch, the cut floor and the hidden floors. A mesh above the cut
// floor's top (or above the highest floor for the roofs) goes, which takes the roofs and the floors above with it.
bool NativeViewModel::instanceShown(const NativeBatch& batch, std::size_t instance) const
{
    const std::vector<plynth::NativeFloor>& floors = view_->scene->floors;
    if (floors.empty())
        return true;
    const double low = batch.lowZ[instance];
    const double high = batch.highZ[instance];
    if (cutFloor_ >= 0 && static_cast<std::size_t>(cutFloor_) < floors.size() &&
        low >= floors[static_cast<std::size_t>(cutFloor_)].top - kFloorSlack)
        return false;
    if (!showRoofs_) {
        double top = floors.front().top;
        for (const plynth::NativeFloor& floor : floors)
            top = std::max(top, floor.top);
        if (low >= top - kFloorSlack)
            return false;
    }
    const double middle = (low + high) / 2.0;
    for (const int index : hidden_) {
        if (index < 0 || static_cast<std::size_t>(index) >= floors.size())
            continue;
        const plynth::NativeFloor& floor = floors[static_cast<std::size_t>(index)];
        if (middle >= floor.elevation && middle < floor.top)
            return false;
    }
    return true;
}

// Writes the instance table of a batch from the instances that stay visible.
void NativeViewModel::buildTable(NativeBatch& batch)
{
    const plynth::ViewBatch& source = view_->groups[batch.group].batches[batch.batch];
    QByteArray data;
    data.reserve(static_cast<qsizetype>(source.transforms.size() * sizeof(QQuick3DInstancing::InstanceTableEntry)));
    int count = 0;
    for (std::size_t i = 0; i < source.transforms.size(); ++i) {
        if (!instanceShown(batch, i))
            continue;
        const std::array<float, 4>* tint = i < source.tints.size() ? &source.tints[i] : nullptr;
        const QQuick3DInstancing::InstanceTableEntry entry = tableEntry(source.transforms[i], tint);
        data.append(reinterpret_cast<const char*>(&entry), sizeof(entry));
        ++count;
    }
    if (batch.instancing_)
        batch.instancing_->setTable(data, count);
}

void NativeViewModel::rebuildTables()
{
    for (NativeBatch* item : items_)
        if (item->realized)
            buildTable(*item);
}

// Loads one batch: its geometry (shared by every batch of the mesh), its table and its materials.
void NativeViewModel::realize(NativeBatch& batch)
{
    if (batch.realized)
        return;
    Geometry& entry = geometries_[batch.mesh];
    if (!entry.geometry) {
        entry.geometry = new ViewGeometry(view_, batch.mesh, this);
        entry.users = 0;
        entry.geometry->setLevel(static_cast<int>(plynth::viewLodFor(view_->meshes[batch.mesh], boxDistance(batch, camera_))));
    }
    ++entry.users;
    batch.geometry_ = entry.geometry.data();
    batch.instancing_ = new ViewInstancing(this);
    batch.realized = true;
    buildTable(batch);
    batch.shown_ = true;
    emit batch.changed();
}

// Frees a batch's geometry when no other batch of its mesh uses it.
void NativeViewModel::release(NativeBatch& batch)
{
    if (!batch.realized)
        return;
    batch.realized = false;
    batch.shown_ = false;
    if (batch.geometry_) {
        const auto it = geometries_.find(batch.mesh);
        if (it != geometries_.end() && --it->second.users <= 0) {
            if (it->second.geometry)
                it->second.geometry->deleteLater();
            geometries_.erase(it);
        }
    }
    batch.geometry_ = nullptr;
    if (batch.instancing_)
        batch.instancing_->deleteLater();
    batch.instancing_ = nullptr;
    emit batch.changed();
}

// Chooses the groups to show for the camera, queues the ones that are new and frees the ones that left.
void NativeViewModel::refresh()
{
    if (!view_ || !view_->scene)
        return;
    plynth::ViewCamera camera;
    camera.position = camera_;
    if (cutFloor_ >= 0 && static_cast<std::size_t>(cutFloor_) < view_->scene->floors.size())
        camera.cutFloor = view_->scene->floors[static_cast<std::size_t>(cutFloor_)].id;
    std::vector<bool> now(view_->groups.size(), false);
    for (const std::size_t index : plynth::visibleViewGroups(*view_, camera))
        if (index < now.size())
            now[index] = true;
    for (std::size_t g = 0; g < now.size(); ++g) {
        if (now[g] == wanted_[g])
            continue;
        for (NativeBatch* item : byGroup_[g]) {
            if (now[g]) {
                queue_.push_back(item);
                ++queued_;
            } else {
                queue_.erase(std::remove(queue_.begin(), queue_.end(), item), queue_.end());
                release(*item);
            }
        }
    }
    wanted_ = now;
    if (!queue_.empty())
        pumpTimer_->start();
    else if (!readySent_) {
        readySent_ = true;
        emit ready();
    }
    applyLevels();
}

// Loads queued batches for a few milliseconds, then lets the window draw and input run before the next ones.
void NativeViewModel::pump()
{
    QElapsedTimer clock;
    clock.start();
    while (!queue_.empty() && clock.elapsed() < kPumpBudgetMs) {
        NativeBatch* item = queue_.front();
        queue_.pop_front();
        realize(*item);
    }
    emit loadProgress(queued_ - static_cast<int>(queue_.size()), queued_);
    if (!queue_.empty()) {
        pumpTimer_->start();
        return;
    }
    queued_ = 0;
    if (!readySent_) {
        readySent_ = true;
        emit ready();
    }
    applyLevels();
}

// Swaps each loaded mesh to the level for its nearest batch and switches the textures to full size when the camera
// is close to any batch.
void NativeViewModel::applyLevels()
{
    std::unordered_map<std::size_t, double> nearest;
    double closest = std::numeric_limits<double>::max();
    for (const NativeBatch* item : items_) {
        if (!item->realized)
            continue;
        const double distance = boxDistance(*item, camera_);
        closest = std::min(closest, distance);
        const auto found = nearest.find(item->mesh);
        if (found == nearest.end() || distance < found->second)
            nearest[item->mesh] = distance;
    }
    if (view_->scene != nullptr) {
        for (auto& entry : geometries_) {
            const auto found = nearest.find(entry.first);
            if (found == nearest.end() || !entry.second.geometry)
                continue;
            entry.second.geometry->setLevel(static_cast<int>(plynth::viewLodFor(view_->meshes[entry.first], found->second)));
        }
    }
    const bool close = closest < (close_ ? kCloseFar : kCloseNear);
    if (close != close_) {
        close_ = close;
        emit closeChanged();
    }
}

}
