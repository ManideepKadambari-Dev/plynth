#pragma once

#include "theme/Theme.h"
#include "widgets/DialogFrame.h"

#include <plynth/core/Library.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/native/AssetOptimize.h>

#include <QString>

#include <filesystem>
#include <functional>
#include <memory>

class QCheckBox;
class QGridLayout;
class QLabel;
class QSlider;
class QStackedWidget;

namespace plynth::app {

class BackgroundTask;
class ModelView;
class ProgressLine;
struct DisplayLoad;

// The Lighter copy window of one asset: the original and the copy side by side with one shared camera, a Detail slider
// that makes the copy, and the choice between the two. Reading, making and choosing run on worker threads. The original
// is never changed, and nothing uses the copy before the user accepts it.
class LighterCompare : public DialogFrame {
    Q_OBJECT
public:
    LighterCompare(const plynth::LibraryPaths& library, const plynth::AssetRecord& record, QWidget* parent = nullptr);

    QString assetId() const { return id_; }
    // True while a copy is being made.
    bool making() const;
    // Shows both models as bare edges.
    void setWireframe(bool on);
    // For checks only: moves both cameras near once the models are shown.
    void lookClose() { close_ = true; }
    // Stops the work without asking and closes the window, which goes once its threads have ended.
    void closeNow();
    // For checks only: true when both models are drawn, or have nothing to draw.
    bool pictureReady() const;

    void accept() override;
    void reject() override;

signals:
    // The library uses another model for this asset from now on: the copy, or the original again.
    void modelChanged(const QString& assetId, bool lighter);

private:
    struct Side {
        QLabel* facts = nullptr;
        QLabel* note = nullptr;
        ModelView* view = nullptr;
        BackgroundTask* reader = nullptr;
        std::shared_ptr<DisplayLoad> load;
        std::filesystem::path file;
        bool shown = false;
        bool again = false; // the file changed while it was read
    };

    void buildSide(Side& side, QGridLayout* grid, int column, const QString& heading, const QString& tip);
    void link(Side& from, Side& to);
    void read(Side& side, const QString& text);
    void showRead(Side& side, bool cancelled);
    void loadCopy();
    void make();
    void made(bool cancelled, bool ended);
    void choose(bool useCopy);
    void takeInfo(const plynth::LighterInfo& info);
    void updateDetail();
    void updateChoices();
    void say(const QString& text, Tone tone);
    void leaveWhenIdle();

    std::filesystem::path library_;
    std::filesystem::path folder_;
    std::string assetId_;
    QString id_;
    QString name_;
    long long recordTriangles_ = 0;
    plynth::LighterInfo info_;
    bool inUse_ = false;
    bool syncing_ = false;
    bool closing_ = false;
    Side original_;
    Side copy_;
    QCheckBox* wireframe_ = nullptr;
    bool close_ = false;
    QSlider* detail_ = nullptr;
    QLabel* limit_ = nullptr;
    QPushButton* make_ = nullptr;
    QStackedWidget* state_ = nullptr;
    QLabel* text_ = nullptr;
    ProgressLine* progress_ = nullptr;
    QPushButton* use_ = nullptr;
    QPushButton* keep_ = nullptr;
    QPushButton* back_ = nullptr;
    BackgroundTask* maker_ = nullptr;
    BackgroundTask* chooser_ = nullptr;
    std::shared_ptr<plynth::LighterInfo> result_;
    std::shared_ptr<plynth::Status> chosen_;
};

}
