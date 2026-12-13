#pragma once

#include "widgets/DialogFrame.h"

#include <QString>

class QCheckBox;
class QComboBox;

namespace plynth::app {

// The import options every way of importing a model offers: two quarter turns, the bake size, the surface
// bake and the normal map type. The values are the ones the Fab zip window and the command line use.
struct ImportOptions {
    int rotateX = 0;
    int rotateY = 0;
    int bakeSize = 0; // 0 follows the largest source image
    bool surfaceBake = true;
    QString normal = QStringLiteral("auto"); // auto, opengl or directx
};

// A small dialog shown before files are queued for import. It starts from the options used last in this
// session, so the usual choice is one click or Enter.
class ImportOptionsDialog : public DialogFrame {
    Q_OBJECT
public:
    ImportOptionsDialog(const QString& what, QWidget* parent = nullptr);

    ImportOptions options() const;

    // The options used last in this session. Imports that are not asked about use these.
    static ImportOptions& session();
    // Asks, then keeps the answer as the session options. False when the user cancels.
    static bool ask(const QString& what, QWidget* parent);

private:
    QComboBox* turnX_ = nullptr;
    QComboBox* turnY_ = nullptr;
    QComboBox* bake_ = nullptr;
    QCheckBox* surface_ = nullptr;
    QComboBox* normal_ = nullptr;
};

}
