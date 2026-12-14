#include "plynth/core/LightFixtures.h"

#include "NamedRegistry.h"

namespace plynth {

namespace {

// The registry, made on first use so registrars in other files may run first.
detail::NamedRegistry<LightFixtureType>& registry()
{
    static detail::NamedRegistry<LightFixtureType> instance;
    return instance;
}

}

bool registerLightFixture(std::unique_ptr<LightFixtureType> type)
{
    return registry().add(std::move(type));
}

LightFixtureRegistrar::LightFixtureRegistrar(std::unique_ptr<LightFixtureType> type)
{
    registerLightFixture(std::move(type));
}

const LightFixtureType* findLightFixture(std::string_view id)
{
    return registry().find(id);
}

std::vector<const LightFixtureType*> allLightFixtures()
{
    return registry().all();
}

// The file name of a mount.
std::string_view fixtureMountName(FixtureMount mount)
{
    switch (mount) {
    case FixtureMount::Ceiling: return "ceiling";
    case FixtureMount::Hanging: return "hanging";
    case FixtureMount::Wall: return "wall";
    case FixtureMount::Standing: return "standing";
    }
    return "ceiling";
}

// The file name of a beam.
std::string_view fixtureBeamName(FixtureBeam beam)
{
    switch (beam) {
    case FixtureBeam::Down: return "down";
    case FixtureBeam::Up: return "up";
    case FixtureBeam::Forward: return "forward";
    case FixtureBeam::All: return "all";
    }
    return "all";
}

// The file name of a role.
std::string_view lightRoleName(LightRole role)
{
    switch (role) {
    case LightRole::Main: return "main";
    case LightRole::Task: return "task";
    case LightRole::Accent: return "accent";
    }
    return "main";
}

// The role of a file name.
std::optional<LightRole> lightRoleFromName(std::string_view name)
{
    if (name == "main") return LightRole::Main;
    if (name == "task") return LightRole::Task;
    if (name == "accent") return LightRole::Accent;
    return std::nullopt;
}

}
