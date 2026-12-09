#include "HelpRender.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextFormat>
#include <QTextFragment>
#include <QTextFrame>
#include <QTextLength>
#include <QTextTable>
#include <QTextTableCell>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace plynth::guide {

namespace {

// How strongly a callout is tinted with its tone, out of 255.
constexpr int kCalloutAlpha = 36;
// The width of the hairlines of a table, in pixels.
constexpr int kHairline = 1;

using Span = std::pair<int, int>;

// A "[!NOTE]" style marker at the start of a callout, to be replaced by a coloured title.
struct Marker {
    int position = 0;
    int length = 0;
    QString title;
    QColor color;
    bool more = false;
};

// A new empty document in the page font, with no undo history to keep.
std::unique_ptr<QTextDocument> emptyDocument(const QFont& font, qreal margin)
{
    auto document = std::make_unique<QTextDocument>();
    document->setUndoRedoEnabled(false);
    document->setDefaultFont(font);
    document->setDocumentMargin(margin);
    return document;
}

// A text format that carries a font, so it can be merged over text without touching its other looks.
QTextCharFormat fontFormat(const QFont& font)
{
    QTextCharFormat format;
    format.setFont(font, QTextCharFormat::FontPropertiesSpecifiedOnly);
    QStringList families = font.families();
    if (families.isEmpty()) families = QStringList{font.family()};
    format.setFontFamilies(families);
    return format;
}

// Says whether a block is a line of a code block. Qt marks those on the block, not on their text.
bool isCodeBlock(const QTextBlockFormat& format)
{
    return format.hasProperty(QTextFormat::BlockCodeFence) || format.hasProperty(QTextFormat::BlockCodeLanguage) ||
           format.nonBreakableLines();
}

// Says whether a block is part of a block quote.
bool isQuote(const QTextBlockFormat& format)
{
    return format.hasProperty(QTextFormat::BlockQuoteLevel);
}

// Collects every table of the document, in document order.
void collectTables(QTextFrame* frame, std::vector<QTextTable*>& out)
{
    for (QTextFrame* child : frame->childFrames()) {
        if (auto* table = qobject_cast<QTextTable*>(child)) out.push_back(table);
        collectTables(child, out);
    }
}

// The marker a GitHub alert starts with, such as [!NOTE], and the white space after it.
const QRegularExpression& calloutMarker()
{
    static const QRegularExpression pattern(
        QStringLiteral(R"(^\[!(NOTE|TIP|WARNING|IMPORTANT|CAUTION)\][\s\x{2028}]*)"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

// The tone color of a callout word.
QColor markerColor(const QString& word, const GuideStyle& s)
{
    if (word == QLatin1String("TIP")) return s.success;
    if (word == QLatin1String("WARNING")) return s.warning;
    if (word == QLatin1String("IMPORTANT")) return s.accent;
    if (word == QLatin1String("CAUTION")) return s.danger;
    return s.info;
}

// The title shown in place of a callout marker.
QString markerTitle(const QString& word)
{
    if (word == QLatin1String("TIP")) return QCoreApplication::translate("HelpRender", "Tip");
    if (word == QLatin1String("WARNING")) return QCoreApplication::translate("HelpRender", "Warning");
    if (word == QLatin1String("IMPORTANT")) return QCoreApplication::translate("HelpRender", "Important");
    if (word == QLatin1String("CAUTION")) return QCoreApplication::translate("HelpRender", "Caution");
    return QCoreApplication::translate("HelpRender", "Note");
}

// Gives the whole page its look in one pass. The places are found first and then changed inside one edit,
// because changing text while walking it, or one change at a time, is slow on long pages.
void styleDocument(QTextDocument* document, const HelpPageLook& look)
{
    const GuideStyle& s = look.style;

    std::vector<QTextTable*> tables;
    collectTables(document->rootFrame(), tables);

    QTextCursor cursor(document);
    cursor.beginEditBlock();

    std::vector<Span> tableRanges;
    std::vector<Span> headerText;
    for (QTextTable* table : tables) {
        QTextTableFormat format = table->format();
        format.setBorder(kHairline);
        if (s.divider.isValid()) format.setBorderBrush(s.divider);
        format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        format.setBorderCollapse(true);
        format.setCellSpacing(0);
        format.setCellPadding(s.gapTight);
        format.setWidth(QTextLength(QTextLength::PercentageLength, 100));
        format.setTopMargin(s.gapTight);
        format.setBottomMargin(s.gapWide);
        table->setFormat(format);
        tableRanges.emplace_back(table->firstPosition(), table->lastPosition());
        if (table->rows() < 1) continue;
        for (int column = 0; column < table->columns(); ++column) {
            QTextTableCell cell = table->cellAt(0, column);
            if (!cell.isValid()) continue;
            const int first = cell.firstCursorPosition().position();
            if (!headerText.empty() && headerText.back().first == first) continue;
            headerText.emplace_back(first, cell.lastCursorPosition().position());
            if (s.raised.isValid()) {
                QTextTableCellFormat cellFormat = cell.format().toTableCellFormat();
                cellFormat.setBackground(s.raised);
                cell.setFormat(cellFormat);
            }
        }
    }

    // Space and line height of the text blocks.
    const auto spaced = [&](qreal top, qreal bottom) {
        QTextBlockFormat format;
        if (s.readingLine > 0) format.setLineHeight(s.readingLine, QTextBlockFormat::FixedHeight);
        format.setTopMargin(top);
        format.setBottomMargin(bottom);
        return format;
    };

    std::vector<std::pair<int, QTextBlockFormat>> blockEdits;
    std::vector<Span> headings[3];
    std::vector<Span> inlineCode;
    std::vector<Span> blockCode;
    std::vector<Marker> markers;
    QColor quoteFill;
    std::size_t tableIndex = 0;
    bool previousCode = false;

    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const int position = block.position();
        const int textEnd = position + block.length() - 1;
        while (tableIndex < tableRanges.size() && position > tableRanges[tableIndex].second) ++tableIndex;
        const bool inTable = tableIndex < tableRanges.size() && position >= tableRanges[tableIndex].first;
        const QTextBlockFormat blockFormat = block.blockFormat();
        const QTextBlock next = block.next();
        const bool code = isCodeBlock(blockFormat);
        const bool nextCode = next.isValid() && isCodeBlock(next.blockFormat());
        const int level = blockFormat.headingLevel();

        if (code) {
            if (!inTable) {
                QTextBlockFormat format;
                if (s.raised.isValid()) format.setBackground(s.raised);
                format.setNonBreakableLines(false);
                format.setLeftMargin(s.gapTight);
                format.setRightMargin(s.gapTight);
                format.setTopMargin(previousCode ? 0 : s.gapTight);
                format.setBottomMargin(nextCode ? 0 : s.gapWide);
                if (look.codeLine > 0) format.setLineHeight(look.codeLine, QTextBlockFormat::FixedHeight);
                blockEdits.emplace_back(position, format);
            }
            if (textEnd > position) blockCode.emplace_back(position, textEnd);
        } else if (level > 0) {
            if (!inTable) {
                QTextBlockFormat format;
                const qreal top = level == 1 ? (position == 0 ? 0 : s.sectionGap)
                                : level == 2 ? s.sectionGap + s.gapWide
                                : level == 3 ? s.sectionGap
                                             : s.gapWide;
                format.setTopMargin(top);
                format.setBottomMargin(level == 1 ? s.gapWide : s.gapTight);
                blockEdits.emplace_back(position, format);
            }
            if (textEnd > position) headings[std::min(level, 3) - 1].emplace_back(position, textEnd);
        } else if (!inTable && isQuote(blockFormat)) {
            const QTextBlock before = block.previous();
            const bool first = !before.isValid() || !isQuote(before.blockFormat());
            const bool last = !next.isValid() || !isQuote(next.blockFormat());
            if (first) {
                quoteFill = s.raised;
                const QString text = block.text();
                const QRegularExpressionMatch match = calloutMarker().match(text);
                if (match.hasMatch()) {
                    const QString word = match.captured(1).toUpper();
                    const QColor tone = markerColor(word, s);
                    quoteFill = tone;
                    if (quoteFill.isValid()) quoteFill.setAlpha(kCalloutAlpha);
                    Marker marker;
                    marker.position = position;
                    marker.length = static_cast<int>(match.capturedLength(0));
                    marker.title = markerTitle(word);
                    marker.color = tone;
                    marker.more = text.size() > marker.length;
                    markers.push_back(marker);
                }
            }
            QTextBlockFormat format = spaced(first ? s.gapTight : 0, last ? s.gapWide : 0);
            if (quoteFill.isValid()) format.setBackground(quoteFill);
            format.setLeftMargin(s.gapTight);
            format.setRightMargin(s.gapTight);
            format.setIndent(0);
            blockEdits.emplace_back(position, format);
        } else if (!inTable) {
            if (blockFormat.objectIndex() >= 0) {
                const bool lastItem = !next.isValid() || next.blockFormat().objectIndex() < 0;
                blockEdits.emplace_back(position, spaced(0, lastItem ? s.gapWide : s.unit));
            } else {
                blockEdits.emplace_back(position, spaced(0, s.gapWide));
            }
        }
        previousCode = code;

        if (code) continue;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid() || !fragment.charFormat().fontFixedPitch()) continue;
            const int start = fragment.position();
            const int end = start + fragment.length();
            if (!inlineCode.empty() && inlineCode.back().second == start) inlineCode.back().second = end;
            else inlineCode.emplace_back(start, end);
        }
    }

    for (const auto& [position, format] : blockEdits) {
        cursor.setPosition(position);
        cursor.mergeBlockFormat(format);
    }

    const auto apply = [&](const std::vector<Span>& spans, const QTextCharFormat& format) {
        for (const auto& [start, end] : spans) {
            cursor.setPosition(start);
            cursor.setPosition(end, QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(format);
        }
    };

    // The third heading level and below keep the reading size and take the label weight.
    QFont lead = s.reading;
    lead.setWeight(static_cast<QFont::Weight>(s.label.weight()));
    QTextCharFormat headingFormat[3] = {fontFormat(s.title), fontFormat(s.heading), fontFormat(lead)};
    for (QTextCharFormat& format : headingFormat) {
        format.setProperty(QTextFormat::FontSizeAdjustment, 0);
        if (s.text.isValid()) format.setForeground(s.text);
    }
    for (int i = 0; i < 3; ++i) apply(headings[i], headingFormat[i]);

    QTextCharFormat headerFormat;
    headerFormat.setFontWeight(s.label.weight());
    apply(headerText, headerFormat);

    QTextCharFormat blockMono = fontFormat(s.mono);
    blockMono.setFontFixedPitch(true);
    QTextCharFormat inlineMono = blockMono;
    if (s.raised.isValid()) inlineMono.setBackground(s.raised);
    apply(inlineCode, inlineMono);
    apply(blockCode, blockMono);

    // Callout markers change the length of the text, so they go last and from the end of the page back.
    for (auto it = markers.rbegin(); it != markers.rend(); ++it) {
        QTextCharFormat titleFormat = headingFormat[2];
        if (it->color.isValid()) titleFormat.setForeground(it->color);
        cursor.setPosition(it->position);
        cursor.setPosition(it->position + it->length, QTextCursor::KeepAnchor);
        cursor.insertText(it->title, titleFormat);
        if (it->more) cursor.insertText(QString(QChar(QChar::LineSeparator)), QTextCharFormat());
    }
    cursor.endEditBlock();
}

}

// The look of pages for a style.
HelpPageLook helpPageLook(const GuideStyle& style)
{
    HelpPageLook look;
    look.style = style;
    look.style.searchIcon = QIcon();
    look.margin = style.pagePadding;
    look.codeLine = static_cast<int>(std::ceil(QFontMetricsF(style.mono).lineSpacing())) + style.unit;
    return look;
}

// Builds the document of a Markdown page.
std::unique_ptr<QTextDocument> renderHelpMarkdown(const QString& markdown, const HelpPageLook& look)
{
    auto document = emptyDocument(look.style.reading, look.margin);
    document->setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub |
                                                                    QTextDocument::MarkdownNoHTML));
    styleDocument(document.get(), look);
    return document;
}

// Builds the document of a plain text.
std::unique_ptr<QTextDocument> renderHelpPlainText(const QString& text, const HelpPageLook& look)
{
    auto document = emptyDocument(look.style.mono, look.margin);
    document->setPlainText(text);
    QTextCharFormat format = fontFormat(look.style.mono);
    format.setFontFixedPitch(true);
    QTextCursor cursor(document.get());
    cursor.select(QTextCursor::Document);
    cursor.mergeCharFormat(format);
    return document;
}

// Reads a page and builds its document, or a document with the reason it could not be read.
RenderedHelpPage renderHelpPage(const std::filesystem::path& docs, const std::string& id, const HelpPageLook& look)
{
    RenderedHelpPage out;
    const plynth::HelpPageRead read = plynth::readHelpPage(docs, id);
    if (!read.status.ok()) {
        out.document = emptyDocument(look.style.reading, look.margin);
        out.document->setPlainText(QString::fromStdString(read.status.message));
        return out;
    }
    out.document = renderHelpMarkdown(
        QString::fromUtf8(read.markdown.data(), static_cast<qsizetype>(read.markdown.size())), look);
    out.headings = read.headings;
    out.ok = true;
    return out;
}

}
