#pragma once

#include <QString>
#include <QWidget>

#include <functional>

class QPlainTextEdit;
class QPushButton;
class QStackedWidget;

namespace plynth::app {

class ElideLabel;
class ProgressLine;

// The Build log tab: the text of the last build's log file in the mono font, the lines of a running build as
// they come, and a foot line with the file, the progress of the running build, Copy and Open file.
class BuildLogView : public QWidget {
    Q_OBJECT

public:
    explicit BuildLogView(QWidget* parent = nullptr);

    // Shows the text of a log file. A file that cannot be read leaves the lines that are there, unless it is
    // another file than before.
    void setLogFile(const QString& file);
    // Adds one line at the end, as a running build sends them.
    void appendLine(const QString& line);
    // Empties the log, as a new build starts.
    void clear();
    // Shows the running build in the foot line: its step in words, step N of M, the percent and the time.
    void showProgress(const QString& step, int index, int count, int percent);
    // Shows Cancel in the progress line; an empty function hides it.
    void setCancel(std::function<void()> cancel);
    // Puts the file name back in the foot line when the build is over.
    void endProgress();

signals:
    // The Build button of the empty page was pressed.
    void buildRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void copyAll();
    void openFile();
    void updateState();
    void showNote(const QString& note, bool problem);

    QStackedWidget* pages_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QStackedWidget* foot_ = nullptr;
    ElideLabel* path_ = nullptr;
    ProgressLine* progress_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* open_ = nullptr;
    QString file_;
    bool building_ = false;
    bool noted_ = false;
};

}
