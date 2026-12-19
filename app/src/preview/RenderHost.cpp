#include "RenderHost.h"

#include "GraphicsProbe.h"
#include "ModelView.h"
#include "PreviewView.h"
#include "theme/Theme.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::app {

namespace {

constexpr int kPollMs = 50;
constexpr int kColourTolerance = 12;

// Swallows a Qt message, so nothing but the answer reaches the console.
void dropMessage(QtMsgType, const QMessageLogContext&, const QString&)
{
}

// Starts the application a render needs when the program runs as a command. Pixels are not scaled for the
// screen, so the picture has exactly the asked size.
std::unique_ptr<QApplication> startApplication()
{
    if (QCoreApplication::instance() != nullptr)
        return nullptr;
    qInstallMessageHandler(dropMessage);
    if (qEnvironmentVariableIsEmpty("QT_ENABLE_HIGHDPI_SCALING"))
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
    static int argc = 1;
    static char name[] = "plynth";
    static char* argv[] = {name, nullptr};
    auto app = std::make_unique<QApplication>(argc, argv);
    // The same colors and lights as the 3D page, which reads them from the theme file the app loads at start.
    Theme::instance().load(QStringLiteral(":/themes/ink-and-slate.json"));
    return app;
}

// Turns Qt text into core text.
std::string toCore(const QString& text)
{
    const QByteArray bytes = text.toUtf8();
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

// Says whether a picture shows anything but the background: a few pixels must differ from the Ground color.
bool showsSomething(const QImage& picture, const QColor& ground)
{
    const QImage image = picture.convertToFormat(QImage::Format_RGB32);
    const long long needed = std::max<long long>(16, static_cast<long long>(image.width()) * image.height() / 1000);
    long long differing = 0;
    for (int y = 0; y < image.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = row[x];
            const int d = std::max({std::abs(qRed(p) - ground.red()), std::abs(qGreen(p) - ground.green()),
                                    std::abs(qBlue(p) - ground.blue())});
            if (d > kColourTolerance && ++differing >= needed)
                return true;
        }
    }
    return false;
}

// One picture drawn by a hidden view while the event loop of the program runs. It answers once, then removes
// itself.
class ShotRun : public QObject {
public:
    ShotRun(const plynth::RenderShot& shot, std::stop_token stop, std::function<void(const plynth::Status&)> done,
            QObject* parent)
        : QObject(parent), plan_(shot.plan), png_(shot.temporaryPng), timeout_(shot.timeout), stop_(std::move(stop)),
          done_(std::move(done))
    {
    }

    // Loads the build into a hidden view of the shot's size and waits, without blocking, until it has been drawn.
    void start()
    {
        const plynth::GraphicsProbe& graphics = appGraphics();
        if (!graphics.ok) {
            answer(plynth::fail(plynth::ErrorCode::GraphicsUnavailable,
                                graphics.problem.empty() ? std::string("The 3D view cannot start.") : graphics.problem));
            return;
        }
        const int width = plan_.options.width;
        const int height = plan_.options.height;
        view_ = std::make_unique<ModelView>(false, true);
        if (view_->status() == QQuickWidget::Error) {
            answer(plynth::fail(plynth::ErrorCode::GraphicsUnavailable, toCore(view_->errorText())));
            return;
        }
        ModelView* view = view_.get();
        view->useBuiltMaterials(true);
        view->setAttribute(Qt::WA_DontShowOnScreen);
        view->setFixedSize(width, height);
        view->show();

        QVector3D low;
        QVector3D high;
        PreviewView::buildingBounds(plan_.built, &low, &high);
        QVector3D frameHigh = high;
        if (plan_.cutFloorIndex >= 0) {
            QVector3D cutLow;
            QVector3D cutHigh;
            PreviewView::buildingBounds(plan_.built, &cutLow, &cutHigh, plan_.cutFloorIndex, false);
            frameHigh = QVector3D(high.x(), cutHigh.y(), high.z());
        }
        plynth::ViewSceneOptions viewOptions;
        viewOptions.textureCache = plan_.glb.parent_path() / "view_textures";
        auto loaded = std::make_shared<plynth::ViewSceneLoad>(plynth::loadViewScene(plan_.glb, viewOptions, stop_));
        if (!loaded->status.ok()) {
            answer(plynth::fail(plynth::ErrorCode::RenderFailed, "The building could not be read: " + loaded->status.message));
            return;
        }

        view->setLighting(plan_.lighting);
        view->setAngle(plan_.options.yaw.value_or(45.0), plan_.options.pitch.value_or(25.0));
        view->setNativeModel(std::shared_ptr<const plynth::ViewScene>(loaded, &loaded->view),
                             QUrl::fromLocalFile(QString::fromStdWString(plan_.glb.wstring())), low, high);
        QSet<int> hidden;
        for (int index : plan_.hiddenFloorIndexes)
            hidden.insert(index);
        view->setPartFilter(plan_.options.showRoofs, plan_.cutFloorIndex, low, frameHigh, hidden);
        if (plan_.camera) {
            const plynth::RenderCamera& camera = *plan_.camera;
            view->setCamera(ModelView::fromBuildWorld(camera.position.x, camera.position.y, camera.position.z),
                            ModelView::fromBuildWorld(camera.target.x, camera.target.y, camera.target.z),
                            camera.fieldOfView);
        }
        if (!plan_.showOnly.empty()) {
            QStringList names;
            for (const std::string& name : plan_.showOnly)
                names.append(QString::fromStdString(name));
            view->setShowOnly(names);
        }

        QObject::connect(view, &ModelView::pictureDrawn, this,
                         [this]() { QTimer::singleShot(0, this, [this]() { finish(End::Drawn); }); });
        QObject::connect(view, &ModelView::stateChanged, this, [this]() {
            if (view_ && view_->state() == ModelView::State::Failed)
                finish(End::Failed);
        });
        clock_.start();
        poll_ = new QTimer(this);
        poll_->setInterval(kPollMs);
        const qint64 limitMs = std::chrono::duration_cast<std::chrono::milliseconds>(timeout_).count();
        QObject::connect(poll_, &QTimer::timeout, this, [this, limitMs]() {
            if (stop_.stop_requested())
                finish(End::Stopped);
            else if (clock_.elapsed() > limitMs)
                finish(End::TimedOut);
        });
        poll_->start();
        if (view->state() == ModelView::State::Failed)
            QTimer::singleShot(0, this, [this]() { finish(End::Failed); });
    }

private:
    enum class End { Drawn, Failed, TimedOut, Stopped };

    // Saves the picture or works out why there is none, then answers.
    void finish(End end)
    {
        if (answered_ || !view_)
            return;
        ModelView* view = view_.get();
        const int width = plan_.options.width;
        const int height = plan_.options.height;
        plynth::Status result;
        if (end == End::Stopped) {
            result = plynth::fail(plynth::ErrorCode::Cancelled, "The render was stopped.");
        } else if (end == End::TimedOut) {
            result = plynth::fail(plynth::ErrorCode::RenderFailed, "The 3D view did not finish the picture within " +
                                                                       std::to_string(timeout_.count()) + " seconds.");
        } else if (end == End::Failed) {
            result = plynth::fail(plynth::ErrorCode::RenderFailed, toCore(view->errorText()));
        } else if (!plan_.showOnly.empty() && view->showOnlyMatched() == 0) {
            // The native view has no object names yet. Hiding by name then has nothing to work on,
            // and a picture of the whole building would be wrong for a render of one item.
            result = plynth::fail(plynth::ErrorCode::RenderFailed,
                                  "The 3D view could not find the object names of the build in the loaded model, so "
                                  "it cannot show one item alone.");
        } else {
            QImage image = view->grabFramebuffer();
            if (!image.isNull() && image.size() != QSize(width, height))
                image = image.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            if (image.isNull()) {
                result = plynth::fail(plynth::ErrorCode::RenderFailed, "The 3D view gave no picture.");
            } else if (!showsSomething(image, Theme::instance().ground())) {
                result = plynth::fail(plynth::ErrorCode::RenderFailed,
                                      "The 3D view drew only the background. The building may be empty or the "
                                      "graphics driver may have failed.");
            } else {
                QImage flat = image.convertToFormat(QImage::Format_RGB32);
                flat.setDevicePixelRatio(1.0);
                if (!flat.save(QString::fromStdWString(png_.wstring()), "PNG"))
                    result = plynth::fail(plynth::ErrorCode::CannotWrite, "The picture could not be written.");
            }
        }
        answer(result);
    }

    // Removes the hidden view and gives the status to the caller once, on a later turn of the event loop.
    void answer(const plynth::Status& status)
    {
        if (answered_)
            return;
        answered_ = true;
        if (poll_ != nullptr)
            poll_->stop();
        QTimer::singleShot(0, this, [this, status]() {
            view_.reset();
            const std::function<void(const plynth::Status&)> done = std::move(done_);
            deleteLater();
            if (done)
                done(status);
        });
    }

    plynth::RenderPlan plan_;
    std::filesystem::path png_;
    std::chrono::seconds timeout_;
    std::stop_token stop_;
    std::function<void(const plynth::Status&)> done_;
    std::unique_ptr<ModelView> view_;
    QTimer* poll_ = nullptr;
    QElapsedTimer clock_;
    bool answered_ = false;
};

}

// Starts a ShotRun that belongs to context, so it goes away with it.
void startShot(const plynth::RenderShot& shot, std::stop_token stop, QObject* context,
               std::function<void(const plynth::Status&)> done)
{
    auto* run = new ShotRun(shot, std::move(stop), std::move(done), context);
    run->start();
}

// Draws one shot and waits for it in a local event loop. Only the command line uses this; the window uses
// startShot, so it never runs a nested event loop.
plynth::Status renderShot(const plynth::RenderShot& shot, std::stop_token stop)
{
    const std::unique_ptr<QApplication> ownApp = startApplication();
    std::optional<plynth::Status> result;
    QEventLoop loop;
    startShot(shot, stop, nullptr, [&result, &loop](const plynth::Status& status) {
        result = status;
        loop.quit();
    });
    if (!result)
        loop.exec();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return result.value_or(plynth::fail(plynth::ErrorCode::RenderFailed, "The 3D view gave no picture."));
}

}
