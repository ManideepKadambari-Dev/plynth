#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;

namespace plynth::app {

// One progress line for any job longer than about half a second, shown where the result will appear: the job's
// name, the current step in plain words, "step N of M" when known, a percentage with a bar, the elapsed time and
// Cancel when the job can stop. A job with no percentage shows a moving bar, held still in screenshots.
class ProgressLine : public QWidget {
    Q_OBJECT

public:
    explicit ProgressLine(QWidget* parent = nullptr);

    // Starts the clock and shows the job's name; an empty name shows only the step.
    void start(const QString& title = {});
    // Shows the current step. index and count are 1 based; count 0 means the number of steps is not known.
    // A percent below 0 means it is not known.
    void setStep(const QString& step, int index = 0, int count = 0, int percent = -1);
    // Shows Cancel, which calls the function once; an empty function hides Cancel.
    void setCancel(std::function<void()> cancel);
    // Stops the clock. The line stays as it is until the caller hides it.
    void finish();
    // The step in one sentence, such as "Making collision, step 2 of 5, 42 percent", for chips and tooltips.
    static QString summary(const QString& step, int index, int count, int percent);

private:
    void updateClock();

    QLabel* title_ = nullptr;
    QLabel* step_ = nullptr;
    QLabel* count_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QLabel* percent_ = nullptr;
    QLabel* clock_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QTimer* tick_ = nullptr;
    QElapsedTimer elapsed_;
    std::function<void()> onCancel_;
};

}
