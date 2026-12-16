#pragma once

#include <QString>
#include <QWidget>

#include <vector>

namespace plynth::app {

// A strip of vertical tab buttons with their names written down the strip. It only says which tab was clicked;
// the owner decides what a click does. At most one tab shows as current, none while the panel is folded.
class SideTabs : public QWidget {
    Q_OBJECT

public:
    explicit SideTabs(QWidget* parent = nullptr);

    int addTab(const QString& text, const QString& toolTip);
    // The tab drawn as open; -1 for none.
    void setCurrent(int index);
    int current() const { return current_; }
    int count() const { return static_cast<int>(tabs_.size()); }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void tabClicked(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct Tab {
        QString text;
        QString toolTip;
    };
    int tabHeight(const Tab& tab) const;
    QRect tabRect(int index) const;
    int tabAt(const QPoint& point) const;

    std::vector<Tab> tabs_;
    int current_ = -1;
    int hover_ = -1;
    int pressed_ = -1;
    int focusIndex_ = 0;
};

}
