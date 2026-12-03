#pragma once

#include <QScrollArea>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollBar>

#include <algorithm>

namespace plynth::app {

// The widest a pane may force itself, as a share of its screen. A pane wider than the work area would push a
// maximised window off the screen, so its content scrolls instead.
inline int paneWidthLimit(const QWidget* pane)
{
    const QScreen* screen = pane->screen() != nullptr ? pane->screen() : QGuiApplication::primaryScreen();
    const int available = screen != nullptr ? screen->availableGeometry().width() : 1920;
    return available * 2 / 5;
}

// The width a scrolling pane needs so nothing in it is cut off: the smallest width of what it shows, plus the
// scroll bar and the frame, never more than paneWidthLimit. Long ids and paths in it must be elided or wrapped.
inline int paneNeededWidth(const QScrollArea* pane)
{
    const QWidget* body = pane->widget();
    const int content = body != nullptr ? body->minimumSizeHint().width() : 0;
    const int needed = content + pane->verticalScrollBar()->sizeHint().width() + 2 * pane->frameWidth();
    return std::min(needed, paneWidthLimit(pane));
}

// Makes a scrolling pane at least as wide as its content needs and never narrower than low. high is the widest
// a person can drag it, unless the content needs more. A splitter or layout then opens the pane at that width
// and a saved narrower width cannot cut it off.
inline void fitPaneWidth(QScrollArea* pane, int low, int high)
{
    const int needed = std::max(low, paneNeededWidth(pane));
    pane->setMinimumWidth(needed);
    pane->setMaximumWidth(std::max(high, needed));
}

}
