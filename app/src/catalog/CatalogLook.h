#pragma once

#include "theme/ElideLabel.h"
#include "theme/Theme.h"
#include "widgets/DialogFrame.h"

#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariant>

namespace plynth::app {

// Small pieces the catalog windows, the pickers and the import screens share, so they look and behave alike.

// A plain text label in a text role.
inline QLabel* textLabel(const QString& text, TextRole role, QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    Theme::instance().setText(label, role);
    return label;
}

// A plain text label in a text role and the quiet colour.
inline QLabel* quietLabel(const QString& text, TextRole role, QWidget* parent)
{
    QLabel* label = textLabel(text, role, parent);
    Theme::setRole(label, Role::Hint);
    return label;
}

// A one line quiet label in a text role that cuts a long text short. Put the whole text in its tooltip.
inline ElideLabel* quietElided(TextRole role, QWidget* parent)
{
    auto* label = new ElideLabel(parent);
    Theme::instance().setText(label, role);
    Theme::setRole(label, Role::Hint);
    return label;
}

// Takes the style role off a widget again, so it looks as it did before it was given one.
inline void clearRole(QWidget* widget)
{
    if (widget == nullptr)
        return;
    widget->setProperty("plynthRole", QVariant());
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

// Shows a picture label as a framed tile. With words instead of a picture, the words take the tone: quiet while
// a render runs, red when it failed.
inline void showPictureState(QLabel* picture, const QString& words, Tone tone)
{
    if (picture == nullptr)
        return;
    Theme::setRole(picture, Role::Card);
    Theme::instance().setText(picture, words.isEmpty() ? TextRole::Body : TextRole::Label);
    Theme::setTone(picture, tone);
    if (!words.isEmpty()) {
        picture->setPixmap(QPixmap());
        picture->setText(words);
    }
}

// Lets a scrolling pane show the surface of the window behind it and keeps Tab off the pane itself.
inline void plainPane(QScrollArea* pane)
{
    pane->setFrameShape(QFrame::NoFrame);
    pane->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pane->setFocusPolicy(Qt::NoFocus);
    pane->viewport()->setAutoFillBackground(false);
}

// Asks once before something is deleted for good, naming what goes. The destructive button sits bottom left
// and Cancel bottom right with the keyboard on it, so Esc and Space both keep the thing. True when the user
// chose to delete.
inline bool confirmDelete(QWidget* parent, const QString& title, const QString& question, const QString& deleteText,
                          const QString& deleteTip, const QString& keepTip)
{
    DialogFrame dialog(title, question, parent);
    dialog.setModal(true);
    QPushButton* keep = dialog.setCancel();
    keep->setToolTip(keepTip);
    QPushButton* go = dialog.setDangerAction(deleteText);
    go->setToolTip(deleteTip);
    QObject::connect(go, &QPushButton::clicked, &dialog, &QDialog::accept);
    keep->setFocus();
    return dialog.exec() == QDialog::Accepted;
}

// Asks for one short text, such as a name, in the one dialog layout. The main action works only while the field
// holds something. Gives the trimmed text, or nothing when the dialog was cancelled.
inline QString askText(QWidget* parent, const QString& title, const QString& help, const QString& actionText,
                       const QString& initial, const QString& fieldTip)
{
    DialogFrame dialog(title, help, parent);
    dialog.setModal(true);
    auto* field = new QLineEdit(initial, &dialog);
    field->setToolTip(fieldTip);
    dialog.content()->addWidget(field);
    dialog.content()->addStretch(1);
    QPushButton* go = dialog.setMainAction(actionText);
    dialog.setCancel();
    go->setEnabled(!initial.trimmed().isEmpty());
    QObject::connect(field, &QLineEdit::textChanged, go, [go](const QString& text) { go->setEnabled(!text.trimmed().isEmpty()); });
    field->selectAll();
    field->setFocus();
    return dialog.exec() == QDialog::Accepted ? field->text().trimmed() : QString();
}

// The look of one column of a picker that floats over the window: no fill of its own, a hairline at its right
// and a little room above and below. It is a style sheet made only from theme values, because no style role
// gives a list that shows the surface behind it.
inline QString pickerColumnSheet()
{
    const Theme& t = Theme::instance();
    return QStringLiteral("QListWidget { background: transparent; border: none; border-right: 1px solid %1; "
                          "border-radius: 0px; padding: %2px 0px; outline: none; }")
        .arg(t.divider().name())
        .arg(t.unit());
}

// Paints the body of a picker that floats over the window: the overlay surface with a hairline round it.
inline void paintPickerBody(QWidget* picker)
{
    const Theme& t = Theme::instance();
    QPainter p(picker);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(t.surface(Elevation::Overlay));
    p.setPen(QPen(t.divider(), 1));
    p.drawRoundedRect(QRectF(picker->rect()).adjusted(0.5, 0.5, -0.5, -0.5), t.radiusCard(), t.radiusCard());
}

// The fill behind a picker row the pointer is on, or that lies on the open path.
inline QColor pickerRowFill(bool underPointer)
{
    const Theme& t = Theme::instance();
    return underPointer ? t.hover() : t.selection();
}

// Paints the back of one tile of a catalog grid: a soft fill under the pointer and the selection fill when it
// is the chosen one.
inline void paintTileBack(QPainter* p, const QRect& cell, bool selected, bool hovered)
{
    const Theme& t = Theme::instance();
    if (!selected && !hovered)
        return;
    p->setPen(Qt::NoPen);
    p->setBrush(selected ? t.selection() : t.hover());
    p->drawRoundedRect(QRectF(cell).adjusted(1, 1, -1, -1), t.radiusControl(), t.radiusControl());
}

}
