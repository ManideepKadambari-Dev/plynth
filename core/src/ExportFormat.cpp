#include "plynth/core/ExportFormat.h"

#include <map>
#include <mutex>

namespace plynth {

namespace {

// The registry: formats by id, guarded because registration and lookup may meet on different threads.
struct Registry {
    std::mutex mutex;
    std::map<std::string, std::unique_ptr<ExportFormat>, std::less<>> formats;
};

// The one registry. Made on first use so registrars in any file can use it while the program starts.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isWellFormedFormatId(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

}

// Adds a format unless its id is taken or badly formed.
bool registerExportFormat(std::unique_ptr<ExportFormat> format)
{
    if (!format) return false;
    const std::string id(format->id());
    if (!isWellFormedFormatId(id)) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    return r.formats.emplace(id, std::move(format)).second;
}

ExportFormatRegistrar::ExportFormatRegistrar(std::unique_ptr<ExportFormat> format)
{
    registerExportFormat(std::move(format));
}

// Looks a format up by id.
const ExportFormat* findExportFormat(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const auto it = r.formats.find(id);
    return it == r.formats.end() ? nullptr : it->second.get();
}

// Lists the formats in id order.
std::vector<const ExportFormat*> allExportFormats()
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    std::vector<const ExportFormat*> out;
    for (const auto& entry : r.formats) out.push_back(entry.second.get());
    return out;
}

// Gives a file name the format's extension in place of its own.
std::string exportFileInFormat(std::string_view file, const ExportFormat& format)
{
    std::string name(file);
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name.erase(dot);
    name += format.extension();
    return name;
}

}
