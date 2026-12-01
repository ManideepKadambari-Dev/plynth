#pragma once

#include "Geometry.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// A measured plan sheet: one floor drawn on paper at a round scale, with its walls, openings, stairs, room
// names with areas, dimension lines and a title block, for printing or handing on ("plynth export sheets").
// makePlanSheet works out the drawing as plain shapes and texts in millimetres on the paper, y pointing down,
// the origin at the top left corner. A sheet format (registry below) turns that drawing into a file, so core
// writes SVG and PDF itself and a new format is one new file (DESIGN.md section 4).

inline constexpr std::string_view kSheetsFolderName = "sheets"; // inside export/

// What a shape is filled with.
enum class SheetFill { None, Room, Wall, Paper };
// How a shape's outline is drawn.
enum class SheetLine { None, Heavy, Normal, Fine, Dimension };
// Where a text sits on its anchor point.
enum class SheetAnchor { Start, Middle, End };

// One or more rings drawn together. A closed shape may have holes (rings with the odd-even rule); an open
// shape is one polyline.
struct SheetShape {
    std::vector<std::vector<Vec2>> rings;
    bool closed = true;
    SheetFill fill = SheetFill::None;
    SheetLine line = SheetLine::None;
};

// One line of text. at is the baseline point; size is the text height in millimetres; rotation is 0 or -90
// (reads upward); bold picks the heavier face.
struct SheetText {
    Vec2 at;
    std::string text; // UTF-8
    double size = 3.0;
    SheetAnchor anchor = SheetAnchor::Start;
    double rotation = 0.0;
    bool bold = false;
};

// One room of the sheet, as listed in the title block and in the command's answer.
struct SheetRoom {
    Id id;
    std::string name;
    double area = 0.0; // square metres of floor inside the walls
    double width = 0.0;  // the room's width and depth in metres, from its floor area's bounding box
    double depth = 0.0;
};

struct PlanSheet {
    Status status; // NotFound for an unknown floor, InvalidValue when there is nothing to draw or the paper is unknown
    Id floor;
    std::string floorName;
    std::string projectName;
    std::string paper = "a3";      // "a4" or "a3"
    double width = 0.0;            // paper size in millimetres, after turning it to fit the drawing
    double height = 0.0;
    int scale = 100;               // the sheet is drawn 1 : scale
    std::vector<SheetShape> shapes; // in drawing order
    std::vector<SheetText> texts;
    std::vector<SheetRoom> rooms;
    double totalArea = 0.0;        // sum of the room areas
    int dimensionCount = 0;
};

struct PlanSheetOptions {
    std::string paper = "a3"; // "a4" or "a3"
    bool dimensions = true;
};

// Draws one floor. The paper is turned to portrait or landscape and the scale picked from the usual 1:10 to
// 1:2000 so the whole drawing fits. NotFound for a floor that is not in the plan, InvalidValue for a floor with
// no walls and for a paper other than "a4" or "a3".
PlanSheet makePlanSheet(const Project& project, const Id& floor, const PlanSheetOptions& options);

// The colour of a fill or a line, red, green and blue, and the width of a line in millimetres. Every format
// uses these so all agree.
std::array<std::uint8_t, 3> sheetFillColour(SheetFill fill);
std::array<std::uint8_t, 3> sheetLineColour(SheetLine line);
double sheetLineWidth(SheetLine line);
// The colour of the text.
std::array<std::uint8_t, 3> sheetTextColour();

// How wide a text is in millimetres in the sans serif face every format uses (the widths of Helvetica).
double sheetTextWidth(std::string_view text, double size, bool bold);

// A sheet format is a registry entry: it writes a drawn sheet as the bytes of one file. Its id is the --format
// word ("svg", "pdf") and the file extension. Each lives in its own file in core/src/sheets/ with a
// SheetFormatRegistrar at namespace scope, built into an OBJECT library, so adding one never edits existing code.
class SheetFormat {
public:
    virtual ~SheetFormat() = default;

    // Stable lower case id, also the file extension without the dot.
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "PDF".
    virtual std::string_view name() const = 0;
    // The file as bytes.
    virtual Status write(const PlanSheet& sheet, std::string& out) const = 0;
};

// Adds a format. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerSheetFormat(std::unique_ptr<SheetFormat> format);

// Registers a format while the program starts.
struct SheetFormatRegistrar {
    explicit SheetFormatRegistrar(std::unique_ptr<SheetFormat> format);
};

// The format with this id. Null when there is none.
const SheetFormat* findSheetFormat(std::string_view id);

// Every format, sorted by id.
std::vector<const SheetFormat*> allSheetFormats();

struct SheetExportOptions {
    std::vector<Id> floors;   // empty: every floor
    std::string format = "pdf";
    std::string paper = "a3";
    bool dimensions = true;
    // Empty: export/sheets in the project folder. Relative: inside the project folder. A folder gets one file
    // for each floor named <Stem>_<floor>.<format>. With one floor, a path that ends in the format's extension is
    // the file itself. It may not be inside the project's plans/, build/ or pack/ folders.
    std::filesystem::path out;
};

struct SheetFileReport {
    Id floor;
    std::string floorName;
    std::filesystem::path file; // absolute
    std::string format;
    std::string paper;
    double width = 0.0;
    double height = 0.0;
    int scale = 100;
    std::vector<SheetRoom> rooms;
    double totalArea = 0.0;
    int dimensions = 0;
    std::uint64_t bytes = 0;
};

struct SheetExportReport {
    Status status; // NotAProject, NotFound, InvalidValue, CannotWrite; nothing is written unless every sheet is made
    std::vector<SheetFileReport> files;
};

// Draws the floors and writes one file each. Every floor and the output path are checked and every sheet is
// made before the first file is written, so a refusal changes nothing. Reads only the project it is given.
SheetExportReport exportPlanSheets(const std::filesystem::path& folder, const Project& project,
                                   const SheetExportOptions& options);

// The answer of "plynth export sheets": format, paper and the files, each with floor, name, file, scale,
// paper size, rooms (id, name, area, width, depth), area and dimension count. Paths are absolute, UTF-8, forward
// slashes.
Json sheetExportReportToJson(const SheetExportReport& report);

}
