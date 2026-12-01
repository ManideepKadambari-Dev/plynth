#include "plynth/core/detection/PlanSymbols.h"

#include <memory>
#include <string>
#include <utility>

namespace plynth {

namespace {

// The ranges, height and drawing of one symbol of the built-in set. Every entry is drawn by the function it is
// given, as a plan drawing would show the item from above with its front at the bottom.
struct Sizes {
    double minWidth;
    double maxWidth;
    double minDepth;
    double maxDepth;
    double height;
    double period = 360.0; // degrees after which the drawing looks the same
};

using DrawFn = void (*)(SymbolCanvas&);

class BuiltInSymbol : public Symbol {
public:
    BuiltInSymbol(std::string id, std::string kind, std::string name, Sizes sizes, DrawFn draw)
        : id_(std::move(id)), kind_(std::move(kind)), name_(std::move(name)), sizes_(sizes), draw_(draw)
    {
    }

    std::string_view id() const override { return id_; }
    std::string_view kind() const override { return kind_; }
    std::string_view name() const override { return name_; }
    double minWidth() const override { return sizes_.minWidth; }
    double maxWidth() const override { return sizes_.maxWidth; }
    double minDepth() const override { return sizes_.minDepth; }
    double maxDepth() const override { return sizes_.maxDepth; }
    double height() const override { return sizes_.height; }
    double rotationPeriod() const override { return sizes_.period; }
    void draw(SymbolCanvas& canvas) const override { draw_(canvas); }

private:
    std::string id_;
    std::string kind_;
    std::string name_;
    Sizes sizes_;
    DrawFn draw_;
};

// Adds a built-in symbol to the registry while the program starts.
SymbolRegistrar add(std::string id, std::string kind, std::string name, Sizes sizes, DrawFn draw)
{
    return SymbolRegistrar(std::make_unique<BuiltInSymbol>(std::move(id), std::move(kind), std::move(name), sizes, draw));
}

// A double bed seen from above: two pillows at the head and the fold of the cover.
void drawBedDouble(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.box(0.07, 0.04, 0.40, 0.2);
    c.box(0.53, 0.04, 0.40, 0.2);
    c.line(0.0, 0.38, 1.0, 0.38);
}

// A single bed: one pillow.
void drawBedSingle(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.box(0.15, 0.04, 0.70, 0.2);
    c.line(0.0, 0.38, 1.0, 0.38);
}

// A sofa for three: arms, a back and three seat cushions.
void drawSofaThree(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.line(0.0, 0.28, 1.0, 0.28);
    c.line(0.1, 0.28, 0.1, 1.0);
    c.line(0.9, 0.28, 0.9, 1.0);
    c.line(0.367, 0.28, 0.367, 1.0);
    c.line(0.633, 0.28, 0.633, 1.0);
}

// A sofa for two.
void drawSofaTwo(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.line(0.0, 0.28, 1.0, 0.28);
    c.line(0.12, 0.28, 0.12, 1.0);
    c.line(0.88, 0.28, 0.88, 1.0);
    c.line(0.5, 0.28, 0.5, 1.0);
}

// A table with two chairs on each long side.
void drawTableFour(SymbolCanvas& c)
{
    c.box(0.0, 0.2, 1.0, 0.6);
    c.box(0.18, 0.0, 0.2, 0.14);
    c.box(0.62, 0.0, 0.2, 0.14);
    c.box(0.18, 0.86, 0.2, 0.14);
    c.box(0.62, 0.86, 0.2, 0.14);
}

// A table with three chairs on each long side.
void drawTableSix(SymbolCanvas& c)
{
    c.box(0.0, 0.2, 1.0, 0.6);
    for (double x : {0.08, 0.4, 0.72}) {
        c.box(x, 0.0, 0.2, 0.14);
        c.box(x, 0.86, 0.2, 0.14);
    }
}

// A square table with a chair on every side.
void drawTableSquare(SymbolCanvas& c)
{
    c.box(0.2, 0.2, 0.6, 0.6);
    c.box(0.4, 0.0, 0.2, 0.14);
    c.box(0.4, 0.86, 0.2, 0.14);
    c.box(0.0, 0.4, 0.14, 0.2);
    c.box(0.86, 0.4, 0.14, 0.2);
}

// A round table with four chairs.
void drawTableRound(SymbolCanvas& c)
{
    c.ellipse(0.5, 0.5, 0.3, 0.3);
    c.box(0.4, 0.0, 0.2, 0.14);
    c.box(0.4, 0.86, 0.2, 0.14);
    c.box(0.0, 0.4, 0.14, 0.2);
    c.box(0.86, 0.4, 0.14, 0.2);
}

// A toilet: the cistern at the back and the bowl in front of it.
void drawToilet(SymbolCanvas& c)
{
    c.box(0.15, 0.0, 0.7, 0.28);
    c.ellipse(0.5, 0.64, 0.4, 0.34);
}

// A hand basin: the bowl and the tap.
void drawBasin(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.ellipse(0.5, 0.58, 0.34, 0.3);
    c.ellipse(0.5, 0.12, 0.05, 0.05);
}

// A bath: the outer rim, the tub inside it and the drain.
void drawBath(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.box(0.1, 0.06, 0.8, 0.88);
    c.ellipse(0.5, 0.85, 0.05, 0.03);
}

// A shower tray: a square with a diagonal and the drain. The diagonal makes a quarter turn and a mirror look the
// same, so it is read to a quarter turn.
void drawShower(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.line(0.0, 0.0, 1.0, 1.0);
    c.ellipse(0.5, 0.5, 0.08, 0.08);
}

// A kitchen counter with a sink in the middle, which looks the same turned half a turn.
void drawKitchenCounter(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.box(0.35, 0.16, 0.3, 0.68);
    c.ellipse(0.5, 0.5, 0.06, 0.1);
}

// A run of kitchen cabinets.
void drawKitchenCabinets(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.line(0.25, 0.0, 0.25, 1.0);
    c.line(0.5, 0.0, 0.5, 1.0);
    c.line(0.75, 0.0, 0.75, 1.0);
}

// A stove with four rings.
void drawStove(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    for (double x : {0.27, 0.73}) {
        for (double y : {0.27, 0.73}) c.ellipse(x, y, 0.15, 0.15);
    }
}

// A fridge: the door line and a handle.
void drawFridge(SymbolCanvas& c)
{
    c.box(0.0, 0.0, 1.0, 1.0);
    c.line(0.0, 0.3, 1.0, 0.3);
    c.line(0.2, 0.45, 0.2, 0.9);
    c.line(0.8, 0.0, 0.8, 0.3);
}

const SymbolRegistrar bedDouble = add("bed_double", "bed", "Double bed", {1.2, 2.3, 1.7, 2.4, 0.5}, drawBedDouble);
const SymbolRegistrar bedSingle = add("bed_single", "bed", "Single bed", {0.75, 1.3, 1.7, 2.4, 0.5}, drawBedSingle);
const SymbolRegistrar sofaThree = add("sofa_three", "sofa", "Sofa for three", {1.7, 2.8, 0.7, 1.15, 0.85}, drawSofaThree);
const SymbolRegistrar sofaTwo = add("sofa_two", "sofa", "Sofa for two", {1.2, 1.8, 0.7, 1.15, 0.85}, drawSofaTwo);
const SymbolRegistrar tableFour = add("table_four", "table", "Table with four chairs", {1.2, 2.2, 0.9, 1.7, 0.75, 180.0}, drawTableFour);
const SymbolRegistrar tableSix = add("table_six", "table", "Table with six chairs", {1.7, 3.4, 0.9, 1.7, 0.75, 180.0}, drawTableSix);
const SymbolRegistrar tableSquare = add("table_square", "table", "Square table with chairs", {1.0, 1.9, 1.0, 1.9, 0.75, 90.0}, drawTableSquare);
const SymbolRegistrar tableRound = add("table_round", "table", "Round table with chairs", {1.0, 2.2, 1.0, 2.2, 0.75, 90.0}, drawTableRound);
const SymbolRegistrar toilet = add("toilet", "toilet", "Toilet", {0.3, 0.55, 0.5, 0.9, 0.8}, drawToilet);
const SymbolRegistrar basin = add("basin", "basin", "Basin", {0.35, 0.9, 0.3, 0.7, 0.85}, drawBasin);
const SymbolRegistrar bath = add("bath", "bath", "Bath", {0.65, 1.2, 1.4, 2.1, 0.55}, drawBath);
const SymbolRegistrar shower = add("shower", "shower", "Shower", {0.7, 1.4, 0.7, 1.4, 2.0, 90.0}, drawShower);
const SymbolRegistrar kitchenCounter = add("kitchen_counter_sink", "kitchen_counter", "Counter with sink", {1.0, 3.5, 0.5, 0.8, 0.9, 180.0}, drawKitchenCounter);
const SymbolRegistrar kitchenCabinets = add("kitchen_counter_cabinets", "kitchen_counter", "Cabinet run", {1.0, 3.5, 0.5, 0.8, 0.9, 180.0}, drawKitchenCabinets);
const SymbolRegistrar stove = add("stove", "stove", "Stove", {0.5, 0.95, 0.5, 0.95, 0.9, 90.0}, drawStove);
const SymbolRegistrar fridge = add("fridge", "fridge", "Fridge", {0.5, 1.0, 0.5, 0.9, 1.8}, drawFridge);

}

}
