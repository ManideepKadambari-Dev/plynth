#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QWidget>

namespace plynth::app {

// Holds back clicks, keys, shortcuts and dropped files in every window of the app while a project opens, so nothing
// changes the project that is about to be replaced. The windows still draw, move, resize and close, and the widgets
// given to start, such as the row with Cancel, work as always. A question that opens meanwhile can be answered.
class OpenGuard : public QObject {
    Q_OBJECT
public:
    explicit OpenGuard(QObject* parent = nullptr);

    // Starts holding input back, except on these widgets and what is inside them.
    void start(const QList<QWidget*>& free);
    // Lets everything through again.
    void stop();
    bool active() const { return active_; }

signals:
    // A click, key, shortcut or drop was held back.
    void held();
    // Escape was pressed.
    void cancelRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool isFree(QWidget* widget) const;

    QList<QPointer<QWidget>> free_;
    bool active_ = false;
    // A press was held back, so the moves and the release that belong to it are too.
    bool pressHeld_ = false;
};

}
