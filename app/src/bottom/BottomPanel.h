#pragma once

#include <QString>
#include <QWidget>

class QPlainTextEdit;
class QStackedWidget;
class QToolButton;

namespace plynth::app {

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
    // Closes the panel when it is open on this tab, else opens it there.
    void toggle(Tab tab);
    void close();
    bool isOpen() const { return open_; }
    Tab tab() const { return tab_; }
    // Shows the number of problems on the Problems tab.
    void setProblemCount(int count);
    // Shows the text of a log file on the Build log tab.
    void setLogFile(const QString& file);
    void appendLogLine(const QString& line);

signals:
    void openChanged(bool open);
    void heightChanged(int height);
    void tabChanged(plynth::app::BottomPanel::Tab tab);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void showTab(Tab tab);

    TerminalDock* terminal_ = nullptr;
    BuildPanel* problems_ = nullptr;
    SegmentedTabs* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QToolButton* close_ = nullptr;
    Tab tab_ = Tab::Terminal;
    bool open_ = false;
    bool settingTab_ = false;
};

}
