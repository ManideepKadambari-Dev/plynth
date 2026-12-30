#pragma once

#include <plynth/core/Plan.h>

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QUrl>

#include <memory>

namespace plynth::app {

class BackgroundTask;
class ModelView;

// Draws the built building once, flat from above, into an image that lines up with the plan image: world
// (X, Y) lands on plan pixel (X, Y) times pixels per metre. It runs the same 3D scene as the 3D page in a
// hidden widget and never changes the plan.
class OverlayRenderer : public QObject {
    Q_OBJECT
public:
    explicit OverlayRenderer(QObject* parent = nullptr);
    ~OverlayRenderer() override;

    // Starts drawing: a worker reads the building, then a hidden view draws it. The result comes back as ready or
    // failed. A call while one runs replaces it.
    // With a floor id it draws only that floor's storey part when the build has parts.
    void render(const QUrl& model, const plynth::Plan& plan, double pixelsPerMetre, const QString& floorId = QString());
    // Drops a drawing that still runs. Neither ready nor failed comes for it.
    void cancel();
    bool busy() const { return !reader_.isNull() || !view_.isNull(); }

signals:
    // The picture and the place it covers, in plan image pixels.
    void ready(const QImage& image, const QRectF& sceneRect);
    void failed();

private:
    struct Drawing;
    void draw(const std::shared_ptr<Drawing>& drawing);
    void finish(bool ok);

    QPointer<BackgroundTask> reader_; // reads the building, null once the view has it
    QPointer<ModelView> view_;
    QRectF sceneRect_;
};

}
