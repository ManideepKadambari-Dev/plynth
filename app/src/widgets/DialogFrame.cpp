#include "DialogFrame.h"

#include "theme/Theme.h"

#include <QBoxLayout>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>

namespace plynth::app {

// Builds the title, the help line, the empty content and the button row.
DialogFrame::DialogFrame(const QString& title, const QString& help, QWidget* parent, bool wide) : QDialog(parent)
{
    const Theme& t = Theme::instance();
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(t.sectionGap(), t.sectionGap(), t.sectionGap(), t.sectionGap());
    layout->setSpacing(t.gap());

    title_ = new QLabel(title, this);
    title_->setTextFormat(Qt::PlainText);
    t.setText(title_, TextRole::Title);
    layout->addWidget(title_);

    help_ = new QLabel(help, this);
    help_->setTextFormat(Qt::PlainText);
    help_->setWordWrap(true);
    t.setText(help_, TextRole::Body);
    Theme::setRole(help_, Role::Hint);
    help_->setVisible(!help.isEmpty());
    layout->addWidget(help_);

    content_ = new QVBoxLayout;
    content_->setSpacing(t.gap());
    layout->addSpacing(t.unit());
    layout->addLayout(content_, 1);

    auto* row = new QHBoxLayout;
    row->setSpacing(t.gapTight());
    left_ = new QHBoxLayout;
    right_ = new QHBoxLayout;
    left_->setSpacing(t.gapTight());
    right_->setSpacing(t.gapTight());
    row->addLayout(left_);
    row->addStretch(1);
    row->addLayout(right_);
    layout->addSpacing(t.gapTight());
    layout->addLayout(row);

    resize(wide ? t.dialogWideWidth() : t.dialogWidth(), sizeHint().height());
}

// The layout the caller fills.
QVBoxLayout* DialogFrame::content()
{
    return content_;
}

// Sets the help line and shows it only when it has text.
void DialogFrame::setHelp(const QString& help)
{
    help_->setText(help);
    help_->setVisible(!help.isEmpty());
}

// Makes or renames the main action; it is the default button, so Enter runs it.
QPushButton* DialogFrame::setMainAction(const QString& text)
{
    if (!main_) {
        main_ = new QPushButton(this);
        Theme::setRole(main_, Role::Primary);
        main_->setDefault(true);
        main_->setAutoDefault(true);
        right_->addWidget(main_);
        connect(main_, &QPushButton::clicked, this, &QDialog::accept);
    }
    main_->setText(text);
    updateMainAction();
    return main_;
}

// Makes or renames Cancel, which closes the dialog like Esc.
QPushButton* DialogFrame::setCancel(const QString& text)
{
    if (!cancel_) {
        cancel_ = new QPushButton(this);
        Theme::setRole(cancel_, Role::Secondary);
        cancel_->setAutoDefault(false);
        right_->insertWidget(secondary_ ? 1 : 0, cancel_);
        connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    }
    cancel_->setText(text.isEmpty() ? tr("Cancel") : text);
    return cancel_;
}

// Makes or renames the third button, which stays left of Cancel and the main action.
QPushButton* DialogFrame::setSecondaryAction(const QString& text)
{
    if (!secondary_) {
        secondary_ = new QPushButton(this);
        Theme::setRole(secondary_, Role::Secondary);
        secondary_->setAutoDefault(false);
        right_->insertWidget(0, secondary_);
    }
    secondary_->setText(text);
    return secondary_;
}

// Makes or renames the destructive action at the bottom left.
QPushButton* DialogFrame::setDangerAction(const QString& text)
{
    if (!danger_) {
        danger_ = new QPushButton(this);
        Theme::setRole(danger_, Role::Danger);
        danger_->setAutoDefault(false);
        left_->addWidget(danger_);
    }
    danger_->setText(text);
    return danger_;
}

// Puts the message line under the field the first time, then only changes its text, so nothing moves later.
void DialogFrame::setFieldError(QWidget* field, const QString& message)
{
    if (!field)
        return;
    QPointer<QLabel> label = errors_.value(field);
    if (!label && !message.isEmpty()) {
        const Theme& t = Theme::instance();
        label = new QLabel(field->parentWidget() ? field->parentWidget() : this);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        t.setText(label, TextRole::Small);
        Theme::setTone(label, Tone::Danger);
        QSizePolicy policy = label->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        label->setSizePolicy(policy);
        bool placed = false;
        if (QWidget* holder = field->parentWidget(); holder && holder->layout()) {
            QLayout* layout = holder->layout();
            const int index = layout->indexOf(field);
            if (auto* box = qobject_cast<QBoxLayout*>(layout); box && index >= 0) {
                box->insertWidget(index + 1, label);
                placed = true;
            } else if (auto* grid = qobject_cast<QGridLayout*>(layout); grid && index >= 0) {
                int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
                grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
                if (!grid->itemAtPosition(row + rowSpan, column)) {
                    grid->addWidget(label, row + rowSpan, column, 1, columnSpan);
                    placed = true;
                }
            } else if (auto* form = qobject_cast<QFormLayout*>(layout); form && index >= 0) {
                int row = 0;
                QFormLayout::ItemRole role = QFormLayout::FieldRole;
                form->getWidgetPosition(field, &row, &role);
                form->insertRow(row + 1, QString(), label);
                placed = true;
            }
        }
        if (!placed) {
            label->setParent(this);
            content_->addWidget(label);
        }
        errors_.insert(field, label);
    }
    if (label) {
        label->setText(message);
        label->setVisible(!message.isEmpty());
    }
    updateMainAction();
}

// True while any field shows an error.
bool DialogFrame::hasFieldErrors() const
{
    for (const QPointer<QLabel>& label : errors_)
        if (label && !label->text().isEmpty())
            return true;
    return false;
}

// The main action works only while no field has an error.
void DialogFrame::updateMainAction()
{
    if (main_)
        main_->setEnabled(!hasFieldErrors());
}

}
