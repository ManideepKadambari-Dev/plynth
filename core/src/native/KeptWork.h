#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Work an earlier build or export of the project already did, kept in its build folder so the next one only redoes what
// changed. Everything here is a shortcut: a file that is missing, older or damaged just means the work is done again.
namespace plynth::keptwork {

// The size and write time of a file, which change when the file is written again.
struct FileMark {
    std::uint64_t size = 0;
    std::int64_t time = 0;

    bool operator==(const FileMark&) const = default;
};

// The mark of a file, or nothing when it is not there.
std::optional<FileMark> markOf(const std::filesystem::path& file);

// A mark as text, "missing" for no file.
std::string markText(const std::optional<FileMark>& mark);

// A file with its mark as text, for the inputs of a piece of work.
std::string fileText(const std::filesystem::path& file);

// Small results kept by name in one file. Each has the text of everything it was made from, and is only given back for the
// same text. Safe to use from several threads.
class Records {
public:
    // Reads the file. An empty path keeps nothing.
    explicit Records(std::filesystem::path file);

    // The result kept under a name, when it was made from the same inputs.
    std::optional<nlohmann::json> find(const std::string& name, const std::string& inputs);

    // Keeps a result.
    void put(const std::string& name, const std::string& inputs, nlohmann::json value);

    // Writes the file when something changed. Results nobody asked for since the file was read are dropped.
    void save();

    // Every result of the file with its inputs, by name.
    std::map<std::string, std::pair<std::string, nlohmann::json>> all() const;

private:
    struct Entry {
        std::string inputs;
        nlohmann::json value;
    };

    std::filesystem::path file_;
    mutable std::mutex lock_;
    std::map<std::string, Entry> entries_;
    std::set<std::string> used_;
    bool changed_ = false;
};

// The bytes kept in a file for a key, or nothing when the file is for another key or damaged.
std::optional<std::string> readKept(const std::filesystem::path& file, std::string_view key);

// Keeps bytes in a file for a key. A failure is no problem: the work is done again next time.
void writeKept(const std::filesystem::path& file, std::string_view key, std::string_view bytes);

// Puts numbers and lists one after another into bytes.
class Packer {
public:
    std::string bytes;

    // Adds one plain value.
    template <typename T>
    void value(const T& v)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes.append(reinterpret_cast<const char*>(&v), sizeof(T));
    }

    // Adds a list of plain values with its length.
    template <typename T>
    void list(const std::vector<T>& v)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        value(static_cast<std::uint64_t>(v.size()));
        if (!v.empty()) bytes.append(reinterpret_cast<const char*>(v.data()), v.size() * sizeof(T));
    }

    // Adds a text with its length.
    void text(std::string_view v)
    {
        value(static_cast<std::uint64_t>(v.size()));
        bytes.append(v);
    }
};

// Takes the values out again in the same order. Once something does not fit, good turns false and the rest is empty.
class Unpacker {
public:
    explicit Unpacker(std::string_view bytes) : left_(bytes) {}

    bool good = true;

    // Whether everything was taken and nothing is left.
    bool finished() const { return good && left_.empty(); }

    // Takes one plain value.
    template <typename T>
    T value()
    {
        static_assert(std::is_trivially_copyable_v<T>);
        T out{};
        if (!good || left_.size() < sizeof(T)) {
            good = false;
            return out;
        }
        std::memcpy(&out, left_.data(), sizeof(T));
        left_.remove_prefix(sizeof(T));
        return out;
    }

    // Takes a list of plain values.
    template <typename T>
    std::vector<T> list()
    {
        const std::uint64_t count = value<std::uint64_t>();
        if (!good || count > left_.size() / sizeof(T)) {
            good = false;
            return {};
        }
        std::vector<T> out(static_cast<std::size_t>(count));
        if (count > 0) std::memcpy(out.data(), left_.data(), out.size() * sizeof(T));
        left_.remove_prefix(out.size() * sizeof(T));
        return out;
    }

    // Takes a text.
    std::string text()
    {
        const std::uint64_t count = value<std::uint64_t>();
        if (!good || count > left_.size()) {
            good = false;
            return {};
        }
        std::string out(left_.substr(0, static_cast<std::size_t>(count)));
        left_.remove_prefix(out.size());
        return out;
    }

private:
    std::string_view left_;
};

}
