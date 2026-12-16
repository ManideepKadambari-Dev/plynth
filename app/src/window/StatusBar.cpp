#include "StatusBar.h"

#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QTimer>
#include <QToolButton>

namespace plynth::app {

namespace {

// A label in the Small or Mono text role, with a width fixed to its longest text when one is given, so a changing
// number never moves its neighbours.
QLabel* makeLabel(QWidget* parent, TextRole role, const QString& longest = QString())
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    t.setText(label, role);
    if (!longest.isEmpty())
        label->setFixedWidth(QFontMetrics(t.font(role)).horizontalAdvance(longest) + t.gapTight());
    return label;
}

// A small checkable toggle with an icon and a short name, for opening a panel.
QToolButton* makeToggle(QWidget* parent, std::string_view iconName, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* button = new QToolButton(parent);
    Theme::setRole(button, Role::IconButton);
    t.setText(button, TextRole::Small);
    button->setIcon(icon(iconName));
    button->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setText(text);
    button->setToolTip(tip);
    button->setCheckable(true);
    button->setFixedHeight(t.statusBarHeight() - 2);
    return button;
}

}

// Builds the labels and the two toggles on the theme's text roles.
StatusBar::StatusBar(QWidget* parent)
    : QWidget(parent)
{
    const Theme& t = Theme::instance();
    setFixedHeight(t.statusBarHeight());

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(t.gap(), 1, t.gapTight(), 0);
    layout->setSpacing(t.gapTight());

    nameLabel_ = makeLabel(this, TextRole::Mono);
    nameLabel_->setToolTip(tr("Name of the plan image that is open"));
    layout->addWidget(nameLabel_);

    sizeLabel_ = makeLabel(this, TextRole::Mono);
    sizeLabel_->setToolTip(tr("Size of the plan image in pixels"));
    layout->addWidget(sizeLabel_);

    // The hint and the message are cut short to the room there is, with the full text in the tooltip, so a long
    // sentence never makes the window wider (issue 196).
    hintLabel_ = new ElideLabel(this);
    t.setText(hintLabel_, TextRole::Small);
    hintLabel_->setToolTip(tr("What the active tool does with a click"));
    layout->addSpacing(t.gapWide());
    layout->addWidget(hintLabel_, 1);

    // The message keeps the Small size but not its muted colour: news reads in the text colour, a refusal in amber.
    messageLabel_ = new ElideLabel(this);
    messageLabel_->setFont(t.font(TextRole::Small));
    messageLabel_->setToolTip(tr("The reason the last action was refused"));
    messageLabel_->hide();
    layout->addWidget(messageLabel_, 1);
    // Holds the toggles at the right while the hint and the message are both hidden.
    layout->addStretch(0);
    fillerIndex_ = layout->count() - 1;

    cursorLabel_ = makeLabel(this, TextRole::Mono, QStringLiteral("x -0000.000  y -0000.000 m"));
    cursorLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    cursorLabel_->setToolTip(tr("Position of the cursor on the plan in metres"));
    layout->addWidget(cursorLabel_);

    zoomLabel_ = makeLabel(this, TextRole::Mono, QStringLiteral("00000%"));
    zoomLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    zoomLabel_->setToolTip(tr("Zoom level of the plan sheet"));
    layout->addWidget(zoomLabel_);

    terminal_ = makeToggle(this, "terminal", tr("Terminal"), tr("Show or hide the terminal on the right side (Ctrl+`)"));
    connect(terminal_, &QToolButton::clicked, this, [this]() {
        // The panel tells the bar its state back, so the button only asks.
        terminal_->setChecked(!terminal_->isChecked());
        emit terminalToggled();
    });
    layout->addWidget(terminal_);

    problems_ = makeToggle(this, "problems", tr("Problems"), tr("Show or hide the problems of the last build (Ctrl+Shift+B)"));
    connect(problems_, &QToolButton::clicked, this, [this]() {
        problems_->setChecked(!problems_->isChecked());
        emit problemsToggled();
    });
    layout->addWidget(problems_);

    messageTimer_ = new QTimer(this);
    messageTimer_->setSingleShot(true);
    messageTimer_->setInterval(4000);
    connect(messageTimer_, &QTimer::timeout, this, [this]() {
        messageShown_ = false;
        applyVisibility();
    });
}

// Shows the file name and pixel size.
void StatusBar::setImageInfo(const QString& fileName, int width, int height)
{
    nameLabel_->setText(fileName);
    sizeLabel_->setText(QStringLiteral("%1 x %2 px").arg(width).arg(height));
}

// Empties the name and size.
void StatusBar::clearImageInfo()
{
    nameLabel_->clear();
    sizeLabel_->clear();
}

// Shows the zoom as a whole percent.
void StatusBar::setZoom(double zoom)
{
    zoomLabel_->setText(QStringLiteral("%1%").arg(qRound(zoom * 100.0)));
}

// Hides the zoom readout.
void StatusBar::clearZoom()
{
    zoomLabel_->clear();
}

// Shows the cursor position in metres with three decimals, or nothing.
void StatusBar::setCursorMetres(std::optional<QPointF> at)
{
    if (!at.has_value()) {
        cursorLabel_->clear();
        return;
    }
    setCursorText(QStringLiteral("x %1  y %2 m").arg(at->x(), 0, 'f', 3).arg(at->y(), 0, 'f', 3));
}

// Shows the cursor position text.
void StatusBar::setCursorText(const QString& text)
{
    cursorLabel_->setText(text);
}

// Shows the hint of the active tool.
void StatusBar::setHint(const QString& text)
{
    hintLabel_->setText(text);
    hintLabel_->setToolTip(text.isEmpty() ? tr("What the active tool does with a click") : plainToolTip(text));
}

// Shows a message over the hint for four seconds, in amber when it is a refusal.
void StatusBar::showMessage(const QString& text, bool refusal)
{
    if (refusal)
        Theme::setTone(messageLabel_, Tone::Working);
    else
        Theme::setTone(messageLabel_, Tone::Neutral);
    messageLabel_->setText(text);
    messageLabel_->setToolTip(plainToolTip(text));
    messageShown_ = true;
    applyVisibility();
    messageTimer_->start();
}

// Shows or hides the plan's items: image name and size, hint, cursor and zoom.
void StatusBar::setPlanItemsShown(bool shown)
{
    planItemsShown_ = shown;
    applyVisibility();
}

// Hides the zoom and the Problems toggle on the home screen.
void StatusBar::setHomeMode(bool home)
{
    homeMode_ = home;
    applyVisibility();
}

// Works out what shows from the page, the home mode and whether a message replaces the hint.
void StatusBar::applyVisibility()
{
    nameLabel_->setVisible(planItemsShown_);
    sizeLabel_->setVisible(planItemsShown_);
    cursorLabel_->setVisible(planItemsShown_);
    zoomLabel_->setVisible(planItemsShown_ && !homeMode_);
    hintLabel_->setVisible(planItemsShown_ && !messageShown_);
    messageLabel_->setVisible(messageShown_);
    problems_->setVisible(!homeMode_);
    static_cast<QHBoxLayout*>(layout())->setStretch(fillerIndex_, (planItemsShown_ || messageShown_) ? 0 : 1);
}

// Checks the Terminal toggle while the inspector shows the terminal.
void StatusBar::setTerminalOpen(bool open)
{
    terminal_->setChecked(open);
}

// Checks the Problems toggle while the bottom panel shows the problems.
void StatusBar::setProblemsOpen(bool open)
{
    problems_->setChecked(open);
}

// Shows the number of problems beside the Problems toggle's name.
void StatusBar::setProblemCount(int count)
{
    problems_->setText(count > 0 ? tr("Problems %1").arg(count) : tr("Problems"));
}

// Paints the Panel background and the divider on top.
void StatusBar::paintEvent(QPaintEvent*)
{
    const Theme& t = Theme::instance();
    QPainter p(this);
    p.fillRect(rect(), t.panel());
    p.fillRect(QRect(0, 0, width(), 1), t.divider());
}

}
