#pragma once

#include <QPointF>
#include <QWidget>

#include <optional>

class QLabel;
class QTimer;
class QToolButton;

namespace plynth::app {

// A thin bar at the bottom of the window: the plan image, the active tool's hint or the last message, the cursor
// in metres, the zoom, and the Terminal and Problems toggles of the bottom panel.
class StatusBar : public QWidget {
    Q_OBJECT
public:
    explicit StatusBar(QWidget* parent = nullptr);

    void setImageInfo(const QString& fileName, int width, int height);
    void clearImageInfo();
    void setZoom(double zoom);
    void clearZoom();
    // The cursor position in metres on the plan. None empties it.
    void setCursorMetres(std::optional<QPointF> at);
    // The cursor position text, for example "x 3.250  y 1.500 m". Empty hides it.
    void setCursorText(const QString& text);
    // The one line hint for the active tool.
    void setHint(const QString& text);
    // A refused command, shown in amber for a few seconds in place of the hint.
    // A refusal is amber. Pass false for plain news, such as what an action added.
    void showMessage(const QString& text, bool refusal = true);
    // Shows whether the bottom panel is open on the Terminal tab and on the Problems tab.
    void setTerminalOpen(bool open);
    void setProblemsOpen(bool open);
    // The number of problems of the last build, shown on the Problems toggle.
    void setProblemCount(int count);

signals:
    void terminalToggled();
    void problemsToggled();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* nameLabel_ = nullptr;
    QLabel* sizeLabel_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    QLabel* hintLabel_ = nullptr;
    QLabel* messageLabel_ = nullptr;
    QLabel* cursorLabel_ = nullptr;
    QToolButton* terminal_ = nullptr;
    QToolButton* problems_ = nullptr;
    QTimer* messageTimer_ = nullptr;
};

}
