#include "NewProjectDialog.h"

#include "dialogs/DialogParts.h"
#include "theme/ElideLabel.h"
#include "theme/Theme.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/NewProject.h>

#include <QByteArray>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <QWidget>

#include <cstddef>
#include <filesystem>
#include <string_view>

namespace plynth::app {

namespace {

// Turns a Qt path into a standard path without losing non English letters.
std::filesystem::path toPath(const QString& text)
{
    return std::filesystem::path(text.toStdWString());
}

}

// Builds the dialog with the name, the location with Browse, the folder it makes and the buttons.
NewProjectDialog::NewProjectDialog(const QString& location, const QString& suggestedName, QWidget* parent)
    : DialogFrame(tr("New project"), tr("A project is a folder. Plynth makes it inside the location you choose."), parent)
{
    const Theme& t = Theme::instance();
    setModal(true);

    auto* section = new InspectorSection(tr("Name and location"), this);
    name_ = new QLineEdit(suggestedName, this);
    name_->setToolTip(tr("The name of the project. It is also the name of its folder"));
    section->addRow(tr("Name"), name_);

    auto* place = new QWidget(this);
    auto* placeRow = new QHBoxLayout(place);
    placeRow->setContentsMargins(0, 0, 0, 0);
    placeRow->setSpacing(t.gapTight());
    location_ = new QLineEdit(QDir::toNativeSeparators(location), place);
    location_->setFont(t.font(TextRole::Mono));
    location_->setToolTip(tr("The folder the project folder is made in"));
    placeRow->addWidget(location_, 1);
    QPushButton* browse =
        parts::button(tr("Browse..."), Role::Secondary, tr("Choose the folder the project folder is made in"), place);
    connect(browse, &QPushButton::clicked, this, &NewProjectDialog::browse);
    placeRow->addWidget(browse);
    section->addRow(tr("Location"), place);

    target_ = new ElideLabel(this);
    t.setText(target_, TextRole::Mono);
    target_->setMinimumHeight(t.textStyle(TextRole::Mono).lineHeight);
    target_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    section->addRow(tr("Folder"), target_);
    content()->addWidget(section);
    content()->addStretch(1);

    // The line for core's sentence is made now, so nothing moves when it shows.
    setFieldError(target_, QStringLiteral(" "));
    setFieldError(target_, QString());

    setCancel()->setToolTip(tr("Close without making a project (Esc)"));
    create_ = setMainAction(tr("Create"));
    create_->setToolTip(tr("Make the project folder, save the new project in it and open it (Enter)"));
    disconnect(create_, &QPushButton::clicked, this, &QDialog::accept);
    connect(create_, &QPushButton::clicked, this, [this]() {
        validate();
        if (create_->isEnabled())
            accept();
    });

    connect(name_, &QLineEdit::textChanged, this, &NewProjectDialog::validate);
    connect(location_, &QLineEdit::textChanged, this, &NewProjectDialog::validate);
    validate();
    parts::fitHeight(this);
    name_->selectAll();
    name_->setFocus();
}

// The name as typed, without spaces at either end.
QString NewProjectDialog::name() const
{
    return name_->text().trimmed();
}

// The location with the name added.
QString NewProjectDialog::folder() const
{
    return QDir::toNativeSeparators(QDir::cleanPath(QDir(location_->text().trimmed()).filePath(name())));
}

// Fills both fields, for checks of the dialog without a person.
void NewProjectDialog::setFields(const QString& name, const QString& location)
{
    name_->setText(name);
    if (!location.isEmpty())
        location_->setText(QDir::toNativeSeparators(location));
}

// Asks for the location folder.
void NewProjectDialog::browse()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Choose the location"), location_->text().trimmed());
    if (!folder.isEmpty())
        location_->setText(QDir::toNativeSeparators(folder));
}

// Asks core whether the folder can hold a new project, shows the folder Create would make or, under it, core's
// sentence that says why it cannot, and turns Create on or off.
void NewProjectDialog::validate()
{
    const QByteArray typed = name().toUtf8();
    const std::string_view typedName(typed.constData(), static_cast<std::size_t>(typed.size()));
    const plynth::Status status = plynth::checkNewProjectFolder(toPath(location_->text().trimmed()), typedName);
    const QString why =
        status.ok() ? QString() : QString::fromUtf8(status.message.data(), static_cast<qsizetype>(status.message.size()));
    const bool ready = why.isEmpty();
    target_->setText(ready ? folder() : QString());
    target_->setToolTip(ready ? tr("Create makes this folder and saves the project in it: %1").arg(folder())
                              : tr("Why the project cannot be made yet"));
    setFieldError(target_, why);
}

// Tries base, then base with 2, 3 and so on after it, until no folder of that name is in location.
QString NewProjectDialog::freeName(const QString& location, const QString& base)
{
    const QDir dir(location);
    if (location.isEmpty() || !QFileInfo::exists(dir.filePath(base)))
        return base;
    for (int number = 2; number < 1000; ++number) {
        const QString name = QStringLiteral("%1 %2").arg(base).arg(number);
        if (!QFileInfo::exists(dir.filePath(name)))
            return name;
    }
    return base;
}

}
