#pragma once

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The layout rules of the texture atlas and the trim sheets of the native export: where pictures go on a page and how a
// face's UVs move with them. A picture is only ever copied at its own size, never scaled, so the texel density of every
// surface stays what it was. UVs are glTF's: v counts down from the top row of a picture, and rows count from the top.
namespace plynth::nativesheets {

// The largest side a page grows to before the pictures go on a second page. A picture larger than this gets a page of its
// own size.
inline constexpr int kMaxPage = 8192;
// Pixels of a picture's own edge repeated around it in an atlas, so mip levels and filtering never read a neighbour's
// colours; the thinner padding is tried when the full one makes a page larger than its pictures.
inline constexpr int kAtlasPad = 8;
inline constexpr int kThinPad = 2;
// Rows of the picture's true neighbour rows added above and below a trim band, for the same reason.
inline constexpr int kTrimPad = 4;
// How far a UV may lie outside its range before a face no longer fits.
inline constexpr double kEps = 1e-4;
// A picture whose sides are both at most this is one colour kept as a value, so it is never put on a page.
inline constexpr int kTinySide = 4;

struct Rect {
    std::string key;
    int width = 0;
    int height = 0;
};

struct AtlasPage {
    int width = 0;
    int height = 0;
    std::map<std::string, std::pair<int, int>> places; // key to (x, y) of the padded rectangle, y from the top
};

struct SheetPage {
    int height = 0;
    std::map<std::string, int> places; // key to the band's top row
};

// The smallest power of two not below the value, and 1 for a value below 1.
int pow2Up(int value);

// Packs padded rectangles into pages by shelves, tallest first; both sides of a page are powers of two. A page grows up to
// maxSide before another page is started; a rectangle larger than that gets a page of its own size. The same input always
// gives the same pages.
std::vector<AtlasPage> packRects(const std::vector<Rect>& sizes, int maxSide = kMaxPage);

// Stacks rows of one width into sheets of at most maxSide rows; keys are given with their heights. The height of a sheet is
// the next power of two. A row taller than maxSide gets a sheet of its own.
std::vector<SheetPage> stackRows(const std::vector<Rect>& rows, int maxSide = kMaxPage);

// The rows of a picture a trim band needs, from the lowest and highest V of the faces (each moved to start in 0 to 1) and
// the picture's height: (first row, row count) counted from the top. Empty when the faces cover more than one copy.
std::optional<std::pair<int, int>> trimBand(double vmin, double vmax, int height);

// Where a corner of an atlas member lands on its page, in 0 to 1: u and v are moved by the face's whole number shift first
// and kept inside 0 to 1, then scaled to the picture's pixels inside the padded place.
std::pair<float, float> atlasUv(float u, float v, int shiftU, int shiftV, int width, int height, int placeX, int placeY, int pad,
                                int pageWidth, int pageHeight);

// Where a corner of a trim member lands on its sheet. U keeps its value, since a sheet is as wide as the picture and repeats
// along U as before; V is moved by the shift and set inside the band, which starts at row first of the picture and sits at
// row place of the sheet.
std::pair<float, float> trimUv(float u, float v, int shiftV, int height, int first, int place, int sheetHeight, int pad = kTrimPad);

}
