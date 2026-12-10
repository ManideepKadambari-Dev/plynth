#pragma once

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>

class QStackedWidget;
class QToolButton;

namespace plynth::app {

class BuildLogView;
class BuildPanel;
class SegmentedTabs;
class TerminalDock;

// The bottom panel under the plan: Terminal, Problems, Build log. It takes height from the plan, never covers it.
class BottomPanel : public QWidget {
    Q_OBJECT

public:
    enum class Tab { Terminal, Problems, BuildLog };

    BottomPanel(TerminalDock* terminal, BuildPanel* problems, QWidget* parent);

    // Shows the panel on a tab.
    void open(Tab tab);
    // Closes the panel when it is open on this tab, else opens it there and gives it the keyboard.
    void toggle(Tab tab);
    void close();
    bool isOpen() const { return open_; }
    Tab tab() const { return tab_; }
    // Shows the number of problems on the Problems tab, in the danger tone when one is an error.
    void setProblemCount(int count);
    // Shows the text of a log file on the Build log tab.
    void setLogFile(const QString& file);
    void appendLogLine(const QString& line);
    // Empties the Build log tab, as a new build starts.
    void clearLog();
    // Shows the running build at the foot of the Build log tab: the step in words, step N of M and the percent
    // (index and count are 1 based, 0 for not known; percent below 0 for not known). cancel stops the build.
    void showBuildProgress(const QString& step, int index, int count, int percent);
    void setBuildCancel(std::function<void()> cancel);
    void endBuildProgress();
    // The widget that gets the keyboard on Esc and when the panel closes, usually the plan.
    void setReturnFocus(QWidget* plan);
    // The name of a tab in the settings file ("terminal", "problems", "build_log") and the tab for a name.
    static QString tabKey(Tab tab);
    static Tab tabFromKey(const QString& key);

signals:
    void openChanged(bool open);
    void heightChanged(int height);
    void tabChanged(plynth::app::BottomPanel::Tab tab);
    // A Build button on an empty tab was pressed.
    void buildRequested();

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void showTab(Tab tab);
    void focusPage();
    void focusPlan();
    void updateBadge();

    TerminalDock* terminal_ = nullptr;
    BuildPanel* problems_ = nullptr;
    SegmentedTabs* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    BuildLogView* log_ = nullptr;
    QToolButton* close_ = nullptr;
    QPointer<QWidget> returnFocus_;
    Tab tab_ = Tab::Terminal;
    int problemCount_ = 0;
    bool open_ = false;
    bool settingTab_ = false;
};

}
