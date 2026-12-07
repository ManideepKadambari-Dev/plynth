#pragma once

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace plynth::detail {

// Says whether text is a lower case registry id: a letter a to z, then letters, digits and "_", at most 64.
inline bool isRegistryId(std::string_view id)
{
    if (id.empty() || id.size() > 64 || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// A list of registry entries that each have an id() and a sortKey(), safe to use from several threads.
template <typename Entry>
class NamedRegistry {
public:
    // Adds an entry. False, and it is dropped, when it is null, its id is taken or not a lower case id.
    bool add(std::unique_ptr<Entry> entry)
    {
        if (!entry || !isRegistryId(entry->id())) return false;
        std::lock_guard lock(mutex_);
        for (const auto& existing : entries_) {
            if (existing->id() == entry->id()) return false;
        }
        entries_.push_back(std::move(entry));
        return true;
    }

    // The entry with this id. Null when there is none.
    const Entry* find(std::string_view id)
    {
        std::lock_guard lock(mutex_);
        for (const auto& entry : entries_) {
            if (entry->id() == id) return entry.get();
        }
        return nullptr;
    }

    // Every entry, sorted by sortKey and then id.
    std::vector<const Entry*> all()
    {
        std::lock_guard lock(mutex_);
        std::vector<const Entry*> out;
        for (const auto& entry : entries_) out.push_back(entry.get());
        std::sort(out.begin(), out.end(), [](const Entry* a, const Entry* b) {
            if (a->sortKey() != b->sortKey()) return a->sortKey() < b->sortKey();
            return a->id() < b->id();
        });
        return out;
    }

private:
    std::mutex mutex_;
    std::vector<std::unique_ptr<Entry>> entries_;
};

}
