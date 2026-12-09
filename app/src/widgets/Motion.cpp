#include "Motion.h"

#include "theme/Theme.h"

#include <QGraphicsOpacityEffect>
#include <QPointer>
#include <QPropertyAnimation>
#include <QVariantAnimation>
#include <QWidget>

namespace plynth::app::motion {

namespace {

// Runs one size change from a value to another, calling set for each step and done at the end.
void slide(QWidget* panel, int from, int to, const std::function<void(int)>& set, std::function<void()> done)
{
    const Theme& t = Theme::instance();
    // A slide already running on this panel stops where it is, so two never fight.
    for (QVariantAnimation* running : panel->findChildren<QVariantAnimation*>(QStringLiteral("plynthSlide"),
                                                                              Qt::FindDirectChildrenOnly)) {
        running->stop();
    }
    if (!t.animationsOn() || from == to) {
        set(to);
        if (done)
            done();
        return;
    }
    auto* animation = new QVariantAnimation(panel);
    animation->setObjectName(QStringLiteral("plynthSlide"));
    animation->setStartValue(from);
    animation->setEndValue(to);
    animation->setDuration(t.panelMs());
    animation->setEasingCurve(t.easing());
    QObject::connect(animation, &QVariantAnimation::valueChanged, panel, [set](const QVariant& v) { set(v.toInt()); });
    QPointer<QWidget> guard(panel);
    QObject::connect(animation, &QVariantAnimation::finished, panel, [guard, set, to, done] {
        if (!guard)
            return;
        set(to);
        if (done)
            done();
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

}

// Slides the width.
void slideWidth(QWidget* panel, int to, std::function<void()> done)
{
    if (!panel)
        return;
    slide(panel, panel->width(), to, [panel](int w) { panel->setFixedWidth(w); }, std::move(done));
}

// Slides the height.
void slideHeight(QWidget* panel, int to, std::function<void()> done)
{
    if (!panel)
        return;
    slide(panel, panel->height(), to, [panel](int h) { panel->setFixedHeight(h); }, std::move(done));
}

// Fades in from clear to solid, then takes the effect away so the widget draws as normal.
void fadeIn(QWidget* widget)
{
    if (!widget)
        return;
    const Theme& t = Theme::instance();
    widget->show();
    if (!t.animationsOn())
        return;
    auto* effect = new QGraphicsOpacityEffect(widget);
    effect->setOpacity(0.0);
    widget->setGraphicsEffect(effect);
    auto* animation = new QPropertyAnimation(effect, "opacity", effect);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setDuration(t.pageMs());
    animation->setEasingCurve(t.easing());
    QPointer<QWidget> guard(widget);
    QObject::connect(animation, &QPropertyAnimation::finished, widget, [guard] {
        if (guard)
            guard->setGraphicsEffect(nullptr);
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

}
