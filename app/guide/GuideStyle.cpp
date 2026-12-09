#include "GuideStyle.h"

#include <QStyle>
#include <QWidget>

namespace plynth::guide {

// Names a style role on a widget and has the style sheet look at it again.
void setGuideRole(QWidget* widget, const char* role)
{
    if (!widget) return;
    widget->setProperty("plynthRole", QString::fromLatin1(role));
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

// Sets the font of a widget and the text role the style sheet knows it by.
void setGuideText(QWidget* widget, const QFont& font, const char* textRole)
{
    if (!widget) return;
    widget->setFont(font);
    if (!textRole) return;
    widget->setProperty("plynthText", QString::fromLatin1(textRole));
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

// Builds the style sheet of the quiet rows and the page views from the style.
QString guideRowsStyleSheet(const GuideStyle& s)
{
    return QStringLiteral(
               "QListWidget#guideRows { background: transparent; border: 1px solid transparent; border-radius: %1px; outline: 0px; }"
               "QListWidget#guideRows:focus { border: 1px solid %2; }"
               "QListWidget#guideRows::item { color: %3; padding: 0px %4px; border-radius: %1px; }"
               "QListWidget#guideRows::item:hover { background: %5; }"
               "QListWidget#guideRows::item:selected { background: %6; color: %7; }"
               "QTextBrowser#helpPage, QTextBrowser#guideNotices { background: %8; border: 1px solid transparent; }"
               "QTextBrowser#helpPage:focus, QTextBrowser#guideNotices:focus { border: 1px solid %2; }")
        .arg(QString::number(s.radiusControl), s.focus.name(), s.text.name(), QString::number(s.gapTight),
             s.hover.name(), s.raised.name(), s.accent.name())
        .arg(s.canvas.name());
}

}
