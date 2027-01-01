#pragma once

#include "plynth/core/Build.h"
#include "plynth/core/Plan.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>

namespace plynth {

// What the last successful build was made from, read from build/built-plan.json.
struct BuiltPlan {
    Plan plan;
    std::string fingerprint;
    std::optional<double> wallRounding; // the bevel width the walls were built with; empty for an older build
};

// Reads a built plan file from disk. Empty when the file is missing or unusable.
inline std::optional<BuiltPlan> parseBuiltPlan(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    const nlohmann::ordered_json json = nlohmann::ordered_json::parse(in, nullptr, false);
    if (!json.is_object() || !json.contains("plan") || !json.contains("plan_fingerprint")) return std::nullopt;
    if (!json["plan_fingerprint"].is_string()) return std::nullopt;
    PlanRead read = planFromJson(json["plan"]);
    if (!read.status.ok()) return std::nullopt;
    BuiltPlan built{std::move(read.plan), json["plan_fingerprint"].get<std::string>(), std::nullopt};
    if (json.contains("wall_rounding") && json["wall_rounding"].is_number()) built.wallRounding = json["wall_rounding"].get<double>();
    return built;
}

// Reads build/built-plan.json. Empty when the file is missing or unusable. The last one read is kept while its file
// has the same size and write time, because one look at the export asks for it several times. A file written less than
// two seconds ago is never kept, so two writes too close together to tell apart are both read.
inline std::optional<BuiltPlan> readBuiltPlan(const std::filesystem::path& projectFolder)
{
    namespace fs = std::filesystem;
    struct Kept {
        std::mutex lock;
        fs::path file;
        std::uintmax_t size = 0;
        fs::file_time_type written;
        std::shared_ptr<const BuiltPlan> plan;
    };
    static Kept kept;

    const fs::path file = buildFolder(projectFolder) / pathFromUtf8(kBuiltPlanFileName);
    std::error_code noTime;
    std::error_code noSize;
    const fs::file_time_type written = fs::last_write_time(file, noTime);
    const std::uintmax_t size = fs::file_size(file, noSize);
    if (noTime || noSize) return parseBuiltPlan(file);

    std::shared_ptr<const BuiltPlan> known;
    {
        const std::lock_guard<std::mutex> guard(kept.lock);
        if (kept.plan && kept.file == file && kept.size == size && kept.written == written) known = kept.plan;
    }
    if (known) return *known;

    std::optional<BuiltPlan> read = parseBuiltPlan(file);
    const bool settled = fs::file_time_type::clock::now() - written > std::chrono::seconds(2);
    const bool same = fs::last_write_time(file, noTime) == written && fs::file_size(file, noSize) == size && !noTime && !noSize;
    if (read && settled && same) {
        auto copy = std::make_shared<const BuiltPlan>(*read);
        const std::lock_guard<std::mutex> guard(kept.lock);
        kept.file = file;
        kept.size = size;
        kept.written = written;
        kept.plan = std::move(copy);
    }
    return read;
}

}
