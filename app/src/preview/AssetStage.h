#pragma once

#include <plynth/core/catalog/AssetCatalog.h>

#include <QString>
#include <QVariantList>
#include <QWidget>

#include <filesystem>
#include <memory>

class QLabel;

namespace plynth::app {

class BackgroundTask;
class ModelView;
struct DisplayLoad;

// A square place that shows an asset: its thumbnail label on top, and the live 3D model behind it. The label
// goes away once the model is drawn, and stays when the asset has no asset.fbx or the load fails. A heavy asset and
// one that uses its lighter copy are read from their GLB in the background, so choosing them never holds the window.
class AssetStage : public QWidget {
    Q_OBJECT
public:
    // interactive lets the mouse orbit and zoom the model. side is the width and height in pixels.
    AssetStage(bool interactive, int side, QWidget* parent = nullptr);

    ~AssetStage() override;

    // The label the host fills with the thumbnail or the reason there is none.
    QLabel* thumbnail() const { return thumb_; }
    // Loads the model of the record behind the thumbnail, or keeps only the thumbnail.
    void showModel(const plynth::AssetRecord& record);
    // Drops the model.
    void clearModel();
    // True when nothing is loading or the model has been drawn.
    bool pictureReady() const;
    // True while a file of the asset is open on the worker thread, so the asset cannot be deleted.
    bool reading() const;

private:
    void ensureView();
    void showGlb(const std::filesystem::path& glb);
    void readGlb();
    void glbRead(bool cancelled);
    void dropGlb();
    static QVariantList assetMaterials(const plynth::AssetRecord& record);

    bool interactive_;
    QLabel* thumb_ = nullptr;
    ModelView* view_ = nullptr;
    BackgroundTask* reader_ = nullptr;
    std::shared_ptr<DisplayLoad> load_;
    std::filesystem::path wantedGlb_; // the GLB to show, empty for none
    QString wantedKey_;               // the file with its size and time, so a changed one is read again
    QString readKey_;                 // what the reader works on
    QString shownKey_;                // what the view shows
};

}
