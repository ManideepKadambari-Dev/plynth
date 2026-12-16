#pragma once

#include <plynth/core/Command.h>

#include <QObject>
#include <QPoint>
#include <QPointer>

#include <functional>
#include <memory>

class QAbstractSpinBox;
class QMouseEvent;

namespace plynth::app {

// Drag on any number field to change it, as in Unreal Engine and Blender (issue 303). One filter on the whole
// application covers every QSpinBox and QDoubleSpinBox, so a new field needs no code. A field that has no keyboard
// focus shows a left and right cursor. Press and move to change the value live by the field's step for every
// Theme::dragPixelsPerStep() pixels, Shift a tenth of that and Ctrl ten times. The pointer is hidden and wraps at the
// screen edge, and returns to the starting place at the end. A plain click puts the caret in the field. Esc during a
// drag puts the old value back. A field with the property plynthNoDrag set to true is left alone.
//
// The plan follows the drag. Every command run while a drag is on is joined into one undo step by joinDrag.
class NumberDrag : public QObject {
    Q_OBJECT
public:
    explicit NumberDrag(QObject* parent = nullptr);

    // Installs the filter once on the application. Safe to call again.
    static void install();

    // True from the first move of a drag until the button is released or Esc is pressed.
    static bool isDragging();

    // Wraps a command so that every command given to it during one drag undoes as one step. Outside a drag the
    // command is returned as it is.
    static std::unique_ptr<plynth::Command> joinDrag(std::unique_ptr<plynth::Command> command);

    // Sets the call that removes the last undo step. A drag cancelled with Esc puts the old value back through the same
    // joined step, so the step ends up empty, and this call removes it.
    static void setDropStepHandler(std::function<void()> handler);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool handlePress(QAbstractSpinBox* spin, QMouseEvent* event);
    bool handleMove(QMouseEvent* event);
    bool handleRelease(QMouseEvent* event);
    void beginDrag();
    void endDrag(bool cancelled);
    void clickInstead(QMouseEvent* event);
    void applyDelta(int pixels, Qt::KeyboardModifiers modifiers);
    void wrapAtEdge(QPoint& position);

    QPointer<QAbstractSpinBox> spin_;
    bool pressed_ = false;
    bool dragging_ = false;
    bool replaying_ = false;
    QPoint startGlobal_;
    QPoint lastGlobal_;
    double startValue_ = 0.0;
    double raw_ = 0.0;
    double step_ = 1.0;
};

}
