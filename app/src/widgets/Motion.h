#pragma once

#include <functional>

class QWidget;

namespace plynth::app::motion {

// Gives a panel in a side by side splitter this width there and the rest to its neighbour.
void fitInSplitter(QWidget* panel, int width);

// Slides a panel to a width with the theme's motion, or sets it at once when animations are off. The panel
// keeps that fixed width at the end; done runs then.
void slideWidth(QWidget* panel, int to, std::function<void()> done = {});
// The same for the height.
void slideHeight(QWidget* panel, int to, std::function<void()> done = {});
// Fades a widget in over the page time, or shows it at once when animations are off.
void fadeIn(QWidget* widget);

}
