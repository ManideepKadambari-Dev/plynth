#include "HoverFade.h"

#include "theme/Theme.h"

#include <QEvent>
#include <QVariantAnimation>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace plynth::app {

// Watches the widget's mouse events and repaints it as the values change.
HoverFade::HoverFade(QWidget* target) : QObject(target), target_(target)
{
    changed_ = [this]() {
        if (target_ != nullptr)
            target_->update();
    };
    if (target_ != nullptr) {
        target_->setAttribute(Qt::WA_Hover);
        target_->installEventFilter(this);
    }
}

// A fade the owner drives.
HoverFade::HoverFade(QObject* parent, std::function<void()> changed) : QObject(parent), changed_(std::move(changed)) {}

// Eases the hover value toward 1 or 0.
void HoverFade::setHover(bool on)
{
    ease(hoverAnimation_, hover_, on ? 1.0 : 0.0, Theme::instance().hoverMs());
}

// Eases the pressed value toward 1 or 0.
void HoverFade::setPressed(bool on)
{
    ease(pressAnimation_, pressed_, on ? 1.0 : 0.0, Theme::instance().pressMs());
}

// Mixes two colours, alpha included.
QColor HoverFade::mix(const QColor& from, const QColor& to, double amount)
{
    const double a = std::clamp(amount, 0.0, 1.0);
    const auto blend = [a](float x, float y) { return x + (y - x) * static_cast<float>(a); };
    return QColor::fromRgbF(blend(from.redF(), to.redF()), blend(from.greenF(), to.greenF()),
                            blend(from.blueF(), to.blueF()), blend(from.alphaF(), to.alphaF()));
}

// Turns the mouse coming in, going out, pressing and letting go into the two values.
bool HoverFade::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == target_) {
        switch (event->type()) {
        case QEvent::Enter:
        case QEvent::HoverEnter:
            setHover(true);
            break;
        case QEvent::Leave:
        case QEvent::HoverLeave:
            setHover(false);
            setPressed(false);
            break;
        case QEvent::MouseButtonPress:
            setPressed(true);
            break;
        case QEvent::MouseButtonRelease:
            setPressed(false);
            break;
        case QEvent::EnabledChange:
            if (target_ != nullptr && !target_->isEnabled()) {
                setHover(false);
                setPressed(false);
            }
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
}

// Runs one value from where it is to a target over a time, or sets it at once when motion is off. A fade
// already running for the value stops where it is, so the new one starts from there.
void HoverFade::ease(QVariantAnimation*& animation, double& value, double to, int durationMs)
{
    if (animation != nullptr) {
        animation->stop();
        animation->deleteLater();
        animation = nullptr;
    }
    if (value == to)
        return;
    const Theme& t = Theme::instance();
    if (!t.animationsOn() || durationMs <= 0) {
        value = to;
        if (changed_)
            changed_();
        return;
    }
    animation = new QVariantAnimation(this);
    animation->setStartValue(value);
    animation->setEndValue(to);
    animation->setEasingCurve(t.easing());
    // A part way fade takes the same part of the time.
    animation->setDuration(std::max(1, static_cast<int>(durationMs * std::abs(to - value))));
    double* held = &value;
    connect(animation, &QVariantAnimation::valueChanged, this, [this, held](const QVariant& v) {
        *held = v.toDouble();
        if (changed_)
            changed_();
    });
    animation->start();
}

}
