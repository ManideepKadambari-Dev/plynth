#include "TitleBar.h"

#include "theme/Theme.h"

#include <QAction>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QtMath>
#include <QWindow>

namespace plynth::app {

// Creates a title bar button of the given kind.
TitleButton::TitleButton(Kind kind, QWidget* parent)
    : QAbstractButton(parent), kind_(kind)
{
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
}

// Switches the icon, used by the maximize button when the window is maximized or restored.
void TitleButton::setKind(Kind kind)
{
    kind_ = kind;
    update();
}

// Shows the hover look. The native maximize button hover comes from window messages.
void TitleButton::setHovered(bool hovered)
{
    if (hovered_ == hovered)
        return;
    hovered_ = hovered;
    update();
}

// Shows the pressed look. Used when Windows owns the mouse input of the button.
void TitleButton::setPressedLook(bool pressed)
{
    if (pressedLook_ == pressed)
        return;
    pressedLook_ = pressed;
    update();
}

// Gives the button its theme size.
QSize TitleButton::sizeHint() const
{
    const Theme& t = Theme::instance();
    return QSize(t.titleButtonWidth(), t.titleBarHeight());
}

// Draws the hover background and the icon lines in the theme text color.
void TitleButton::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool lit = hovered_ || underMouse() || pressedLook_ || isDown();
    if (lit)
        p.fillRect(rect(), kind_ == Kind::Close ? t.divider() : t.raised());

    const qreal ratio = devicePixelRatioF();
    QPen pen(t.text());
    pen.setWidthF(1.0);
    pen.setCapStyle(Qt::FlatCap);
    pen.setJoinStyle(Qt::MiterJoin);
    p.setPen(pen);

    // Puts a coordinate on the middle of a physical pixel so straight lines stay sharp.
    auto snap = [ratio](qreal v) { return (qFloor(v * ratio) + 0.5) / ratio; };

    const int size = t.unit() * 3;
    const qreal x = snap((width() - size) / 2.0);
    const qreal y = snap((height() - size) / 2.0);
    const qreal s = size;
    switch (kind_) {
    case Kind::Minimize:
        p.drawLine(QPointF(x, snap(y + s / 2)), QPointF(x + s, snap(y + s / 2)));
        break;
    case Kind::Maximize:
        p.drawRect(QRectF(x, y, s, s));
        break;
    case Kind::Restore: {
        const qreal off = snap(t.unit() / 2.0 + 1) - snap(0);
        p.drawRect(QRectF(x, y + off, s - off, s - off));
        QPolygonF back;
        back << QPointF(x + off, y + off) << QPointF(x + off, y) << QPointF(x + s, y)
             << QPointF(x + s, y + s - off) << QPointF(x + s - off, y + s - off);
        p.drawPolyline(back);
        break;
    }
    case Kind::Close:
        p.drawLine(QPointF(x, y), QPointF(x + s, y + s));
        p.drawLine(QPointF(x + s, y), QPointF(x, y + s));
        break;
    }
}

// Repaints with the hover look when the mouse enters.
void TitleButton::enterEvent(QEnterEvent* event)
{
    QAbstractButton::enterEvent(event);
    update();
}

// Repaints without the hover look when the mouse leaves.
void TitleButton::leaveEvent(QEvent* event)
{
    QAbstractButton::leaveEvent(event);
    update();
}

// Builds the logo, menus and window buttons.
TitleBar::TitleBar(QWidget* parent, bool withMenus)
    : QWidget(parent)
{
    const Theme& t = Theme::instance();
    setFixedHeight(t.titleBarHeight());
    setAutoFillBackground(false);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(t.gap(), 0, 0, 0);
    layout->setSpacing(0);

    logo_ = new QLabel(this);
    updateLogo();
    logo_->setToolTip(tr("Plynth"));
    layout->addWidget(logo_);
    layout->addSpacing(t.gapTight());

    if (withMenus) {
        menuBar_ = new QMenuBar(this);
        menuBar_->setNativeMenuBar(false);
        menuBar_->setFont(t.font(TextRole::Body));
        fileMenu_ = menuBar_->addMenu(tr("&File"));
        editMenu_ = menuBar_->addMenu(tr("&Edit"));
        viewMenu_ = menuBar_->addMenu(tr("&View"));
        buildMenu_ = menuBar_->addMenu(tr("&Build"));
        catalogMenu_ = menuBar_->addMenu(tr("&Catalog"));
        helpMenu_ = menuBar_->addMenu(tr("&Help"));
        menuBar_->setToolTip(tr("Menu"));
        layout->addWidget(menuBar_, 0, Qt::AlignVCenter);
    }
    layout->addStretch(1);

    minimizeButton_ = new TitleButton(TitleButton::Kind::Minimize, this);
    maximizeButton_ = new TitleButton(TitleButton::Kind::Maximize, this);
    closeButton_ = new TitleButton(TitleButton::Kind::Close, this);
    minimizeButton_->setToolTip(tr("Minimize"));
    maximizeButton_->setToolTip(tr("Maximize"));
    closeButton_->setToolTip(withMenus ? tr("Close (Alt+F4)") : tr("Close this window (Alt+F4)"));
    for (TitleButton* b : {minimizeButton_, maximizeButton_, closeButton_}) {
        b->setFixedSize(b->sizeHint());
        layout->addWidget(b);
    }

    connect(minimizeButton_, &QAbstractButton::clicked, this, &TitleBar::minimizeRequested);
    connect(maximizeButton_, &QAbstractButton::clicked, this, &TitleBar::maximizeToggleRequested);
    connect(closeButton_, &QAbstractButton::clicked, this, &TitleBar::closeRequested);
}

// Draws the logo at the current display scale so it stays sharp on any monitor.
void TitleBar::updateLogo()
{
    const Theme& t = Theme::instance();
    const qreal ratio = devicePixelRatioF();
    QPixmap pixmap = QPixmap(QStringLiteral(":/logo.png"))
                         .scaled(QSize(t.logoSize(), t.logoSize()) * ratio,
                                 Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pixmap.setDevicePixelRatio(ratio);
    logo_->setPixmap(pixmap);
    logo_->setFixedSize(t.logoSize(), t.logoSize());
}

// Redraws the logo when the window moves to a screen with a different scale.
bool TitleBar::event(QEvent* event)
{
    if (event->type() == QEvent::DevicePixelRatioChange)
        updateLogo();
    return QWidget::event(event);
}

// Sets the name shown in the middle of the bar.
void TitleBar::setProjectName(const QString& name)
{
    projectName_ = name;
    update();
}

// Sets the save state shown after the name.
void TitleBar::setSaveState(const QString& state)
{
    saveState_ = state;
    update();
}

// Switches the maximize button between its maximize and restore icon and tooltip.
void TitleBar::setMaximized(bool maximized)
{
    maximizeButton_->setKind(maximized ? TitleButton::Kind::Restore : TitleButton::Kind::Maximize);
    maximizeButton_->setToolTip(maximized ? tr("Restore") : tr("Maximize"));
}

// Tells the native window code what is under a point of the title bar.
TitleBar::Hit TitleBar::hitTest(const QPoint& localPos) const
{
    QWidget* child = childAt(localPos);
    if (child == nullptr || child == this)
        return Hit::Caption;
    if (child == maximizeButton_)
        return Hit::MaximizeButton;
    return Hit::Client;
}

// Paints the Panel background, a bottom line and the project name with its save state centred in the bar.
void TitleBar::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.fillRect(rect(), t.panel());
    p.fillRect(QRect(0, height() - 1, width(), 1), t.divider());

    const int left = (menuBar_ ? menuBar_->geometry().right() : logo_->geometry().right()) + t.gapWide();
    const int right = minimizeButton_->geometry().left() - t.gapWide();
    const int half = qMin(width() / 2 - left, right - width() / 2);
    if (half <= 0)
        return;
    const QFont nameFont = t.font(TextRole::Label);
    const QFont stateFont = t.font(TextRole::Small);
    const QFontMetrics nameMetrics(nameFont);
    const QFontMetrics stateMetrics(stateFont);
    const QString& state = saveState_;
    const int stateWidth = state.isEmpty() ? 0 : stateMetrics.horizontalAdvance(state) + t.gapTight();
    const int room = half * 2;
    // The name gives way first, so the save state stays readable; with too little room only the name shows.
    const bool showState = stateWidth > 0 && room > stateWidth + nameMetrics.horizontalAdvance(QStringLiteral("..."));
    const QString name = nameMetrics.elidedText(projectName_, Qt::ElideRight, room - (showState ? stateWidth : 0));
    const int nameWidth = nameMetrics.horizontalAdvance(name);
    const int total = nameWidth + (showState ? stateWidth : 0);
    const int x = width() / 2 - total / 2;
    const QRect line(x, 0, total, height() - 1);
    p.setFont(nameFont);
    p.setPen(t.text());
    p.drawText(QRect(line.left(), line.top(), nameWidth, line.height()), Qt::AlignLeft | Qt::AlignVCenter, name);
    if (showState) {
        p.setFont(stateFont);
        p.setPen(t.muted());
        p.drawText(QRect(line.left() + nameWidth + t.gapTight(), line.top(), stateWidth, line.height()),
                   Qt::AlignLeft | Qt::AlignVCenter, state);
    }
}

// Starts a window move when the empty bar is dragged.
void TitleBar::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && window()->windowHandle() != nullptr)
        window()->windowHandle()->startSystemMove();
    QWidget::mousePressEvent(event);
}

// Maximizes or restores the window on a double click of the empty bar.
void TitleBar::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        emit maximizeToggleRequested();
}

}
