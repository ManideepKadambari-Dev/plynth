#pragma once

class QQuickWindow;

namespace plynth::app {

// Lets a 3D view reuse the shaders that Windows compiled in an earlier run, so the first seconds are smooth. Call it
// once the window has its graphics device and before it draws. Works for Direct3D 11 and does nothing elsewhere.
void reuseCompiledShaders(QQuickWindow* window);

// Writes the shaders compiled so far to disk in the background, when there are new ones.
void keepCompiledShaders(QQuickWindow* window);

}
