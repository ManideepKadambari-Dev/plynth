#include "AssetPreview.h"

#include "preview/AssetStage.h"
#include "catalog/CatalogLook.h"
#include "theme/Theme.h"

#include <QImageReader>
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
AssetPreview::AssetPreview(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    setFixedWidth(t.previewWidth());

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(t.unit() * 4, t.unit() * 4, t.unit() * 4, t.unit() * 4);
    column->setSpacing(t.unit() * 2);

    hint_ = new QLabel(tr("Hover an asset to see it."), this);
    hint_->setWordWrap(true);
    t.setText(hint_, TextRole::Body);
    Theme::setRole(hint_, Role::Hint);
    column->addWidget(hint_);

    body_ = new QWidget(this);
    auto* box = new QVBoxLayout(body_);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(t.unit() * 2);

    stage_ = new AssetStage(false, t.thumbnailLarge(), body_);
    thumb_ = stage_->thumbnail();
    box->addWidget(stage_, 0, Qt::AlignHCenter);

    name_ = new QLabel(body_);
    name_->setTextFormat(Qt::PlainText);
    t.setText(name_, TextRole::Heading);
    name_->setWordWrap(true);
    box->addWidget(name_);

    size_ = new QLabel(body_);
    t.setText(size_, TextRole::Mono);
    size_->setToolTip(tr("Width, depth and height in metres"));
    box->addWidget(size_);

    categories_ = new QLabel(body_);
    categories_->setTextFormat(Qt::PlainText);
    t.setText(categories_, TextRole::Small);
    categories_->setWordWrap(true);
    categories_->setToolTip(tr("The categories the asset belongs to"));
    box->addWidget(categories_);

    license_ = new QLabel(body_);
    license_->setTextFormat(Qt::PlainText);
    t.setText(license_, TextRole::Small);
    license_->setWordWrap(true);
    license_->setToolTip(tr("The license the asset came with"));
    box->addWidget(license_);
    box->addStretch(1);

    column->addWidget(body_, 1);
    body_->hide();
}

// Fills the labels from the record and shows the body.
void AssetPreview::showAsset(const plynth::AssetRecord& record, const QStringList& categoryNames,
                             const QString& licenseName)
{
    const Theme& t = Theme::instance();
    hint_->hide();
    body_->show();

    QPixmap pixmap;
    if (record.state != plynth::AssetState::Broken && record.thumbnail == plynth::ThumbnailState::Ok)
        pixmap = loadPixmap(QString::fromStdWString(record.thumbFile.wstring()), t.thumbnailLarge(), devicePixelRatioF());
    if (!pixmap.isNull()) {
        showPictureState(thumb_, QString(), Tone::Neutral);
        thumb_->setPixmap(pixmap);
    } else {
        const bool failed = record.state == plynth::AssetState::Broken || record.thumbnail != plynth::ThumbnailState::Missing;
        showPictureState(thumb_,
                         !failed ? tr("Rendering") : record.state == plynth::AssetState::Broken ? tr("Broken") : tr("Render failed"),
                         failed ? Tone::Danger : Tone::Neutral);
    }
    stage_->showModel(record);
    name_->setText(fromCore(record.name));
    size_->setText(sizeText(record.size));
    categories_->setText(categoryNames.isEmpty() ? tr("Uncategorized") : categoryNames.join(QStringLiteral(", ")));
    license_->setText(licenseName);
}

// True when the model is drawn or none is wanted.
bool AssetPreview::pictureReady() const
{
    return stage_->pictureReady();
}

// Hides the details and shows the hint.
void AssetPreview::clear()
{
    stage_->clearModel();
    body_->hide();
    hint_->show();
}

// The size as three numbers in metres, or "not measured" for an asset Blender has not measured.
QString AssetPreview::sizeText(const plynth::AssetSize& size)
{
    if (!plynth::isMeasured(size))
        return tr("not measured");
    return QStringLiteral("%1 x %2 x %3 m")
        .arg(size.width, 0, 'f', 2)
        .arg(size.depth, 0, 'f', 2)
        .arg(size.height, 0, 'f', 2);
}

// Reads the file at the size it will be drawn, so a large thumbnail is not kept in memory.
QPixmap AssetPreview::loadPixmap(const QString& file, int side, qreal ratio)
{
    QImageReader reader(file);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    const int pixels = qRound(side * ratio);
    if (original.isValid())
        reader.setScaledSize(original.scaled(pixels, pixels, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (image.isNull())
        return QPixmap();
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}

}
