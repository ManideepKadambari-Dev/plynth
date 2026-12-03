#include "ImportOptionsDialog.h"

#include "theme/Theme.h"
#include "theme/WheelGuard.h"

#include <plynth/core/catalog/MaterialJobs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

// Builds the four controls from the options used last.
ImportOptionsDialog::ImportOptionsDialog(const QString& what, QWidget* parent) : QDialog(parent)
{
    const Theme& t = Theme::instance();
    setWindowTitle(tr("Import options"));
    setModal(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(t.dialogMargin(), t.dialogMargin(), t.dialogMargin(), t.dialogMargin());
    layout->setSpacing(t.unit() * 2);

    auto* note = new QLabel(tr("Options for %1. Turn a model that lies on its back or its side upright, and choose "
                               "how materials are baked.")
                                .arg(what),
                            this);
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    note->setFont(t.uiFont(t.sizeNormal()));
    layout->addWidget(note);

    const ImportOptions& last = session();
    auto* form = new QFormLayout();
    form->setSpacing(t.unit() * 2);
    const auto turn = [&](const QString& label, int value, const QString& tip) {
        auto* combo = new QComboBox(this);
        combo->setStyle(t.controlStyle());
        combo->setFont(t.uiFont(t.sizeNormal()));
        for (const int degrees : {0, 90, 180, 270})
            combo->addItem(tr("%1 degrees").arg(degrees), degrees);
        combo->setCurrentIndex(std::max(0, combo->findData(value)));
        combo->setToolTip(tip);
        WheelGuard::guard(combo);
        auto* name = new QLabel(label, this);
        name->setFont(t.uiFont(t.sizeNormal()));
        name->setToolTip(tip);
        form->addRow(name, combo);
        return combo;
    };
    turnX_ = turn(tr("Turn X"), last.rotateX, tr("Turn about the X axis first. Use 90 for a model that lies on its back"));
    turnY_ = turn(tr("Turn Y"), last.rotateY, tr("Turn about the Y axis, after Turn X"));

    bake_ = new QComboBox(this);
    bake_->setStyle(t.controlStyle());
    bake_->setFont(t.uiFont(t.sizeNormal()));
    bake_->addItem(tr("Match the source"), plynth::kAutoBakeSize);
    for (int pixels = plynth::kMinBakeSize; pixels <= plynth::kMaxBakeSize; pixels *= 2)
        bake_->addItem(tr("%1 pixels").arg(pixels), pixels);
    bake_->setCurrentIndex(std::max(0, bake_->findData(last.bakeSize)));
    const QString bakeTip = tr("Pixels across a texture made by baking a material. "Match the source" keeps the size of the largest image the material uses. Larger is sharper and slower.");
    bake_->setToolTip(bakeTip);
    WheelGuard::guard(bake_);
    auto* bakeName = new QLabel(tr("Bake size"), this);
    bakeName->setFont(t.uiFont(t.sizeNormal()));
    bakeName->setToolTip(bakeTip);
    form->addRow(bakeName, bake_);
    layout->addLayout(form);

    surface_ = new QCheckBox(tr("Bake over the model's surface"), this);
    surface_->setStyle(t.controlStyle());
    surface_->setChecked(last.surfaceBake);
    surface_->setToolTip(tr("On: a material that uses object or generated coordinates is baked over the model, so the "
                            "maps match how it looked. Off: it is baked over a flat square and may look different."));
    layout->addWidget(surface_);

    auto* buttons = new QDialogButtonBox(this);
    QPushButton* go = buttons->addButton(tr("Import"), QDialogButtonBox::AcceptRole);
    QPushButton* cancel = buttons->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    go->setDefault(true);
    go->setToolTip(tr("Add the files to the import queue with these options"));
    cancel->setToolTip(tr("Close without importing anything"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

// The values the user chose.
ImportOptions ImportOptionsDialog::options() const
{
    ImportOptions out;
    out.rotateX = turnX_->currentData().toInt();
    out.rotateY = turnY_->currentData().toInt();
    out.bakeSize = bake_->currentData().toInt();
    out.surfaceBake = surface_->isChecked();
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
