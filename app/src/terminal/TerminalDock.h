#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

class QLabel;

namespace plynth::terminal {
class TerminalSession;
class TerminalView;
}

namespace plynth::app {

// The built-in terminal of the window: the page the bottom panel shows on its Terminal tab, with the shell
// session behind it. Hiding the page keeps the shell running. Ending the project ends it.
class TerminalDock : public QObject {
    Q_OBJECT
public:
    // host owns the page until the bottom panel takes it. area is the widget that gets the keyboard back when
    // the terminal closes, usually the plan.
    TerminalDock(QWidget* host, QWidget* area, QObject* parent = nullptr);
    ~TerminalDock() override;

    // The page with the terminal on it. The bottom panel puts it on its Terminal tab.
    QWidget* page() const { return page_.data(); }
    // The widget that gets the keyboard back when the terminal closes.
    QWidget* area() const { return area_; }

    // True while the terminal page is on screen.
    bool isOpen() const;
    // Shows the terminal, starting the shell on first use, or hides it.
    void toggle();
    void open();
    void close();

    // The folder the next shell starts in. Empty means the Documents folder.
    void setWorkingFolder(const QString& folder);
    // True while something besides the shell is running in the terminal.
    bool hasRunningProgram() const;
    // Ends the shell and hides the terminal, so the next opening starts a fresh one.
    void shutdown();

    // For checks only: types text and Enter once the shell has printed its first output.
    void typeWhenReady(const QString& text);
    bool startFailed() const { return startFailed_; }
    // True once the typed text had time to show its result: output quiet for 1.5 s, or 15 s passed.
    bool pictureReady() const;

signals:
    void openChanged(bool open);
    // The terminal wants to be seen or hidden. The bottom panel answers by showing or closing its Terminal tab.
    void showRequested();
    void hideRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void ensureCreated();
    bool startShell();
    void onPageShown();
    void onFinished();

    QWidget* area_;
    QPointer<QWidget> page_;
    plynth::terminal::TerminalSession* session_ = nullptr;
    plynth::terminal::TerminalView* view_ = nullptr;
    QLabel* endedLabel_ = nullptr;
    QString folder_;
    bool started_ = false;
    bool startFailed_ = false;
    bool startQueued_ = false;

    QString pendingText_;
    bool typed_ = false;
    bool outputSinceTyped_ = false;
    bool waitingFirstOutput_ = false;
    QElapsedTimer sinceOutput_;
    QTimer typeTimer_;
    QElapsedTimer sinceStart_;
};

}
