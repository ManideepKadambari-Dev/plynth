#include "window/CrashNotice.h"

#include <plynth/core/CrashReport.h>

#include <QDesktopServices>
#include <QDir>
#include <QMessageBox>
#include <QPushButton>
#include <QString>
#include <QUrl>
#include <QtGlobal>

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

}

// Installs the message handler that feeds the crash file.
void keepLogForCrashes()
{
    previousHandler = qInstallMessageHandler(keepMessage);
}

// Shows one message for every crash not told yet, then marks them told.
void showCrashNotice(QWidget* parent)
{
    const std::vector<CrashRecord> crashes = unseenCrashes("app");
    if (crashes.empty())
        return;
    const CrashRecord& newest = crashes.front();
    const std::filesystem::path file = !newest.text.empty() ? newest.text : newest.dump;
    QString text = crashes.size() == 1
                       ? QObject::tr("Plynth closed unexpectedly on %1.").arg(QString::fromStdString(newest.when))
                       : QObject::tr("Plynth closed unexpectedly %1 times, last on %2.")
                             .arg(static_cast<qlonglong>(crashes.size()))
                             .arg(QString::fromStdString(newest.when));
    text += QStringLiteral("\n\n") + QObject::tr("The crash file is %1.").arg(shownPath(file));
    text += QStringLiteral("\n\n") +
            QObject::tr("Nothing was sent anywhere. To report the problem, open a new issue on the Plynth issue "
                        "page and attach the crash files.");

    QMessageBox box(parent);
    box.setIcon(QMessageBox::NoIcon);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(QObject::tr("Plynth closed unexpectedly"));
    box.setText(text);
    QPushButton* openFolder = box.addButton(QObject::tr("Open crash folder"), QMessageBox::ActionRole);
    openFolder->setToolTip(QObject::tr("Show the folder with the crash files"));
    QPushButton* report = box.addButton(QObject::tr("Report the problem"), QMessageBox::ActionRole);
    report->setToolTip(QObject::tr("Open the Plynth issue page in the browser. Nothing is sent by Plynth."));
    QPushButton* close = box.addButton(QMessageBox::Ok);
    close->setToolTip(QObject::tr("Close this message"));
    box.setDefaultButton(close);
    box.exec();

    if (box.clickedButton() == openFolder)
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(crashFolder().wstring())));
    else if (box.clickedButton() == report)
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(kIssuePage)));
    for (const CrashRecord& crash : crashes)
        markCrashSeen(crash);
}

}
