#include "plynth/core/PlanSheet.h"

#include <cstdio>

namespace plynth {

namespace {

// Writes a number with at most two decimals.
std::string num(double value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.2f", value);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text.empty() || text == "-0" ? "0" : text;
}

// Writes a colour as #rrggbb.
std::string hex(const std::array<std::uint8_t, 3>& c)
{
    char buffer[8];
    std::snprintf(buffer, sizeof buffer, "#%02x%02x%02x", c[0], c[1], c[2]);
    return buffer;
}

// Escapes the characters XML does not allow in text and attributes.
std::string escape(std::string_view text)
{
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default:
            if (static_cast<unsigned char>(c) >= 32 || c == '\t') out += c;
        }
    }
    return out;
}

// Writes one sheet as an SVG drawing in millimetres.
class SvgFormat final : public SheetFormat {
public:
    std::string_view id() const override { return "svg"; }
    std::string_view name() const override { return "SVG"; }

    // Builds the whole file text.
    Status write(const PlanSheet& sheet, std::string& out) const override
    {
        out.clear();
        out += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
        out += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + num(sheet.width) + "mm\" height=\"" + num(sheet.height) +
               "mm\" viewBox=\"0 0 " + num(sheet.width) + " " + num(sheet.height) + "\">\n";
        out += "<title>" + escape(sheet.projectName) + ", " + escape(sheet.floorName.empty() ? sheet.floor : sheet.floorName) + "</title>\n";
        out += "<rect x=\"0\" y=\"0\" width=\"" + num(sheet.width) + "\" height=\"" + num(sheet.height) + "\" fill=\"#ffffff\"/>\n";
        for (const SheetShape& shape : sheet.shapes) {
            std::string d;
            for (const std::vector<Vec2>& ring : shape.rings) {
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    d += (i == 0 ? "M" : "L") + num(ring[i].x) + " " + num(ring[i].y);
                }
                if (shape.closed && !ring.empty()) d += "Z";
            }
            if (d.empty()) continue;
            out += "<path d=\"" + d + "\" fill=\"" + (shape.fill == SheetFill::None ? std::string("none") : hex(sheetFillColour(shape.fill))) + "\"";
            if (shape.fill != SheetFill::None && shape.rings.size() > 1) out += " fill-rule=\"evenodd\"";
            if (shape.line == SheetLine::None) {
                out += " stroke=\"none\"";
            } else {
                out += " stroke=\"" + hex(sheetLineColour(shape.line)) + "\" stroke-width=\"" + num(sheetLineWidth(shape.line)) +
                       "\" stroke-linejoin=\"round\" stroke-linecap=\"round\"";
            }
            out += "/>\n";
        }
        for (const SheetText& text : sheet.texts) {
            const char* anchor = text.anchor == SheetAnchor::Middle ? "middle" : (text.anchor == SheetAnchor::End ? "end" : "start");
            out += "<text";
            if (text.rotation != 0.0) {
                out += " transform=\"translate(" + num(text.at.x) + " " + num(text.at.y) + ") rotate(" + num(text.rotation) + ")\"";
            } else {
                out += " x=\"" + num(text.at.x) + "\" y=\"" + num(text.at.y) + "\"";
            }
            out += std::string(" font-family=\"Helvetica, Arial, sans-serif\" font-size=\"") + num(text.size) + "\" text-anchor=\"" + anchor +
                   "\" fill=\"" + hex(sheetTextColour()) + "\"" + (text.bold ? " font-weight=\"bold\"" : "") + ">" +
                   escape(text.text) + "</text>\n";
        }
        out += "</svg>\n";
        return {};
    }
};

const SheetFormatRegistrar registrar(std::make_unique<SvgFormat>());

}

}
