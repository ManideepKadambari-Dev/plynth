#pragma once

#include "theme/Theme.h"

#include <QFrame>

#include <string_view>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace plynth::app {

class StateChip;

// A raised card with a radiusCard corner: an optional icon and Heading title, a body and an action row
// (main action bottom right, then secondary, a danger action bottom left).
class Card : public QFrame {
    Q_OBJECT

public:
    explicit Card(QWidget* parent = nullptr);

    void setTitle(const QString& title, std::string_view icon = {});
    // Shows a state chip in the header.
    void setState(Tone tone, const QString& text);
    QVBoxLayout* body();
    // Adds a button to the action row in its fixed place for the role.
    QPushButton* addAction(const QString& text, Role role);

private:
    QLabel* icon_ = nullptr;
    QLabel* title_ = nullptr;
    StateChip* state_ = nullptr;
    QVBoxLayout* body_ = nullptr;
    QWidget* actions_ = nullptr;
    QHBoxLayout* left_ = nullptr;
    QHBoxLayout* right_ = nullptr;
    int secondaryCount_ = 0;
};

}
