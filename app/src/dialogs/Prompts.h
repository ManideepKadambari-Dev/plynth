#pragma once

#include "dialogs/DialogParts.h"
#include "widgets/DialogFrame.h"
#include "widgets/InspectorSection.h"

#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>

namespace plynth::app::parts {

// What askName shows: the dialog's title and help line, the group and label of the name field, the text it starts
// with and the main button. A note label adds a second, optional field under the name.
struct NamePrompt {
    QString title;
    QString help;
    QString group;
    QString label;
    QString start;
    QString action;
    QString actionTip;
    QString noteLabel;
};

// Asks for a name in the one dialog layout. The main button stays off while the name is empty. False when the
// user cancelled. The name comes back without spaces at either end, and so does the note when one was asked.
inline bool askName(QWidget* parent, const NamePrompt& prompt, QString* name, QString* note = nullptr)
{
    DialogFrame dialog(prompt.title, prompt.help, parent);
    dialog.setModal(true);
    auto* section = new InspectorSection(prompt.group, &dialog);
    auto* field = new QLineEdit(prompt.start, &dialog);
    field->setToolTip(prompt.label);
    section->addRow(prompt.label, field);
    QLineEdit* noteField = nullptr;
    if (note != nullptr && !prompt.noteLabel.isEmpty()) {
        noteField = new QLineEdit(&dialog);
        noteField->setToolTip(prompt.noteLabel);
        section->addRow(prompt.noteLabel, noteField);
    }
    dialog.content()->addWidget(section);
    dialog.content()->addStretch(1);
    dialog.setCancel();
    QPushButton* go = dialog.setMainAction(prompt.action);
    go->setToolTip(prompt.actionTip);
    go->setEnabled(!field->text().trimmed().isEmpty());
    QObject::connect(field, &QLineEdit::textChanged, go,
                     [go](const QString& typed) { go->setEnabled(!typed.trimmed().isEmpty()); });
    fitHeight(&dialog);
    field->selectAll();
    field->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return false;
    *name = field->text().trimmed();
    if (noteField != nullptr)
        *note = noteField->text().trimmed();
    return !name->isEmpty();
}

// Asks once before something is removed or replaced, naming what goes. The destructive button sits bottom left
// and the keeping one bottom right, where the focus starts. True when the user chose the destructive button.
inline bool confirmDanger(QWidget* parent, const QString& title, const QString& question, const QString& action,
                          const QString& actionTip, const QString& keep = {})
{
    DialogFrame dialog(title, question, parent);
    dialog.setModal(true);
    dialog.content()->addStretch(1);
    QPushButton* go = dialog.setDangerAction(action);
    go->setToolTip(actionTip);
    QObject::connect(go, &QPushButton::clicked, &dialog, &QDialog::accept);
    QPushButton* cancel = dialog.setCancel(keep);
    cancel->setToolTip(QObject::tr("Leave everything as it is (Esc)"));
    fitHeight(&dialog);
    cancel->setFocus();
    return dialog.exec() == QDialog::Accepted;
}

// Asks a plain yes or no question with the main button for yes. True when the user chose it.
inline bool confirmAction(QWidget* parent, const QString& title, const QString& question, const QString& action,
                          const QString& actionTip)
{
    DialogFrame dialog(title, question, parent);
    dialog.setModal(true);
    dialog.content()->addStretch(1);
    dialog.setCancel()->setToolTip(QObject::tr("Leave everything as it is (Esc)"));
    dialog.setMainAction(action)->setToolTip(actionTip);
    fitHeight(&dialog);
    return dialog.exec() == QDialog::Accepted;
}

}
