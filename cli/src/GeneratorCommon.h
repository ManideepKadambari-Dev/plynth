#pragma once

#include "Registry.h"

#include <plynth/core/Generators.h>
#include <plynth/core/Library.h>

#include <optional>
#include <string>

namespace plynth::cli {

// A library's generators, for the commands that show or check generators.
struct GeneratorEnv {
    GeneratorLibrary library;

    // The lookup for checkItem. It refers to this object, which must outlive it.
    GeneratorItemLookup lookup() const { return generatorItemLookupFor(library); }
};

// Loads the generators folder of a library.
GeneratorEnv loadGeneratorEnv(const LibraryPaths& paths);

// The generator entry shared by the generator commands and place.
Json generatorEntry(const GeneratorInfo& info);

// A parameter value as JSON: a number (a whole number for an integer parameter), true or false, or text.
Json generatorValueJson(const GeneratorParam* param, const GeneratorValue& value);

// A set of values as an object keyed by parameter id.
Json generatorParamsJson(const GeneratorInfo* info, const std::vector<GeneratorParamValue>& params);

// What an item's generator state is called in an item entry: ok, missing, changed or unknown.
std::string generatorItemState(const GeneratorEnv* env, const GeneratorUse& use);

}
