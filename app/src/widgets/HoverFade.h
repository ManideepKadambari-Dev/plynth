#pragma once

#include <QColor>
#include <QObject>

#include <functional>

class QVariantAnimation;
class QWidget;

namespace plynth::app {

// Two values from 0 to 1 for a widget that paints itself: hover eases toward 1 while the mouse is over it and
// back to 0 when it leaves (hoverMs), pressed does the same while a mouse button is held (pressMs). Each change
// repaints the widget. With motion off they jump at once. A painted widget mixes its colours with mix().
class HoverFade : public QObject {
    Q_OBJECT

public:
    // Follows the mouse over the widget and repaints it on every change.
    explicit HoverFade(QWidget* target);
    // Follows nothing by itself: the owner calls setHover and setPressed, and changed runs on every step.
    HoverFade(QObject* parent, std::function<void()> changed);

    void setHover(bool on);
    void setPressed(bool on);
    double hover() const { return hover_; }
    double pressed() const { return pressed_; }
    // The colour part way from one colour to another: from at 0, to at 1.
    static QColor mix(const QColor& from, const QColor& to, double amount);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void ease(QVariantAnimation*& animation, double& value, double to, int durationMs);

    QWidget* target_ = nullptr;
    std::function<void()> changed_;
    QVariantAnimation* hoverAnimation_ = nullptr;
    QVariantAnimation* pressAnimation_ = nullptr;
    double hover_ = 0.0;
    double pressed_ = 0.0;
};

}
