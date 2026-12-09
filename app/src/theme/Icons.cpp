#include "Icons.h"

#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QPixmapCache>

#include <algorithm>
#include <string>

namespace plynth::app {

namespace {

// The resource path of an icon's drawing.
QString iconFile(std::string_view name)
{
    return QStringLiteral(":/icons/") + QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())) +
           QStringLiteral(".svg");
}

// Draws an icon from its drawing and tints it at the size, colour and pixel ratio asked for.
class TintedIconEngine : public QIconEngine {
public:
    TintedIconEngine(std::string_view name, Tone tone) : name_(name), tone_(tone) {}

    // Draws the icon into a rectangle at the painter's pixel ratio.
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, ratio));
    }

    // The icon at one pixel ratio.
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    // The icon at a pixel ratio, in the tint of its state.
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        return iconPixmap(name_, std::min(size.width(), size.height()), colour(mode, state), scale);
    }

    // A copy for Qt to keep.
    QIconEngine* clone() const override { return new TintedIconEngine(name_, tone_); }

    // The name Qt uses for this kind of engine.
    QString key() const override { return QStringLiteral("plynth-tinted"); }

    // Never null, so a button keeps the icon's room before its drawing is in.
    bool isNull() override { return false; }

private:
    // The tint of a state: disabled is faint, hover is full text, checked is the accent, else the tone.
    QColor colour(QIcon::Mode mode, QIcon::State state) const
    {
        const Theme& t = Theme::instance();
        if (mode == QIcon::Disabled)
            return t.disabled();
        if (state == QIcon::On)
            return t.accent();
        if (tone_ != Tone::Neutral)
            return t.tone(tone_);
        if (mode == QIcon::Active || mode == QIcon::Selected)
            return t.text();
        return t.muted();
    }

    std::string name_;
    Tone tone_;
};

}

// Makes a themed icon by name.
QIcon icon(std::string_view name, Tone tone)
{
    return QIcon(new TintedIconEngine(name, tone));
}

// Draws one icon in a colour at a pixel ratio; an empty transparent picture when the drawing is not there yet.
QPixmap iconPixmap(std::string_view name, int pixelSize, const QColor& colour, qreal devicePixelRatio)
{
    const qreal ratio = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
    const int side = std::max(1, pixelSize);
    const QString file = iconFile(name);
    const QString cacheKey = QStringLiteral("plynth-icon:%1:%2:%3:%4")
                                 .arg(file)
                                 .arg(side)
                                 .arg(colour.name(QColor::HexArgb))
                                 .arg(ratio);
    QPixmap cached;
    if (QPixmapCache::find(cacheKey, &cached))
        return cached;

    const int device = std::max(1, qRound(side * ratio));
    QPixmap out(device, device);
    out.fill(Qt::transparent);
    if (QFile::exists(file)) {
        const QIcon source(file);
        const QPixmap drawn = source.pixmap(QSize(side, side), ratio);
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(QRect(0, 0, device, device), drawn);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(QRect(0, 0, device, device), colour);
    }
    out.setDevicePixelRatio(ratio);
    QPixmapCache::insert(cacheKey, out);
    return out;
}

}
