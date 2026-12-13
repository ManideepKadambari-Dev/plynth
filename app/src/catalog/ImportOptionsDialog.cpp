#include "ImportOptionsDialog.h"

#include "theme/Theme.h"
#include "theme/WheelGuard.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/catalog/MaterialJobs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

// Builds the five controls from the options used last, in two sections on one label grid.
ImportOptionsDialog::ImportOptionsDialog(const QString& what, QWidget* parent)
    : DialogFrame(tr("Import options"),
                  tr("Options for %1. Turn a model that lies on its back or its side upright, and choose how "
                     "materials are baked.")
                      .arg(what),
                  parent)
{
    const Theme& t = Theme::instance();
    setModal(true);

    const ImportOptions& last = session();
    auto* model = new InspectorSection(tr("Model"), this);
    const auto turn = [&](const QString& label, int value, const QString& tip) {
        auto* combo = new QComboBox(this);
        combo->setStyle(t.controlStyle());
        for (const int degrees : {0, 90, 180, 270})
            combo->addItem(tr("%1 degrees").arg(degrees), degrees);
        combo->setCurrentIndex(std::max(0, combo->findData(value)));
        combo->setToolTip(tip);
        WheelGuard::guard(combo);
        model->addRow(label, combo);
        return combo;
    };
    turnX_ = turn(tr("Turn X"), last.rotateX, tr("Turn about the X axis first. Use 90 for a model that lies on its back"));
    turnY_ = turn(tr("Turn Y"), last.rotateY, tr("Turn about the Y axis, after Turn X"));
    content()->addWidget(model);

    auto* baking = new InspectorSection(tr("Materials"), this);
    bake_ = new QComboBox(this);
    bake_->setStyle(t.controlStyle());
    bake_->addItem(tr("Match the source"), plynth::kAutoBakeSize);
    for (int pixels = plynth::kMinBakeSize; pixels <= plynth::kMaxBakeSize; pixels *= 2)
        bake_->addItem(tr("%1 pixels").arg(pixels), pixels);
    bake_->setCurrentIndex(std::max(0, bake_->findData(last.bakeSize)));
    bake_->setToolTip(tr("Pixels across a texture made by baking a material. Match the source keeps the size of the largest image the material uses. Larger is sharper and slower."));
    WheelGuard::guard(bake_);
    baking->addRow(tr("Bake size"), bake_);

    surface_ = new QCheckBox(tr("Bake over the model's surface"), this);
    surface_->setStyle(t.controlStyle());
    surface_->setChecked(last.surfaceBake);
    surface_->setToolTip(tr("On: a material that uses object or generated coordinates is baked over the model, so the "
                            "maps match how it looked. Off: it is baked over a flat square and may look different."));
    baking->addWide(surface_);

    normal_ = new QComboBox(this);
    normal_->setStyle(t.controlStyle());
    normal_->addItem(tr("Automatic (from the file names)"), QStringLiteral("auto"));
    normal_->addItem(tr("OpenGL"), QStringLiteral("opengl"));
    normal_->addItem(tr("DirectX (flips green)"), QStringLiteral("directx"));
    normal_->setCurrentIndex(std::max(0, normal_->findData(last.normal)));
    normal_->setToolTip(tr("The type of the model's normal maps. Pick DirectX when bumps look pushed in, as with many "
                           "models made for Unreal. A map with dx in its name is found by itself"));
    WheelGuard::guard(normal_);
    baking->addRow(tr("Normal maps"), normal_);
    content()->addWidget(baking);
    content()->addStretch(1);

    QPushButton* go = setMainAction(tr("Import"));
    QPushButton* cancel = setCancel();
    go->setToolTip(tr("Add the files to the import queue with these options"));
    cancel->setToolTip(tr("Close without importing anything"));
    turnX_->setFocus();
}

// The values the user chose.
ImportOptions ImportOptionsDialog::options() const
{
    ImportOptions out;
    out.rotateX = turnX_->currentData().toInt();
    out.rotateY = turnY_->currentData().toInt();
    out.bakeSize = bake_->currentData().toInt();
    out.surfaceBake = surface_->isChecked();
    out.normal = normal_->currentData().toString();
    return out;
}

// The options kept for this session.
ImportOptions& ImportOptionsDialog::session()
{
    static ImportOptions kept;
    return kept;
}

// Shows the dialog and keeps the answer for the session.
bool ImportOptionsDialog::ask(const QString& what, QWidget* parent)
{
    ImportOptionsDialog dialog(what, parent);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    session() = dialog.options();
    return true;
}

}
