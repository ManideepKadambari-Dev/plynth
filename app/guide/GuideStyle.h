#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>

class QWidget;

namespace plynth::guide {

// The colors, fonts, sizes and icons the guide widgets use. The app fills it from its theme file, so nothing
// here has a value of its own. A field left at its default is simply not applied.
struct GuideStyle {
    QColor ground;
    QColor canvas;
    QColor panel;
    QColor raised;
    QColor overlay;
    QColor hover;
    QColor divider;
    QColor line;
    QColor text;
    QColor muted;
    QColor accent;
    QColor onAccent;
    QColor focus;
    QColor selection;
    QColor success;
    QColor warning;
    QColor danger;
    QColor info;

    QFont display;
    QFont title;
    QFont heading;
    QFont body;
    // The font of the text of a page: the body font at the reading size.
    QFont reading;
    QFont label;
    QFont smallText;
    QFont caption;
    QFont mono;

    int unit = 0;
    int gapTight = 0;
    int gap = 0;
    int gapWide = 0;
    int sectionGap = 0;
    int pagePadding = 0;
    int panelPadding = 0;
    int controlHeight = 0;
    int rowHeight = 0;
    int radiusControl = 0;
    int radiusCard = 0;
    // The width of a column of text, and the height of one line of it.
    int measure = 0;
    int readingLine = 0;
    int listWidth = 0;

    QIcon searchIcon;
};

// Gives a widget a style role of the app theme ("primary", "ghost", "toolbar", "divider", "sectionHeader",
// "hint" and the others) by name and has the style sheet look at it again.
void setGuideRole(QWidget* widget, const char* role);

// Sets a font on a widget and, when a text role is named ("caption" or "small"), marks it for the muted color
// the app style sheet gives that role.
void setGuideText(QWidget* widget, const QFont& font, const char* textRole = nullptr);

// The one small style sheet the guide keeps: the quiet rows of the page list, the search results and the
// license list, and the page views. The app style sheet has no rule for these.
QString guideRowsStyleSheet(const GuideStyle& style);

}
