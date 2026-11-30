#include "plynth/core/PlanSheet.h"

#include <cstdio>

namespace plynth {

namespace {

constexpr double kPointsPerMm = 72.0 / 25.4;

// Writes a number the way a PDF content stream reads it, with three decimals at most.
std::string num(double value)
{
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.3f", value);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text.empty() || text == "-0" ? "0" : text;
}

// Writes a colour as three numbers from 0 to 1.
std::string colour(const std::array<std::uint8_t, 3>& c)
{
    return num(c[0] / 255.0) + " " + num(c[1] / 255.0) + " " + num(c[2] / 255.0);
}

// Turns UTF-8 text into the single bytes of the PDF's WinAnsi font encoding and escapes it for a string.
// A character outside the Latin-1 range becomes "?".
std::string pdfString(std::string_view text)
{
    std::string out = "(";
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        unsigned char byte = '?';
        if (c < 0x80) {
            byte = c;
        } else if (c >= 0xC2 && c <= 0xC3 && i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) {
            byte = static_cast<unsigned char>(((c & 0x03) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3F));
            ++i;
        } else {
            while (i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) ++i;
        }
        if (byte == '(' || byte == ')' || byte == '\\') {
            out += '\\';
            out += static_cast<char>(byte);
        } else if (byte < 32) {
            out += ' ';
        } else {
            out += static_cast<char>(byte);
        }
    }
    out += ")";
    return out;
}

// Writes one sheet as a one page PDF with vector paths and the standard Helvetica fonts, so no font is embedded.
class PdfFormat final : public SheetFormat {
public:
    std::string_view id() const override { return "pdf"; }
    std::string_view name() const override { return "PDF"; }

    // Builds the content stream, then the objects and the cross reference table.
    Status write(const PlanSheet& sheet, std::string& out) const override
    {
        const double pageHeight = sheet.height;
        const auto px = [](double mm) { return num(mm * kPointsPerMm); };
        const auto py = [&](double mm) { return num((pageHeight - mm) * kPointsPerMm); };

        std::string content;
        content += "1 j 1 J\n";
        for (const SheetShape& shape : sheet.shapes) {
            const bool filled = shape.fill != SheetFill::None;
            const bool stroked = shape.line != SheetLine::None;
            if (!filled && !stroked) continue;
            if (filled) content += colour(sheetFillColour(shape.fill)) + " rg\n";
            if (stroked) content += colour(sheetLineColour(shape.line)) + " RG\n" + num(sheetLineWidth(shape.line) * kPointsPerMm) + " w\n";
            std::string path;
            for (const std::vector<Vec2>& ring : shape.rings) {
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    path += px(ring[i].x) + " " + py(ring[i].y) + (i == 0 ? " m\n" : " l\n");
                }
                if (shape.closed && !ring.empty()) path += "h\n";
            }
            if (path.empty()) continue;
            const char* paint = filled ? (stroked ? "B*" : "f*") : "S";
            content += path + paint + "\n";
        }
        for (const SheetText& text : sheet.texts) {
            const double width = sheetTextWidth(text.text, text.size, text.bold);
            const double back = text.anchor == SheetAnchor::Middle ? width / 2.0 : (text.anchor == SheetAnchor::End ? width : 0.0);
            content += colour(sheetTextColour()) + " rg\nBT\n/" + (text.bold ? "F2 " : "F1 ") + num(text.size * kPointsPerMm) + " Tf\n";
            if (text.rotation != 0.0) {
                content += "0 1 -1 0 " + px(text.at.x) + " " + py(text.at.y + back) + " Tm\n";
            } else {
                content += "1 0 0 1 " + px(text.at.x - back) + " " + py(text.at.y) + " Tm\n";
            }
            content += pdfString(text.text) + " Tj\nET\n";
        }

        std::vector<std::string> objects;
        objects.push_back("<< /Type /Catalog /Pages 2 0 R >>");
        objects.push_back("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
        objects.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + num(sheet.width * kPointsPerMm) + " " +
                          num(sheet.height * kPointsPerMm) + "] /Resources << /Font << /F1 5 0 R /F2 6 0 R >> >> /Contents 4 0 R >>");
        objects.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
        objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
        objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
        objects.push_back("<< /Title " + pdfString(sheet.projectName + ", " + (sheet.floorName.empty() ? sheet.floor : sheet.floorName)) +
                          " /Producer (Plynth) >>");

        out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
        std::vector<std::size_t> offsets;
        for (std::size_t i = 0; i < objects.size(); ++i) {
            offsets.push_back(out.size());
            out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
        }
        const std::size_t xref = out.size();
        out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
        for (const std::size_t offset : offsets) {
            char line[32];
            std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
            out += line;
        }
        out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R /Info 7 0 R >>\nstartxref\n" +
               std::to_string(xref) + "\n%%EOF\n";
        return {};
    }
};

const SheetFormatRegistrar registrar(std::make_unique<PdfFormat>());

}

}
