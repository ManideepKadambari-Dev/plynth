#include "ThemeQml.h"

#include "theme/Theme.h"

namespace plynth::app {

// The Ground color, the background of the 3D scene.
QColor ThemeQml::ground() const { return Theme::instance().ground(); }

// The Muted color, for the empty state text.
QColor ThemeQml::muted() const { return Theme::instance().muted(); }

// The Text color, for hints over the scene.
QColor ThemeQml::text() const { return Theme::instance().text(); }

// The Raised color, the background of a hint over the scene.
QColor ThemeQml::raised() const { return Theme::instance().raised(); }

// The Line color, the border of a hint over the scene.
QColor ThemeQml::line() const { return Theme::instance().divider(); }

// The corner radius in pixels.
int ThemeQml::radius() const { return Theme::instance().radius(); }

// The Signal amber color, for load failures.
QColor ThemeQml::signalAmber() const { return Theme::instance().signalAmber(); }

// The white of the scene lights.
QColor ThemeQml::lightColor() const { return Theme::instance().lightColor(); }

// The skyTopColor of the light probe sky.
QColor ThemeQml::skyTopColor() const { return Theme::instance().skyTopColor(); }

// The skyHorizonColor of the light probe sky.
QColor ThemeQml::skyHorizonColor() const { return Theme::instance().skyHorizonColor(); }

// The groundHorizonColor of the light probe sky.
QColor ThemeQml::groundHorizonColor() const { return Theme::instance().groundHorizonColor(); }

// The groundBottomColor of the light probe sky.
QColor ThemeQml::groundBottomColor() const { return Theme::instance().groundBottomColor(); }

// How bright the key light is.
double ThemeQml::keyLightBrightness() const { return Theme::instance().keyLightBrightness(); }

// How bright the light probe is.
double ThemeQml::probeExposure() const { return Theme::instance().probeExposure(); }

// How strong the ambient occlusion is.
double ThemeQml::aoStrength() const { return Theme::instance().aoStrength(); }

// The UI font family name.
QString ThemeQml::uiFamily() const { return Theme::instance().uiFont().family(); }

// The normal text size in pixels.
int ThemeQml::sizeNormal() const { return Theme::instance().sizeNormal(); }

// The base spacing unit in pixels.
int ThemeQml::unit() const { return Theme::instance().unit(); }

// The background of every 3D view.
QColor ThemeQml::viewport() const { return Theme::instance().viewport3d(); }

// The fill of notes floating over the scene.
QColor ThemeQml::overlay() const { return Theme::instance().overlay(); }

// The colour of a load that failed.
QColor ThemeQml::danger() const { return Theme::instance().danger(); }

// The corner of notes floating over the scene.
int ThemeQml::radiusPill() const { return Theme::instance().radiusPill(); }

// The size of the Small text role in pixels.
int ThemeQml::sizeSmall() const { return Theme::instance().textStyle(TextRole::Small).pixelSize; }

// The height of one control in pixels.
int ThemeQml::controlHeight() const { return Theme::instance().controlHeight(); }

}
