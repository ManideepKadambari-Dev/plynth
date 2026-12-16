#pragma once

#include "Theme.h"

#include <QIcon>
#include <QPixmap>

#include <array>
#include <string_view>

namespace plynth::app {

// The names of the icons drawn for Plynth. Each is a file :/icons/<name>.svg on a 20 px grid.
inline constexpr std::array<std::string_view, 57> kIconNames = {
    "select", "wall", "opening", "corner-window", "bay-window", "room", "scale", "detect", "stair", "floor-void",
    "tower", "shell", "column", "canopy", "deck", "railing", "awning", "slat-screen", "dormer", "site", "light",
    "light-strip", "furniture", "group-walls", "group-stairs", "group-outside", "group-lights", "assets",
    "materials", "sources", "terminal", "problems", "build-log", "help", "settings", "pin", "build", "export",
    "plan", "view-3d", "home", "search", "folder", "plus", "minus", "fit", "close", "chevron-down",
    "chevron-right", "check", "warning", "error", "info", "external", "more", "lock", "unlock"
};

// Icons drawn for Plynth on a 20 px grid, stored as :/icons/<name>.svg and tinted from the theme. A name with no
// file yet gives an empty icon of the right size, so screens work before every drawing is in. The icon has a
// normal, a hover, a checked and a disabled tint, drawn at the screen's pixel ratio.
QIcon icon(std::string_view name, Tone tone = Tone::Neutral);

// One icon drawn at a size and colour for a pixel ratio, for widgets that paint it themselves.
QPixmap iconPixmap(std::string_view name, int pixelSize, const QColor& colour, qreal devicePixelRatio);

}
