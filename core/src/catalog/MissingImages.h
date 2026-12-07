#pragma once

#include "plynth/core/Blender.h"
#include "plynth/core/BlenderJob.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace plynth::missingimages {

using Json = nlohmann::ordered_json;

// Says whether a failed run stopped because images could not be found, and fills names with them from the
// error details of the result.
inline bool stoppedForImages(const BlenderJobRun& run, std::vector<std::string>& names)
{
    if (run.status.ok() || run.errorCode != "images_missing") return false;
    if (run.result.is_object() && run.result.contains("error") && run.result["error"].is_object()) {
        const Json& error = run.result["error"];
        if (error.contains("details") && error["details"].is_object() && error["details"].contains("images") &&
            error["details"]["images"].is_array()) {
            for (const Json& image : error["details"]["images"]) {
                if (image.is_string()) names.push_back(image.get<std::string>());
            }
        }
    }
    return true;
}

// The message of an import that stopped for missing images: the worker's sentence and what to do about it.
inline std::string stopMessage(const std::string& workerMessage)
{
    return workerMessage + " Import again with --allow-missing-images (Import anyway in the app) to use a neutral colour for them.";
}

// The file names the image_missing warnings name, each once, in order.
inline std::vector<std::string> madeNeutral(const std::vector<BlenderWarning>& warnings)
{
    static const std::string begin = "The image ";
    static const std::string end = " of the material ";
    std::vector<std::string> names;
    for (const BlenderWarning& warning : warnings) {
        if (warning.code != "image_missing" || warning.message.compare(0, begin.size(), begin) != 0) continue;
        const std::size_t stop = warning.message.find(end, begin.size());
        if (stop == std::string::npos) continue;
        std::string name = warning.message.substr(begin.size(), stop - begin.size());
        bool known = false;
        for (const std::string& existing : names) known = known || existing == name;
        if (!known) names.push_back(std::move(name));
    }
    return names;
}

}
