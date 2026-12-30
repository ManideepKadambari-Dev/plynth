#include "OverlayRenderer.h"

#include "GraphicsProbe.h"
#include "ModelView.h"
#include "PreviewView.h"

#include <QTimer>

#include <algorithm>
#include <cmath>

namespace plynth::app {

namespace {

constexpr double kMaxSide = 4096.0;
constexpr int kTimeoutMs = 30000;

}

OverlayRenderer::OverlayRenderer(QObject* parent) : QObject(parent) {}

// Throws away a render that is still running.
OverlayRenderer::~OverlayRenderer()
{
    delete view_.data();
}

// Works out which part of the plan the building covers, makes the hidden flat view of that size and loads the
// model into it.
void OverlayRenderer::render(const QUrl& model, const plynth::Plan& plan, double pixelsPerMetre, const QString& floorId)
{
    delete view_.data();
    if (!appGraphics().ok || pixelsPerMetre <= 0.0) {
        emit failed();
        return;
    }
    QVector3D low;
    QVector3D high;
    PreviewView::buildingBounds(plan, &low, &high);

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
    plynth::ViewSceneOptions viewOptions;
    const std::filesystem::path glb = model.toLocalFile().toStdWString();
    viewOptions.textureCache = glb.parent_path() / "view_textures";
    viewOptions.graphicsMemory = graphicsMemoryBytes();
    auto loaded = std::make_shared<plynth::ViewSceneLoad>(plynth::loadViewScene(glb, viewOptions));
    if (!loaded->status.ok()) {
        delete view;
        view_.clear();
        emit failed();
        return;
    }
    view->setNativeModel(std::shared_ptr<const plynth::ViewScene>(loaded, &loaded->view), model, boxLow, boxHigh);
    // A floor shows itself without the roofs, cut at that floor so the floors above do not hide it.
    if (!floorId.isEmpty()) {
        int cut = -1;
        for (size_t i = 0; i < plan.floors.size(); ++i)
            if (plan.floors[i].id == floorId.toStdString())
                cut = static_cast<int>(i);
        if (cut >= 0) {
            QVector3D cutLow;
            QVector3D cutHigh;
            PreviewView::buildingBounds(plan, &cutLow, &cutHigh, cut, false);
            view->setPartFilter(false, cut, boxLow, QVector3D(boxHigh.x(), cutHigh.y(), boxHigh.z()), {});
        }
    }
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
