#pragma once

#include <optional>
#include <string_view>

namespace plynth {

// What a light is for. A main light lights the room, a task light lights a place where something is done (a table, a
// counter, a mirror, a bed, a lamp, a wall light), an accent light only shows: a wall, a picture, a path, a cove, a
// shelf strip, a step light. A light marker of the plan (format 18) can name its role; the light budget's choice for a
// light (issue 295) overrides it; without either the light's kind gives it (LightBudgetPlan.h defaultLightRole). In an
// Unreal Engine send an accent light is glow only unless it asks for a real light.
enum class LightRole { Main, Task, Accent };

// "main", "task" and "accent", and the role for a name (empty for an unknown one).
std::string_view lightRoleName(LightRole role);
std::optional<LightRole> lightRoleFromName(std::string_view name);

}
