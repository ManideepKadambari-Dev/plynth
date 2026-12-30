#include "OverlayRenderer.h"

#include "GraphicsProbe.h"
#include "ModelView.h"
#include "PreviewView.h"
#include "window/BackgroundTask.h"

#include <QTimer>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>

namespace plynth::app {

namespace {

constexpr double kMaxSide = 4096.0;
constexpr int kTimeoutMs = 30000;

}

// What the worker reads for one drawing.
struct OverlayRenderer::Drawing {
    QUrl model;
    double pixelsPerMetre = 1.0;
    QVector3D low;
    QVector3D high;
    int cut = -1;            // the floor the building is cut at, -1 for none
    float cutTop = 0.0f;     // the top of the building when it is cut there
    plynth::ViewSceneLoad loaded;
};

OverlayRenderer::OverlayRenderer(QObject* parent) : QObject(parent) {}

// Throws away a render that is still running.
OverlayRenderer::~OverlayRenderer()
{
    delete reader_.data();
    delete view_.data();
}

// Lets go of the read, which winds down by itself so the window does not wait for it, and of the hidden view.
void OverlayRenderer::cancel()
{
    if (BackgroundTask* old = reader_.data()) {
        reader_.clear();
        disconnect(old, nullptr, this, nullptr);
        connect(old, &BackgroundTask::finished, old, &QObject::deleteLater);
        old->cancel();
    }
    delete view_.data();
}

// Reads the building and works out which part of the plan it covers on a worker, then draws it.
void OverlayRenderer::render(const QUrl& model, const plynth::Plan& plan, double pixelsPerMetre, const QString& floorId)
{
    cancel();
    if (!appGraphics().ok || pixelsPerMetre <= 0.0) {
        emit failed();
        return;
    }
    auto drawing = std::make_shared<Drawing>();
    drawing->model = model;
    drawing->pixelsPerMetre = pixelsPerMetre;
    auto* reader = new BackgroundTask(nullptr, tr("Read the 3D overlay"), this);
    reader_ = reader;
    connect(reader, &BackgroundTask::finished, this, [this, reader, drawing](const QVariant& read, bool cancelled) {
        reader_.clear();
        reader->deleteLater();
        if (cancelled || !read.toBool())
            emit failed();
        else
            draw(drawing);
    });
    const std::filesystem::path glb = model.toLocalFile().toStdWString();
    const long long graphicsMemory = graphicsMemoryBytes();
    reader->start([drawing, plan, floorId, glb, graphicsMemory](std::stop_token stop, const std::function<void(const QString&, int)>&) {
        PreviewView::buildingBounds(plan, &drawing->low, &drawing->high);
        for (size_t i = 0; i < plan.floors.size(); ++i)
            if (!floorId.isEmpty() && plan.floors[i].id == floorId.toStdString())
                drawing->cut = static_cast<int>(i);
        if (drawing->cut >= 0) {
            QVector3D cutLow;
            QVector3D cutHigh;
            PreviewView::buildingBounds(plan, &cutLow, &cutHigh, drawing->cut, false);
            drawing->cutTop = cutHigh.y();
        }
        plynth::ViewSceneOptions options;
        options.textureCache = glb.parent_path() / "view_textures";
        options.graphicsMemory = graphicsMemory;
        drawing->loaded = plynth::loadViewScene(glb, options, stop);
        return QVariant(drawing->loaded.status.ok());
    });
}

// Makes the hidden flat view of the size of the part of the plan the building covers and gives it the building.
void OverlayRenderer::draw(const std::shared_ptr<Drawing>& drawing)
{
    const QVector3D& low = drawing->low;
    const QVector3D& high = drawing->high;
    const double pixelsPerMetre = drawing->pixelsPerMetre;

    // The part of the plan, in whole plan pixels, so that the picture lines up with the plan image.
    const double x0 = std::floor(low.x() * pixelsPerMetre);
    const double y0 = std::floor(low.z() * pixelsPerMetre);
    const double x1 = std::ceil(high.x() * pixelsPerMetre);
    const double y1 = std::ceil(high.z() * pixelsPerMetre);
    const double widthPlan = x1 - x0;
    const double heightPlan = y1 - y0;
    const double shrink = std::min(1.0, kMaxSide / std::max(widthPlan, heightPlan));
    sceneRect_ = QRectF(x0, y0, widthPlan, heightPlan);
    const int width = std::max(1, static_cast<int>(std::lround(widthPlan * shrink)));
    const int height = std::max(1, static_cast<int>(std::lround(heightPlan * shrink)));
    const double scale = pixelsPerMetre * shrink;

    auto* view = new ModelView(scale, nullptr);
    view_ = view;
    view->useBuiltMaterials(true);
    view->setAttribute(Qt::WA_DontShowOnScreen);
    view->setFixedSize(width, height);
    connect(view, &ModelView::pictureDrawn, this, [this]() { QTimer::singleShot(0, this, [this]() { finish(true); }); });
    connect(view, &ModelView::stateChanged, this, [this]() {
        if (!view_.isNull() && view_->state() == ModelView::State::Failed)
            finish(false);
    });
    view->show();
    const QVector3D boxLow(static_cast<float>(x0 / pixelsPerMetre), 0.0f, static_cast<float>(y0 / pixelsPerMetre));
    const QVector3D boxHigh(static_cast<float>(x1 / pixelsPerMetre), high.y(), static_cast<float>(y1 / pixelsPerMetre));
    view->setNativeModel(std::shared_ptr<const plynth::ViewScene>(drawing, &drawing->loaded.view), drawing->model, boxLow,
                         boxHigh);
    // A floor shows itself without the roofs, cut at that floor so the floors above do not hide it.
    if (drawing->cut >= 0)
        view->setPartFilter(false, drawing->cut, boxLow, QVector3D(boxHigh.x(), drawing->cutTop, boxHigh.z()), {});
    QTimer::singleShot(kTimeoutMs, view, [this, view]() {
        if (view_ == view)
            finish(view->state() == ModelView::State::Ready);
    });
}

// Takes the picture from the hidden view, or reports the failure, and removes the view.
void OverlayRenderer::finish(bool ok)
{
    if (view_.isNull())
        return;
    ModelView* view = view_.data();
    QImage image;
    if (ok)
        image = view->grabFramebuffer();
    view_.clear();
    view->deleteLater();
    if (ok && !image.isNull())
        emit ready(image, sceneRect_);
    else
        emit failed();
}

}
