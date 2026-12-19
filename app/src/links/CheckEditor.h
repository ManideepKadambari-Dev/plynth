#pragma once

#include <memory>
#include <string>

namespace plynth::app {

// For screenshots only: a stand in for an open Unreal Editor. It lists itself as the only running editor through a
// process file of its own (kUnrealProcessesVariable) with a project in a temporary folder, so the Unreal states can be
// shown without Unreal. The plugin state of that project is "missing", "installed" (copied but not loaded yet) or
// "loaded" (copied, and the stand in answers the plugin's ping on 127.0.0.1). It runs no commands. With an empty
// project name it lists no editor at all, for the "not open" state.
class CheckEditor {
public:
    CheckEditor(std::string projectName, std::string pluginState);
    ~CheckEditor();

    CheckEditor(const CheckEditor&) = delete;
    CheckEditor& operator=(const CheckEditor&) = delete;

    // True when its files are written and, for "loaded", it listens.
    bool ready() const;

private:
    struct State;
    std::unique_ptr<State> d_;
};

}
