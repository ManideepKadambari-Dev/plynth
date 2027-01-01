#include "KeptWork.h"

#include "../FileIo.h"
#include "../Sha1.h"

#include "plynth/core/ProjectFiles.h"

#include <fstream>
#include <system_error>

namespace plynth::keptwork {

namespace fs = std::filesystem;

namespace {

using Json = nlohmann::json;

constexpr std::string_view kRecordsKey = "records 1";
constexpr std::string_view kKeptMark = "PLYKEPT1";
constexpr std::size_t kDigestSize = 40;

}

std::optional<FileMark> markOf(const fs::path& file)
{
    std::error_code ec;
    const fs::directory_entry entry(file, ec);
    if (ec || !entry.is_regular_file(ec)) return std::nullopt;
    FileMark mark;
    mark.size = entry.file_size(ec);
    if (ec) return std::nullopt;
    mark.time = entry.last_write_time(ec).time_since_epoch().count();
    if (ec) return std::nullopt;
    return mark;
}

std::string markText(const std::optional<FileMark>& mark)
{
    return mark ? std::to_string(mark->size) + ":" + std::to_string(mark->time) : std::string("missing");
}

std::string fileText(const fs::path& file)
{
    return pathToUtf8(file.lexically_normal()) + "|" + markText(markOf(file));
}

Records::Records(fs::path file) : file_(std::move(file))
{
    if (file_.empty()) return;
    const std::optional<std::string> text = readKept(file_, kRecordsKey);
    if (!text) return;
    const Json json = Json::parse(*text, nullptr, false);
    if (!json.is_object()) return;
    for (const auto& item : json.items()) {
        const Json& record = item.value();
        if (!record.is_array() || record.size() != 2 || !record[0].is_string()) continue;
        entries_[item.key()] = Entry{record[0].get<std::string>(), record[1]};
    }
}

std::optional<nlohmann::json> Records::find(const std::string& name, const std::string& inputs)
{
    const std::lock_guard<std::mutex> guard(lock_);
    const auto found = entries_.find(name);
    if (found == entries_.end() || found->second.inputs != inputs) return std::nullopt;
    used_.insert(name);
    return found->second.value;
}

void Records::put(const std::string& name, const std::string& inputs, nlohmann::json value)
{
    const std::lock_guard<std::mutex> guard(lock_);
    entries_[name] = Entry{inputs, std::move(value)};
    used_.insert(name);
    changed_ = true;
}

void Records::save()
{
    const std::lock_guard<std::mutex> guard(lock_);
    if (file_.empty() || !changed_) return;
    Json records = Json::object();
    for (const std::string& name : used_) {
        Json record = Json::array();
        record.push_back(entries_[name].inputs);
        record.push_back(entries_[name].value);
        records[name] = std::move(record);
    }
    writeKept(file_, kRecordsKey, records.dump(-1, ' ', false, Json::error_handler_t::replace));
    changed_ = false;
}

std::map<std::string, std::pair<std::string, nlohmann::json>> Records::all() const
{
    const std::lock_guard<std::mutex> guard(lock_);
    std::map<std::string, std::pair<std::string, nlohmann::json>> out;
    for (const auto& [name, entry] : entries_) out[name] = {entry.inputs, entry.value};
    return out;
}

std::optional<std::string> readKept(const fs::path& file, std::string_view key)
{
    if (file.empty()) return std::nullopt;
    std::error_code ec;
    const std::uint64_t size = fs::file_size(file, ec);
    const std::size_t head = kKeptMark.size() + kDigestSize * 2;
    if (ec || size < head) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    std::string start(head, '\0');
    if (!in || !in.read(start.data(), static_cast<std::streamsize>(head))) return std::nullopt;
    // The key is looked at first, so a file for another key is not read to the end.
    if (start.compare(0, kKeptMark.size(), kKeptMark) != 0 || start.compare(kKeptMark.size(), kDigestSize, sha1Hex(key)) != 0) return std::nullopt;
    std::string bytes(static_cast<std::size_t>(size) - head, '\0');
    if (!bytes.empty() && !in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return std::nullopt;
    if (start.compare(kKeptMark.size() + kDigestSize, kDigestSize, sha1Hex(bytes)) != 0) return std::nullopt;
    return bytes;
}

void writeKept(const fs::path& file, std::string_view key, std::string_view bytes)
{
    if (file.empty()) return;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::string whole(kKeptMark);
    whole.reserve(kKeptMark.size() + kDigestSize * 2 + bytes.size());
    whole += sha1Hex(key);
    whole += sha1Hex(bytes);
    whole += bytes;
    (void)fileio::writeAtomic(file, whole);
}

}
