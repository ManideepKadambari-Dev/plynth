#pragma once

#include "wallview/WallViewData.h"

#include <QGraphicsView>
#include <QPoint>
#include <QPointF>

class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;

#include <plynth/core/Plan.h>

namespace plynth::app {

class HoverFade;
class ToolController;

// The drawing area of the wall view: one wall face at true scale, the same size across and up, on the paper of
// the plan sheet. It paints from a WallViewData and keeps its own zoom and pan. Wheel zooms at the cursor, middle
// drag pans, Home fits; a note says so when part of the face is out of view.
class WallFaceView : public QGraphicsView {
    Q_OBJECT
public:
    explicit WallFaceView(ToolController* host, QWidget* parent = nullptr);

    // Replaces what is drawn. The view fits the face again when the wall changed or it is still in fit mode.
    void setData(const WallViewData& data);
    const WallViewData& data() const { return data_; }
    // Fits the whole face in the view and keeps it fitted while the view is resized.
    void fit();

    // Between face coordinates (u along the wall, v up, metres) and canvas pixels.
    QPointF toView(double u, double v) const;
    QPointF toFace(const QPointF& view) const;
    double pixelsPerMetre() const { return scale_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void applyFit();
    void paintFace(QPainter& painter);
    void paintCladding(QPainter& painter);
    void paintDecals(QPainter& painter);
    void paintRuler(QPainter& painter);
    void paintOpenings(QPainter& painter);
    void paintItems(QPainter& painter);
    void paintCentreLine(QPainter& painter);
    void paintNotes(QPainter& painter);
    void paintHandles(QPainter& painter);
    void paintMeasures(QPainter& painter);
    void paintNote(QPainter& painter, const QString& text, Qt::Alignment corner);

    // The box of the selected opening in face metres, and the pieces the pointer can grab.
    struct Box {
        double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    };
    enum class Drag { None, Move, Resize, Item, Cladding, CladdingResize };
    bool editable() const;
    const WallViewOpening* selectedOpening() const;
    const WallViewCladding* selectedCladding() const;
    bool selectedBox(Box& box) const;
    const WallViewOpening* openingAt(const QPointF& face) const;
    const WallViewCladding* claddingAt(const QPointF& face) const;
    void dragCladdingTo(const QPoint& view, Qt::KeyboardModifiers modifiers);
    const WallViewItem* itemAt(const QPointF& face) const;
    void openPickerAt(const QPoint& view, const QPointF& face);
    plynth::WallSide shownSide() const;
    int handleAt(const QPoint& view) const;
    QPointF handlePosition(const Box& box, int handle) const;
    void updateHover(const QPoint& view);
    void addOpeningAt(const QPointF& face, Qt::KeyboardModifiers modifiers);
    void dragTo(const QPoint& view, Qt::KeyboardModifiers modifiers);

    ToolController* host_ = nullptr;
    WallViewData data_;
    Drag drag_ = Drag::None;
    plynth::Id dragId_;
    Box dragStartBox_;
    QPointF dragStartFace_;
    QPoint dragStartView_;
    int dragHandle_ = -1;
    int dragKey_ = 0;
    double itemGrabU_ = 0.0;
    double itemGrabV_ = 0.0;
    int hoverHandle_ = -1;
    // The handle the hover colour fades on, kept while it fades out after the pointer leaves it.
    int fadeHandle_ = -1;
    HoverFade* handleFade_ = nullptr;
    double scale_ = 1.0;   // canvas pixels per metre
    QPointF origin_;       // canvas position of u = 0 (after mirroring), v = 0
    bool fitMode_ = true;
    bool panning_ = false;
    QPoint lastPan_;
};

}
