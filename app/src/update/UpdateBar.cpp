#include "UpdateBar.h"

#include "UpdateController.h"
#include "dialogs/DialogParts.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QPushButton>

namespace plynth::app {

// Builds the quiet notice line: a mark, the sentence, the two versions and the Update and Later buttons.
UpdateBar::UpdateBar(UpdateController& updates, QWidget* parent) : QWidget(parent), updates_(updates)
{
    const Theme& t = Theme::instance();
    setFixedHeight(t.rowHeight() + t.gapTight());

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(t.gapWide(), 0, t.gap(), 0);
    layout->setSpacing(t.gap());

    auto* mark = new QLabel(this);
    mark->setPixmap(iconPixmap("info", t.iconSizeSmall(), t.accent(), devicePixelRatioF()));
    mark->setToolTip(tr("A newer signed release of Plynth is ready"));
    layout->addWidget(mark);

    label_ = new ElideLabel(this);
    t.setText(label_, TextRole::Body);
    layout->addWidget(label_, 1);

    versions_ = parts::hint(QString(), TextRole::Mono, this);
    versions_->setWordWrap(false);
    versions_->setToolTip(tr("The version that runs now and the new one"));
    layout->addWidget(versions_);

    later_ = parts::button(tr("Later"), Role::Ghost,
                           tr("Hide this notice until Plynth starts again. Help, Update still works"), this);
    layout->addWidget(later_);
    connect(later_, &QPushButton::clicked, &updates_, &UpdateController::dismissNotice);

    update_ = parts::button(tr("Update"), Role::Secondary,
                            tr("Download and verify the new version. You can keep working while it downloads"), this);
    layout->addWidget(update_);
    connect(update_, &QPushButton::clicked, this, &UpdateBar::updateRequested);

    connect(&updates_, &UpdateController::changed, this, &UpdateBar::refresh);
    refresh();
}

// Shows or hides the bar and fills in the versions of the offer.
void UpdateBar::refresh()
{
    const bool shown = updates_.noticeShown() && updates_.offer().has_value() && updates_.installed();
    setVisible(shown);
    if (!shown)
        return;
    const QString version = updates_.offerVersion();
    const QString sentence = updates_.offer()->earlyPreview ? tr("Plynth %1 is available, an early preview.").arg(version)
                                                            : tr("Plynth %1 is available.").arg(version);
    label_->setText(sentence);
    label_->setToolTip(sentence);
    versions_->setText(tr("%1 to %2").arg(updates_.currentVersion(), version));
}

// Paints the panel fill and one hairline under it.
void UpdateBar::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.fillRect(rect(), t.panel());
    p.setPen(QPen(t.divider(), 0));
    p.drawLine(0, height() - 1, width(), height() - 1);
}

}
