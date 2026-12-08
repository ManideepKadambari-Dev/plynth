#pragma once

#include <plynth/core/Render.h>

#include <functional>
#include <stop_token>

class QObject;

namespace plynth::app {

// Draws one RenderShot with a hidden ModelView and BuildScene.qml, the same scene as the 3D page, and saves it
// as a PNG. Starts a QApplication only when none runs, and then keeps Qt's own messages off the console, so a
// command line answer stays the only output. Never starts Blender. It waits in a local event loop, so only the
// command line uses it.
plynth::Status renderShot(const plynth::RenderShot& shot, std::stop_token stop);

// Starts drawing one shot without waiting, for the window: the hidden view loads and draws while the window keeps
// working, and done gets the same status renderShot gives, once, on this thread and never before startShot
// returns. The drawing belongs to context and stops when context goes away; then done is never called. The shot's
// plan is copied.
void startShot(const plynth::RenderShot& shot, std::stop_token stop, QObject* context,
               std::function<void(const plynth::Status&)> done);

}
