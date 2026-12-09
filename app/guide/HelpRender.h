#pragma once

#include "GuideStyle.h"

#include <plynth/core/HelpPages.h>

#include <QString>
#include <QTextDocument>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace plynth::guide {

// What a help page is shown with: the style and the margin round the text. codeLine is the height of a line
// of code in pixels, and 0 leaves it to the font.
struct HelpPageLook {
    GuideStyle style;
    qreal margin = 0;
    int codeLine = 0;
};

// The look of pages for a style: the page padding as margin and a code line taken from the mono font. Call it
// on the main thread, because it measures the font.
HelpPageLook helpPageLook(const GuideStyle& style);

// One help page made ready to show: its document and headings. ok is false when the page could not be read,
// and the document then holds the reason.
struct RenderedHelpPage {
    std::unique_ptr<QTextDocument> document;
    std::vector<plynth::HelpHeading> headings;
    bool ok = false;
};

// Turns Markdown into a styled document. The document belongs to no view while it is built, so nothing is
// laid out until it is shown, and it can be built away from the main thread.
std::unique_ptr<QTextDocument> renderHelpMarkdown(const QString& markdown, const HelpPageLook& look);

// Turns plain text, such as a license, into a document in the mono font.
std::unique_ptr<QTextDocument> renderHelpPlainText(const QString& text, const HelpPageLook& look);

// Reads a help page through core and turns it into a document.
RenderedHelpPage renderHelpPage(const std::filesystem::path& docs, const std::string& id, const HelpPageLook& look);

}
