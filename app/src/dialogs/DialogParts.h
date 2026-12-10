#pragma once

#include "theme/Theme.h"
#include "widgets/DialogFrame.h"
#include "widgets/InspectorSection.h"

#include <QAbstractScrollArea>
#include <QDialog>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QString>

namespace plynth::app::parts {

// A plain text label in a text role. It wraps, so a long sentence never makes its dialog wider.
inline QLabel* text(const QString& words, TextRole role, QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(words);
    label->setWordWrap(true);
    Theme::instance().setText(label, role);
    return label;
}

// The same label in the muted colour, for secondary lines.
inline QLabel* hint(const QString& words, TextRole role, QWidget* parent)
{
    QLabel* label = text(words, role, parent);
    Theme::setRole(label, Role::Hint);
    return label;
}

// A button in a style role with its tooltip. Enter never presses it by accident.
inline QPushButton* button(const QString& words, Role role, const QString& tip, QWidget* parent)
{
    auto* made = new QPushButton(words, parent);
    Theme::setRole(made, role);
    made->setToolTip(tip);
    made->setAutoDefault(false);
    return made;
}

// Gives a dialog the height its content needs at the width it has, and keeps that width as its smallest.
inline void fitHeight(QDialog* dialog)
{
    int height = dialog->sizeHint().height();
    if (QLayout* layout = dialog->layout(); layout != nullptr && layout->hasHeightForWidth())
        height = layout->totalHeightForWidth(dialog->width());
    dialog->setMinimumWidth(dialog->width());
    dialog->resize(dialog->width(), height);
}

// Keeps a free line under a field of a section for its message, so nothing moves when the message shows. Call it
// right after the field's row is added and before the next row: the message takes the grid row under the field.
inline void reserveError(DialogFrame* frame, InspectorSection* section, QWidget* field)
{
    frame->setFieldError(field, QStringLiteral(" "));
    frame->setFieldError(field, QString());
    auto* skip = new QWidget(section);
    skip->hide();
    section->addWide(skip);
}

// Lets the dialog's own background show through a scrolling list instead of a filled box.
inline void clearBackground(QAbstractScrollArea* area, QWidget* body)
{
    area->viewport()->setAutoFillBackground(false);
    if (body != nullptr)
        body->setAutoFillBackground(false);
}

}
