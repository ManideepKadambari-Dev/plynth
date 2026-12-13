#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

namespace plynth::app {

// The strip under the title bar that says the project is being edited from the command line.
class ReadOnlyBanner : public QWidget {
    Q_OBJECT
public:
    explicit ReadOnlyBanner(QWidget* parent = nullptr);

    void setTool(const QString& tool);
    // Says the plan could not be read after the session and that the project stays read only.
    void setProblem(const QString& why);

signals:
    void unlockRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* label_ = nullptr;
    QPushButton* button_ = nullptr;
};

}
