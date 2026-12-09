#pragma once

#include <QPointer>
#include <QWidget>

namespace plynth::app {

// The keyboard focus ring: a line of focusRing() pixels in the focus colour just outside the control that has
// keyboard focus, drawn over its neighbours so the control and the layout never change size. It shows when focus
// comes by Tab, Shift+Tab or a shortcut, not after a click. A control on the plan sheet, or inside a widget with
// the property plynthOnSheet set to true, gets the ring in the plan selection colour. A widget with the property
// plynthFocusRing set to false, and large views that show focus on their own border, get no ring.
class FocusRing : public QWidget {
    Q_OBJECT

public:
    // Starts watching keyboard focus in the whole app. Safe to call more than once.
    static void install();
    // A ring that always shows round a control, whatever has focus, for the gallery page.
    static FocusRing* pin(QWidget* target);
    // Moves the ring to another control beside it, or hides it for none.
    void setTarget(QWidget* target);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    explicit FocusRing(QWidget* target);
    void follow();

    QPointer<QWidget> target_;
};

}
