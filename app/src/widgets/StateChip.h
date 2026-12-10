#pragma once

#include "theme/Theme.h"

#include <QPushButton>

namespace plynth::app {

// A small chip: a dot in its tone and Small text, optionally a click target (top bar build state, setup cards).
class StateChip : public QPushButton {
    Q_OBJECT

public:
    explicit StateChip(QWidget* parent = nullptr);

    // Shows a state: the dot and text take the tone; busy draws the dot as a ring.
    void setState(Tone tone, const QString& text, bool busy = false);
    // Shows a running job in the working tone: its step in words as ProgressLine::summary writes it, and a thin
    // bar along the bottom for the percent (none when below 0).
    void setProgress(const QString& step, int index = 0, int count = 0, int percent = -1);
    Tone tone() const { return tone_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Tone tone_ = Tone::Neutral;
    int percent_ = -1;
};

}
