#pragma once

#include "theme/Theme.h"

#include <QWidget>

#include <vector>

class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QPushButton;

namespace plynth::app {

// The one tab style for page switches and panel tabs (1 Plan 2 3D 3 Export, inspector tabs, bottom panel tabs).
class SegmentedTabs : public QWidget {
    Q_OBJECT

public:
    explicit SegmentedTabs(QWidget* parent = nullptr);

    // Adds a tab; a key such as "1" is shown faint before the text.
    int addTab(const QString& text, const QString& key = {});
    void setCurrent(int index);
    int current() const;
    // Shows a count after a tab's text in a tone; 0 hides it.
    void setBadge(int index, int count, Tone tone);
    void setTabEnabled(int index, bool enabled);
    void setTabToolTip(int index, const QString& tip);
    QPushButton* tabButton(int index) const;
    int count() const { return static_cast<int>(tabs_.size()); }

signals:
    void currentChanged(int index);

private:
    struct Tab {
        QPushButton* button = nullptr;
        QLabel* badge = nullptr;
    };
    QHBoxLayout* row_ = nullptr;
    QButtonGroup* group_ = nullptr;
    std::vector<Tab> tabs_;
    int current_ = -1;
};

}
