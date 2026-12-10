#include "MaterialPreview.h"

#include "catalog/CatalogLook.h"
#include "furniture/AssetPreview.h"
#include "theme/Theme.h"

#include <QLabel>
#include <QVBoxLayout>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// Builds the labels from theme fonts and colors. The panel has a fixed width from the theme.
MaterialPreview::MaterialPreview(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    setFixedWidth(t.previewWidth());

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(t.gapWide(), t.gapWide(), t.gapWide(), t.gapWide());
    column->setSpacing(t.gapTight());

    hint_ = quietLabel(tr("Hover a material to see it."), TextRole::Body, this);
    hint_->setWordWrap(true);
    column->addWidget(hint_);

    body_ = new QWidget(this);
    auto* box = new QVBoxLayout(body_);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(t.gapTight());

    thumb_ = new QLabel(body_);
    thumb_->setFixedSize(t.thumbnailLarge(), t.thumbnailLarge());
    thumb_->setAlignment(Qt::AlignCenter);
    box->addWidget(thumb_, 0, Qt::AlignHCenter);

    name_ = textLabel(QString(), TextRole::Heading, body_);
    name_->setWordWrap(true);
    box->addWidget(name_);

    tile_ = textLabel(QString(), TextRole::Mono, body_);
    tile_->setToolTip(tr("The real size of one tile of the texture"));
    box->addWidget(tile_);

    groups_ = textLabel(QString(), TextRole::Small, body_);
    groups_->setWordWrap(true);
    groups_->setToolTip(tr("The groups the material belongs to"));
    box->addWidget(groups_);

    license_ = textLabel(QString(), TextRole::Small, body_);
    license_->setWordWrap(true);
    license_->setToolTip(tr("The license the material came with"));
    box->addWidget(license_);
    box->addStretch(1);

    column->addWidget(body_, 1);
    body_->hide();
}

// Fills the labels from the record and shows the body.
void MaterialPreview::showMaterial(const plynth::MaterialRecord& record, const QStringList& groupNames,
                                   const QString& licenseName)
{
    hint_->hide();
    body_->show();
    showThumbnail(thumb_, record, Theme::instance().thumbnailLarge(), devicePixelRatioF());
    name_->setText(fromCore(record.name));
    tile_->setText(tileText(record.tileSize));
    groups_->setText(groupNames.isEmpty() ? tr("Uncategorized") : groupNames.join(QStringLiteral(", ")));
    license_->setText(licenseName);
}

// Hides the details and shows the hint.
void MaterialPreview::clear()
{
    body_->hide();
    hint_->show();
}

// The two sides of a tile in metres, width first.
QString MaterialPreview::tileText(const plynth::TileSize& size)
{
    return QStringLiteral("%1 x %2 m").arg(size.width, 0, 'f', 2).arg(size.height, 0, 'f', 2);
}

// Draws the thumbnail file, or says why there is none.
void MaterialPreview::showThumbnail(QLabel* label, const plynth::MaterialRecord& record, int side, qreal ratio)
{
    QPixmap pixmap;
    if (record.state != plynth::MaterialState::Broken && record.thumbnail == plynth::ThumbnailState::Ok)
        pixmap = AssetPreview::loadPixmap(QString::fromStdWString(record.thumbFile.wstring()), side, ratio);
    if (!pixmap.isNull()) {
        showPictureState(label, QString(), Tone::Neutral);
        label->setPixmap(pixmap);
        return;
    }
    const bool failed = record.state == plynth::MaterialState::Broken || record.thumbnail != plynth::ThumbnailState::Missing;
    showPictureState(label,
                     !failed ? QObject::tr("Rendering")
                             : record.state == plynth::MaterialState::Broken ? QObject::tr("Broken") : QObject::tr("Render failed"),
                     failed ? Tone::Danger : Tone::Neutral);
}

}
