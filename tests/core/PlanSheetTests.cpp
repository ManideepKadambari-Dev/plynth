#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/PlanSheet.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/RoomTypes.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A project of the 4 m square with a living room, a door and a window.
Project squareWithRoom()
{
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat & Co";
    Floor& floor = project.plan.floors[0];
    Room room;
    room.id = "r1";
    room.type = "living";
    room.walls = {"w1", "w2", "w3", "w4"};
    floor.rooms.push_back(room);
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    floor.openings.push_back(door);
    Opening window;
    window.id = "o2";
    window.wall = "w3";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    floor.openings.push_back(window);
    return project;
}

// The whole content of a file.
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Says whether any text of the sheet is exactly this.
bool hasText(const PlanSheet& sheet, const std::string& text)
{
    return std::ranges::any_of(sheet.texts, [&](const SheetText& t) { return t.text == text; });
}

}

TEST_CASE("a plan sheet draws the walls, names the room with its area and measures the building", "[core][sheet]") {
    const Project project = squareWithRoom();
    const PlanSheet sheet = makePlanSheet(project, "f1", {});
    requireOk(sheet.status);
    CHECK(sheet.paper == "a3");
    CHECK(sheet.scale >= 20);
    CHECK(sheet.scale <= 50);
    CHECK((sheet.width == 420.0 || sheet.height == 420.0));
    REQUIRE(sheet.rooms.size() == 1);
    CHECK(sheet.rooms[0].id == "r1");
    CHECK(sheet.rooms[0].name == roomTypeName(std::optional<std::string>("living")));
    CHECK(sheet.rooms[0].area == Catch::Approx(3.8 * 3.8).margin(0.01));
    CHECK(sheet.totalArea == Catch::Approx(sheet.rooms[0].area));
    CHECK(hasText(sheet, sheet.rooms[0].name));
    CHECK(hasText(sheet, "14.44 m\xC2\xB2"));
    CHECK(hasText(sheet, "3.80 \xC3\x97 3.80 m"));
    CHECK(hasText(sheet, "4.20 m"));
    CHECK(sheet.dimensionCount == 2);
    CHECK(hasText(sheet, "Flat & Co"));
    CHECK(hasText(sheet, "Floor 1"));
    CHECK(std::ranges::any_of(sheet.shapes, [](const SheetShape& s) { return s.fill == SheetFill::Wall; }));
    CHECK(std::ranges::any_of(sheet.shapes, [](const SheetShape& s) { return s.fill == SheetFill::Paper; }));

    PlanSheetOptions plain;
    plain.dimensions = false;
    const PlanSheet without = makePlanSheet(project, "f1", plain);
    requireOk(without.status);
    CHECK(without.dimensionCount == 0);
    CHECK_FALSE(hasText(without, "4.20 m"));
}

TEST_CASE("a long thin plan turns the paper and a4 is smaller than a3", "[core][sheet]") {
    Project project = squareWithRoom();
    Floor& floor = project.plan.floors[0];
    floor.points[2].y = 12.0;
    floor.points[3].y = 12.0;
    const PlanSheet a3 = makePlanSheet(project, "f1", {});
    requireOk(a3.status);
    CHECK(a3.height > a3.width);

    PlanSheetOptions small;
    small.paper = "a4";
    const PlanSheet a4 = makePlanSheet(project, "f1", small);
    requireOk(a4.status);
    CHECK(a4.scale > a3.scale);
    CHECK(std::min(a4.width, a4.height) == 210.0);
}

TEST_CASE("a plan sheet refuses an unknown floor, a floor with no walls and an unknown paper", "[core][sheet]") {
    Project project = squareWithRoom();
    CHECK(makePlanSheet(project, "f9", {}).status.code == ErrorCode::NotFound);
    PlanSheetOptions odd;
    odd.paper = "letter";
    CHECK(makePlanSheet(project, "f1", odd).status.code == ErrorCode::InvalidValue);
    Floor empty;
    empty.id = "f2";
    empty.name = "Roof";
    project.plan.floors.push_back(empty);
    CHECK(makePlanSheet(project, "f2", {}).status.code == ErrorCode::InvalidValue);
}

TEST_CASE("the svg format writes a valid looking drawing with escaped text", "[core][sheet]") {
    const PlanSheet sheet = makePlanSheet(squareWithRoom(), "f1", {});
    requireOk(sheet.status);
    const SheetFormat* svg = findSheetFormat("svg");
    REQUIRE(svg != nullptr);
    std::string text;
    requireOk(svg->write(sheet, text));
    CHECK(text.rfind("<?xml", 0) == 0);
    CHECK(text.find("<svg ") != std::string::npos);
    CHECK(text.find("viewBox=\"0 0 ") != std::string::npos);
    CHECK(text.find("Flat &amp; Co") != std::string::npos);
    CHECK(text.find("Flat & Co") == std::string::npos);
    CHECK(text.find("14.44 m\xC2\xB2") != std::string::npos);
    CHECK(text.find("4.20 m") != std::string::npos);
    CHECK(text.find("rotate(-90)") != std::string::npos);
    CHECK(text.substr(text.size() - 7) == "</svg>\n");
    CHECK(std::ranges::count(text, '<') == std::ranges::count(text, '>'));
}

TEST_CASE("the pdf format writes one page with a correct cross reference table", "[core][sheet]") {
    const PlanSheet sheet = makePlanSheet(squareWithRoom(), "f1", {});
    requireOk(sheet.status);
    const SheetFormat* pdf = findSheetFormat("pdf");
    REQUIRE(pdf != nullptr);
    std::string bytes;
    requireOk(pdf->write(sheet, bytes));
    CHECK(bytes.rfind("%PDF-1.4\n", 0) == 0);
    CHECK(bytes.substr(bytes.size() - 6) == "%%EOF\n");
    CHECK(bytes.find("/Type /Page ") != std::string::npos);
    CHECK(bytes.find("/BaseFont /Helvetica ") != std::string::npos);
    CHECK(bytes.find("14.44 m\xB2") != std::string::npos); // the WinAnsi byte for the square sign

    const std::size_t startxref = bytes.rfind("startxref\n");
    REQUIRE(startxref != std::string::npos);
    const std::size_t xref = std::stoull(bytes.substr(startxref + 10));
    CHECK(bytes.compare(xref, 5, "xref\n") == 0);
    // The line after "xref" is "0 <count>", then the free entry, then one 20 byte line for each object.
    const std::size_t countLine = xref + 5;
    const int count = std::stoi(bytes.substr(countLine + 2));
    std::size_t line = bytes.find('\n', countLine) + 1; // the free entry
    line += 20;
    for (int i = 1; i < count; ++i) {
        const std::size_t offset = std::stoull(bytes.substr(line, 10));
        const std::string head = std::to_string(i) + " 0 obj";
        CHECK(bytes.compare(offset, head.size(), head) == 0);
        line += 20;
    }
    // The stream length matches the stream.
    const std::size_t lengthAt = bytes.find("/Length ");
    const std::size_t length = std::stoull(bytes.substr(lengthAt + 8));
    const std::size_t begin = bytes.find("stream\n", lengthAt) + 7;
    CHECK(bytes.compare(begin + length, 10, "endstream\n") == 0);
}

TEST_CASE("sheet formats are a registry and a taken id is refused", "[core][sheet]") {
    const std::vector<const SheetFormat*> all = allSheetFormats();
    REQUIRE(all.size() >= 2);
    CHECK(all[0]->id() == "pdf");
    CHECK(all[1]->id() == "svg");
    CHECK(findSheetFormat("png") == nullptr);

    class Dup final : public SheetFormat {
    public:
        std::string_view id() const override { return "svg"; }
        std::string_view name() const override { return "Again"; }
        Status write(const PlanSheet&, std::string&) const override { return {}; }
    };
    CHECK_FALSE(registerSheetFormat(std::make_unique<Dup>()));
    class Bad final : public SheetFormat {
    public:
        std::string_view id() const override { return "Bad Id"; }
        std::string_view name() const override { return "Bad"; }
        Status write(const PlanSheet&, std::string&) const override { return {}; }
    };
    CHECK_FALSE(registerSheetFormat(std::make_unique<Bad>()));
}

TEST_CASE("text widths follow Helvetica", "[core][sheet]") {
    CHECK(sheetTextWidth("0", 10.0, false) == Catch::Approx(5.56));
    CHECK(sheetTextWidth("", 10.0, false) == 0.0);
    CHECK(sheetTextWidth("m", 10.0, false) == Catch::Approx(8.33));
    CHECK(sheetTextWidth("m", 10.0, true) > sheetTextWidth("m", 10.0, false));
}

TEST_CASE("exportPlanSheets writes one file for each floor and changes nothing when it refuses", "[core][sheet]") {
    TempDir tmp("plan-sheets");
    const fs::path folder = tmp.path() / "My Flat";
    Project project = squareWithRoom();
    project.settings.name = "My Flat";
    requireOk(saveProject(project, folder, {}));

    SheetExportOptions options;
    options.format = "svg";
    const SheetExportReport report = exportPlanSheets(folder, project, options);
    requireOk(report.status);
    REQUIRE(report.files.size() == 1);
    const fs::path expected = (folder / "export" / "sheets" / "My_Flat_f1.svg").lexically_normal();
    CHECK(report.files[0].file == expected);
    CHECK(fs::exists(expected));
    CHECK(report.files[0].bytes == fs::file_size(expected));
    CHECK(readAll(expected).find("14.44") != std::string::npos);

    const Json json = sheetExportReportToJson(report);
    REQUIRE(json["files"].size() == 1);
    const Json& file = json["files"][0];
    for (const char* key : {"floor", "name", "file", "format", "paper", "paper_mm", "scale", "rooms", "total_area", "dimensions", "bytes"}) {
        INFO(key);
        CHECK(file.contains(key));
    }
    CHECK(file["rooms"][0]["area"] == 14.44);
    CHECK(file["format"] == "svg");
    CHECK(file["scale"].get<std::string>().rfind("1:", 0) == 0);

    // Refusals leave the folder as it is.
    const auto count = [&] {
        return std::distance(fs::recursive_directory_iterator(folder / "export"), fs::recursive_directory_iterator());
    };
    const auto before = count();
    SheetExportOptions bad = options;
    bad.format = "png";
    CHECK(exportPlanSheets(folder, project, bad).status.code == ErrorCode::InvalidValue);
    bad = options;
    bad.floors = {"f1", "f9"};
    CHECK(exportPlanSheets(folder, project, bad).status.code == ErrorCode::NotFound);
    bad = options;
    bad.out = "plans/sheets";
    CHECK(exportPlanSheets(folder, project, bad).status.code == ErrorCode::InvalidValue);
    bad = options;
    bad.out = "build/x.svg";
    CHECK(exportPlanSheets(folder, project, bad).status.code == ErrorCode::InvalidValue);
    bad = options;
    bad.out = "elsewhere/plan.pdf";
    CHECK(exportPlanSheets(folder, project, bad).status.code == ErrorCode::InvalidValue);
    bad = options;
    bad.paper = "a0";
    CHECK(exportPlanSheets(folder, project, bad).status.code == ErrorCode::InvalidValue);
    CHECK(exportPlanSheets(tmp.path() / "nothing", project, options).status.code == ErrorCode::NotAProject);
    CHECK_FALSE(fs::exists(folder / "elsewhere"));
    CHECK(count() == before);

    // A second floor with no walls stops the whole export before any file is written.
    Project two = project;
    Floor roof;
    roof.id = "f2";
    roof.name = "Roof";
    two.plan.floors.push_back(roof);
    SheetExportOptions all;
    all.format = "pdf";
    all.out = "fresh";
    CHECK(exportPlanSheets(folder, two, all).status.code == ErrorCode::InvalidValue);
    CHECK_FALSE(fs::exists(folder / "fresh"));

    // One floor to a named file; a named file with two floors is refused.
    SheetExportOptions named;
    named.format = "pdf";
    named.floors = {"f1"};
    named.out = "mine/plan.PDF";
    const SheetExportReport one = exportPlanSheets(folder, two, named);
    requireOk(one.status);
    CHECK(one.files[0].file == (folder / "mine" / "plan.PDF").lexically_normal());
    CHECK(readAll(one.files[0].file).rfind("%PDF-1.4", 0) == 0);
    named.floors.clear();
    CHECK(exportPlanSheets(folder, two, named).status.code == ErrorCode::InvalidValue);
}
