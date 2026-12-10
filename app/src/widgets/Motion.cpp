#include "Motion.h"

#include "theme/Theme.h"

#include <algorithm>

#include <QGraphicsOpacityEffect>
#include <QPointer>
#include <QPropertyAnimation>
#include <QSplitter>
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

// Gives a panel in a splitter its new width there and the rest of the splitter to its neighbour. A splitter
// does not hand back the room a panel gives up, so a folded panel would leave an empty band.
void fitInSplitter(QWidget* panel, int width)
{
    auto* splitter = qobject_cast<QSplitter*>(panel->parentWidget());
    if (splitter == nullptr || splitter->orientation() != Qt::Horizontal)
        return;
    const int index = splitter->indexOf(panel);
    if (index < 0 || splitter->count() < 2)
        return;
    QList<int> sizes = splitter->sizes();
    // The whole room of the splitter, not the sum of the sizes, which leaves out a band already left empty.
    const int total = std::max(0, splitter->width() - splitter->handleWidth() * (splitter->count() - 1));
    const int neighbour = index > 0 ? index - 1 : index + 1;
    int others = 0;
    for (int i = 0; i < sizes.size(); ++i)
        if (i != index && i != neighbour)
            others += sizes[i];
    sizes[index] = width;
    sizes[neighbour] = std::max(0, total - width - others);
    splitter->setSizes(sizes);
}

// Slides the width.
void slideWidth(QWidget* panel, int to, std::function<void()> done)
{
    if (!panel)
        return;
    slide(panel, panel->width(), to, [panel](int w) {
        panel->setFixedWidth(w);
        fitInSplitter(panel, w);
    }, std::move(done));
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
