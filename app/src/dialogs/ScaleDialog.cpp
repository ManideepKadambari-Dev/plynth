#include "ScaleDialog.h"

#include "dialogs/DialogParts.h"
#include "theme/Theme.h"
#include "widgets/InspectorSection.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

// Builds the dialog with the distance box, the pixel distance and the buttons.
ScaleDialog::ScaleDialog(double pixelDistance, std::optional<double> presetMetres, bool showKeep, QWidget* parent)
    : DialogFrame(tr("Set scale"), tr("Type the real distance between the two points you clicked."), parent)
{
    const Theme& t = Theme::instance();
    setModal(true);

    auto* section = new InspectorSection(tr("Distance"), this);
    distance_ = new QDoubleSpinBox(this);
    distance_->setDecimals(3);
    distance_->setRange(0.01, 1000.0);
    distance_->setSingleStep(0.1);
    distance_->setSuffix(tr(" m"));
    distance_->setFont(t.font(TextRole::Mono));
    distance_->setStyle(t.controlStyle());
    distance_->setValue(presetMetres.has_value() ? std::clamp(*presetMetres, 0.01, 1000.0) : 1.0);
    distance_->setToolTip(tr("The real length between the two points you clicked, in metres"));
    section->addRow(tr("Real distance"), distance_);

    QLabel* pixels = parts::hint(tr("%1 px").arg(pixelDistance, 0, 'f', 1), TextRole::Mono, this);
    pixels->setToolTip(tr("The distance between the two clicks in image pixels"));
    section->addRow(tr("On the image"), pixels);

    keep_ = new QCheckBox(tr("Keep marks on the image"), this);
    keep_->setStyle(t.controlStyle());
    keep_->setChecked(true);
    keep_->setVisible(showKeep);
    keep_->setToolTip(tr("On: points and walls stay on the same spot of the image. Off: they keep their real sizes in metres and move on the image."));
    section->addWide(keep_);
    content()->addWidget(section);
    content()->addStretch(1);

    setCancel()->setToolTip(tr("Close without changing the scale (Esc)"));
    setMainAction(tr("Set scale"))->setToolTip(tr("Use this distance as the scale of the plan (Enter)"));
    parts::fitHeight(this);

    distance_->selectAll();
    distance_->setFocus();
}

// The distance typed, in metres.
double ScaleDialog::metres() const
{
    return distance_->value();
}

// True when marks should stay on the same spot of the image.
bool ScaleDialog::keepMarksOnImage() const
{
    return keep_->isChecked();
}

}
