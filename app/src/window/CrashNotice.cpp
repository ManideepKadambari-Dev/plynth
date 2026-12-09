#include "window/CrashNotice.h"

#include "dialogs/DialogParts.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/DialogFrame.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/CrashReport.h>

#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QString>
#include <QUrl>
#include <QVBoxLayout>
#include <QtGlobal>

#include <filesystem>
#include <vector>

namespace plynth::app {

namespace {

constexpr const char* kIssuePage = "https://github.com/ManideepKadambari-Dev/plynth/issues";

QtMessageHandler previousHandler = nullptr;

// Keeps one log message for the crash file and hands it to the handler that was there before.
void keepMessage(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    keepCrashLogLine(qFormatLogMessage(type, context, message).toStdString());
    if (previousHandler != nullptr)
        previousHandler(type, context, message);
}

// A path as the user reads it, with Windows slashes.
QString shownPath(const std::filesystem::path& path)
{
    return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

// Builds the notice in the one dialog layout: what happened, when, where the crash file is, and the two ways on
// from here, Open crash folder and Report the problem. Close is the main button.
DialogFrame* buildNotice(QWidget* parent, const std::vector<CrashRecord>& crashes)
{
    const Theme& t = Theme::instance();
    const CrashRecord& newest = crashes.front();
    const std::filesystem::path file = !newest.text.empty() ? newest.text : newest.dump;
    auto* dialog = new DialogFrame(QObject::tr("Plynth closed unexpectedly"),
                                   QObject::tr("Nothing was sent anywhere. To report the problem, open a new issue on "
                                               "the Plynth issue page and attach the crash files."),
                                   parent);

    auto* section = new InspectorSection(QObject::tr("What happened"), dialog);
    QLabel* what = parts::text(crashes.size() == 1 ? QObject::tr("Plynth stopped without being asked to.")
                                                   : QObject::tr("Plynth stopped without being asked to, %1 times.")
                                                         .arg(static_cast<qlonglong>(crashes.size())),
                               TextRole::Body, dialog);
    section->addRow(QObject::tr("Problem"), what);
    QLabel* when = parts::text(QString::fromStdString(newest.when), TextRole::Mono, dialog);
    when->setToolTip(QObject::tr("When Plynth last closed this way"));
    section->addRow(crashes.size() == 1 ? QObject::tr("When") : QObject::tr("Last time"), when);
    auto* where = new ElideLabel(shownPath(file), dialog);
    t.setText(where, TextRole::Mono);
    where->setToolTip(plainToolTip(QObject::tr("The crash file is %1").arg(shownPath(file))));
    section->addRow(QObject::tr("Crash file"), where);
    dialog->content()->addWidget(section);

    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, t.unit(), 0, 0);
    row->setSpacing(t.gapTight());
    QPushButton* openFolder = parts::button(QObject::tr("Open crash folder"), Role::Secondary,
                                            QObject::tr("Show the folder with the crash files"), dialog);
    QObject::connect(openFolder, &QPushButton::clicked, dialog, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(crashFolder().wstring())));
    });
    row->addWidget(openFolder);
    QPushButton* report =
        parts::button(QObject::tr("Report the problem"), Role::Secondary,
                      QObject::tr("Open the Plynth issue page in the browser. Nothing is sent by Plynth."), dialog);
    report->setIcon(icon("external"));
    QObject::connect(report, &QPushButton::clicked, dialog,
                     []() { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kIssuePage))); });
    row->addWidget(report);
    row->addStretch(1);
    dialog->content()->addLayout(row);
    dialog->content()->addStretch(1);

    dialog->setMainAction(QObject::tr("Close"))->setToolTip(QObject::tr("Close this notice (Enter)"));
    parts::fitHeight(dialog);
    return dialog;
}

}

// Installs the message handler that feeds the crash file.
void keepLogForCrashes()
{
    previousHandler = qInstallMessageHandler(keepMessage);
}

// Shows one notice for every crash not told yet, then marks them told.
void showCrashNotice(QWidget* parent)
{
    const std::vector<CrashRecord> crashes = unseenCrashes("app");
    if (crashes.empty())
        return;
    DialogFrame* dialog = buildNotice(parent, crashes);
    dialog->setModal(true);
    dialog->exec();
    delete dialog;
    for (const CrashRecord& crash : crashes)
        markCrashSeen(crash);
}

// For checks only: the notice for one made up crash, shown without waiting.
QDialog* showCrashNoticeForCheck(QWidget* parent)
{
    CrashRecord made;
    made.program = "app";
    made.when = "2026-12-08 14:05";
    made.text = crashFolder() / "plynth-app-20261208-140500.txt";
    made.dump = crashFolder() / "plynth-app-20261208-140500.dmp";
    DialogFrame* dialog = buildNotice(parent, {made});
    dialog->show();
    return dialog;
}

}
