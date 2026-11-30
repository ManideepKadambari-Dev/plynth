#include "plynth/core/PlanSheet.h"

#include "FileIo.h"

#include "plynth/core/Export.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cwctype>
#include <map>
#include <mutex>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The registry: formats by id, guarded because registration and lookup may meet on different threads.
struct Registry {
    std::mutex mutex;
    std::map<std::string, std::unique_ptr<SheetFormat>, std::less<>> formats;
};

// The one registry. Made on first use so registrars in any file can use it while the program starts.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters or digits.
bool isWellFormedId(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::ranges::all_of(id, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
}

// A path in lower case with forward slashes, for comparing paths the way Windows does.
std::wstring folded(const fs::path& path)
{
    std::wstring text = path.lexically_normal().generic_wstring();
    for (wchar_t& c : text) c = static_cast<wchar_t>(std::towlower(c));
    while (text.size() > 1 && text.back() == L'/') text.pop_back();
    return text;
}

// Says whether path is folder itself or somewhere below it.
bool isInside(const fs::path& path, const fs::path& folder)
{
    const std::wstring p = folded(path);
    const std::wstring f = folded(folder);
    return p == f || (p.size() > f.size() && p.compare(0, f.size(), f) == 0 && p[f.size()] == L'/');
}

// The extension of a path in lower case, with its dot.
std::string lowerExtension(const fs::path& path)
{
    std::string text = pathToUtf8(path.extension());
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

}

// Adds a format unless its id is taken or badly formed.
bool registerSheetFormat(std::unique_ptr<SheetFormat> format)
{
    if (!format) return false;
    const std::string id(format->id());
    if (!isWellFormedId(id)) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    return r.formats.emplace(id, std::move(format)).second;
}

SheetFormatRegistrar::SheetFormatRegistrar(std::unique_ptr<SheetFormat> format)
{
    registerSheetFormat(std::move(format));
}

// Looks a format up by id.
const SheetFormat* findSheetFormat(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const auto it = r.formats.find(id);
    return it == r.formats.end() ? nullptr : it->second.get();
}

// Lists the formats in id order.
std::vector<const SheetFormat*> allSheetFormats()
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    std::vector<const SheetFormat*> out;
    for (const auto& entry : r.formats) out.push_back(entry.second.get());
    return out;
}

// Checks everything, draws every sheet, then writes the files.
SheetExportReport exportPlanSheets(const fs::path& folder, const Project& project, const SheetExportOptions& options)
{
    SheetExportReport report;
    std::error_code ec;
    fs::path root = fs::absolute(folder, ec).lexically_normal();
    if (ec) root = folder.lexically_normal();
    if (!isProjectFolder(root)) {
        report.status = fail(ErrorCode::NotAProject, "The folder " + pathToUtf8(root) + " holds no project.");
        return report;
    }
    const SheetFormat* format = findSheetFormat(options.format);
    if (format == nullptr) {
        std::string known;
        for (const SheetFormat* entry : allSheetFormats()) known += (known.empty() ? "" : ", ") + std::string(entry->id());
        report.status = fail(ErrorCode::InvalidValue, "The format must be one of " + known + ", not '" + options.format + "'.");
        return report;
    }

    std::vector<Id> floors = options.floors;
    if (floors.empty()) {
        for (const Floor& floor : project.plan.floors) floors.push_back(floor.id);
    }
    if (floors.empty()) {
        report.status = fail(ErrorCode::InvalidValue, "The plan has no floor.");
        return report;
    }
    for (std::size_t i = 0; i < floors.size(); ++i) {
        if (std::ranges::count(floors, floors[i]) > 1) {
            report.status = fail(ErrorCode::InvalidValue, "Floor " + floors[i] + " is named twice.");
            return report;
        }
    }

    const std::string extension = "." + std::string(format->id());
    fs::path out = options.out;
    if (out.empty()) out = fs::path(pathFromUtf8(kExportFolderName)) / pathFromUtf8(kSheetsFolderName);
    if (out.is_relative()) out = root / out;
    out = out.lexically_normal();
    bool asFile = false;
    const std::string given = lowerExtension(out);
    if (!given.empty() && !fs::is_directory(out, ec)) {
        if (given == extension) {
            asFile = true;
        } else if (std::ranges::any_of(allSheetFormats(), [&](const SheetFormat* entry) { return given == "." + std::string(entry->id()); })) {
            report.status = fail(ErrorCode::InvalidValue, "The file " + pathToUtf8(out) + " does not end in " + extension +
                                                              ", the format asked for.");
            return report;
        }
    }
    if (asFile && floors.size() != 1) {
        report.status = fail(ErrorCode::InvalidValue, "A file name takes one floor. Name a folder for several floors, or pick one "
                                                      "floor with --floor.");
        return report;
    }
    for (const std::wstring_view guarded : {std::wstring_view(L"plans"), std::wstring_view(L"build"), std::wstring_view(L"pack")}) {
        if (isInside(out, root / fs::path(guarded))) {
            report.status = fail(ErrorCode::InvalidValue, "A sheet may not be written into the project's " +
                                                              pathToUtf8(fs::path(guarded)) + " folder. Use export/sheets.");
            return report;
        }
    }
    const fs::path directory = asFile ? out.parent_path() : out;
    if (fs::exists(directory, ec) && !fs::is_directory(directory, ec)) {
        report.status = fail(ErrorCode::InvalidValue, pathToUtf8(directory) + " is not a folder.");
        return report;
    }

    PlanSheetOptions drawing;
    drawing.paper = options.paper;
    drawing.dimensions = options.dimensions;
    struct Made {
        SheetFileReport info;
        std::string bytes;
    };
    std::vector<Made> made;
    const std::string stem = exportFileStem(project.settings.name);
    for (const Id& floorId : floors) {
        const PlanSheet sheet = makePlanSheet(project, floorId, drawing);
        if (!sheet.status.ok()) {
            report.status = sheet.status;
            return report;
        }
        Made entry;
        if (const Status written = format->write(sheet, entry.bytes); !written.ok()) {
            report.status = written;
            return report;
        }
        entry.info.floor = sheet.floor;
        entry.info.floorName = sheet.floorName;
        entry.info.file = asFile ? out : directory / pathFromUtf8(stem + "_" + sheet.floor + extension);
        entry.info.format = std::string(format->id());
        entry.info.paper = sheet.paper;
        entry.info.width = sheet.width;
        entry.info.height = sheet.height;
        entry.info.scale = sheet.scale;
        entry.info.rooms = sheet.rooms;
        entry.info.totalArea = sheet.totalArea;
        entry.info.dimensions = sheet.dimensionCount;
        entry.info.bytes = entry.bytes.size();
        made.push_back(std::move(entry));
    }
    for (const Made& entry : made) {
        if (fs::is_directory(entry.info.file, ec)) {
            report.status = fail(ErrorCode::InvalidValue, pathToUtf8(entry.info.file) + " is a folder, not a sheet file.");
            return report;
        }
    }

    fs::create_directories(directory, ec);
    if (!fs::is_directory(directory, ec)) {
        report.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(directory) + " could not be created.");
        return report;
    }
    for (const Made& entry : made) {
        if (const Status written = fileio::writeAtomic(entry.info.file, entry.bytes); !written.ok()) {
            report.status = written;
            report.files.clear();
            return report;
        }
        report.files.push_back(entry.info);
    }
    return report;
}

// The answer object of a sheet export.
Json sheetExportReportToJson(const SheetExportReport& report)
{
    Json files = Json::array();
    for (const SheetFileReport& file : report.files) {
        Json rooms = Json::array();
        for (const SheetRoom& room : file.rooms) {
            Json item = Json::object();
            item["id"] = room.id;
            item["name"] = room.name;
            item["area"] = std::round(room.area * 100.0) / 100.0;
            item["width"] = std::round(room.width * 100.0) / 100.0;
            item["depth"] = std::round(room.depth * 100.0) / 100.0;
            rooms.push_back(std::move(item));
        }
        Json entry = Json::object();
        entry["floor"] = file.floor;
        entry["name"] = file.floorName;
        entry["file"] = pathToUtf8(file.file);
        entry["format"] = file.format;
        entry["paper"] = file.paper;
        entry["paper_mm"] = {{"width", file.width}, {"height", file.height}};
        entry["scale"] = "1:" + std::to_string(file.scale);
        entry["rooms"] = std::move(rooms);
        entry["total_area"] = std::round(file.totalArea * 100.0) / 100.0;
        entry["dimensions"] = file.dimensions;
        entry["bytes"] = file.bytes;
        files.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["files"] = std::move(files);
    return result;
}

}
