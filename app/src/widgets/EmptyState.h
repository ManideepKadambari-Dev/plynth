#pragma once

#include "theme/Theme.h"

#include <QWidget>

#include <string_view>

class QLabel;
class QPushButton;

namespace plynth::app {

// What a list or page shows when it has nothing yet: an icon, one line and the action that fills it.
class EmptyState : public QWidget {
    Q_OBJECT

public:
    EmptyState(std::string_view icon, const QString& line, QWidget* parent = nullptr);

    void setLine(const QString& line);
    // Makes or renames the one action under the line.
    QPushButton* setAction(const QString& text, Role role = Role::Secondary);

private:
    QLabel* line_ = nullptr;
    QPushButton* action_ = nullptr;
};

}
