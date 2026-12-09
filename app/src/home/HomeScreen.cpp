#include "HomeScreen.h"

#include "catalog/LibraryHost.h"
#include "furniture/AssetPreview.h"
#include "home/ProjectThumbnail.h"
#include "preview/GraphicsProbe.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "window/BackgroundTask.h"

#include <plynth/core/HelpPages.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/Resources.h>
#include <plynth/core/Samples.h>
#include <plynth/core/SetupCheck.h>
#include <plynth/core/Settings.h>
#include <plynth/core/Version.h>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSpacerItem>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantMap>

#include <algorithm>
#include <functional>
#include <string_view>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The plans folder of the samples core finds. Empty when there is none.
QString samplePlansFolder()
{
    const std::filesystem::path samples = plynth::resourceFolder(plynth::ResourceKind::Samples);
    if (samples.empty())
        return QString();
    const QString plans = QString::fromStdWString((samples / L"plans").wstring());
    return QFileInfo(plans).isDir() ? plans : QString();
}

// A short readable time: the time today, "Yesterday", or the date.
QString whenText(const plynth::SessionTime& time)
{
    const QDateTime stamp = QDateTime::fromSecsSinceEpoch(time.time_since_epoch().count());
    const QDate today = QDate::currentDate();
    if (stamp.date() == today)
        return QObject::tr("Today %1").arg(stamp.toString(QStringLiteral("HH:mm")));
    if (stamp.date() == today.addDays(-1))
        return QObject::tr("Yesterday %1").arg(stamp.toString(QStringLiteral("HH:mm")));
    return stamp.toString(QStringLiteral("yyyy-MM-dd"));
}

// The height of the plan picture at the top of a project card.
int cardPictureHeight()
{
    const Theme& t = Theme::instance();
    return t.thumbnailTile() + t.pagePadding();
}

// The size of the small picture at the left of a sample row.
QSize rowPictureSize()
{
    const Theme& t = Theme::instance();
    return QSize(t.unit() * 16, t.unit() * 10);
}

// Draws a picture as large as fits inside a box, centred, keeping its shape.
void drawFitted(QPainter& p, const QPixmap& picture, const QRectF& box)
{
    if (picture.isNull() || box.isEmpty())
        return;
    const QSizeF natural = QSizeF(picture.size()) / picture.devicePixelRatio();
    const QSizeF fitted = natural.scaled(box.size(), Qt::KeepAspectRatio);
    QRectF target(QPointF(0, 0), fitted);
    target.moveCenter(box.center());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawPixmap(target, picture, QRectF(picture.rect()));
}

// A plain text label in a text role.
QLabel* roleLabel(const QString& text, TextRole role, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    Theme::instance().setText(label, role);
    return label;
}

// A one line label in a text role that cuts a long text short. The mouse goes through it to the card under it.
ElideLabel* cardLabel(const QString& text, TextRole role, QWidget* parent)
{
    auto* label = new ElideLabel(text, parent);
    Theme::instance().setText(label, role);
    label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    return label;
}

// A button in a style role. It never takes the look of a dialog's default button; the page presses it on Enter.
QPushButton* roleButton(const QString& text, Role role, const QString& tip, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    Theme::setRole(button, role);
    button->setAutoDefault(false);
    button->setToolTip(tip);
    return button;
}

// A scrolling column with no frame and no sideways bar that shows what is painted behind it. Tab skips the
// column itself and goes to what is in it.
QScrollArea* plainScroll(QWidget* parent)
{
    auto* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFocusPolicy(Qt::NoFocus);
    scroll->viewport()->setAutoFillBackground(false);
    return scroll;
}

// One recent project as a card: its plan picture on top, then the name, when it was opened and its folder, and
// the card's own buttons in the bottom row. A click or Enter on a project that is still there opens it.
class ProjectCard : public QAbstractButton {
public:
    ProjectCard(const QPixmap& picture, std::string_view emptyIcon, const QString& emptyText, bool opens, QWidget* parent)
        : QAbstractButton(parent), picture_(picture), emptyIcon_(emptyIcon), emptyText_(emptyText), opens_(opens)
    {
        const Theme& t = Theme::instance();
        setAttribute(Qt::WA_Hover, true);
        setFocusPolicy(opens ? Qt::StrongFocus : Qt::NoFocus);
        if (opens)
            setCursor(Qt::PointingHandCursor);
        setMinimumWidth(t.cardMinWidth());
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        column_ = new QVBoxLayout(this);
        column_->setContentsMargins(t.gap(), cardPictureHeight() + t.gap(), t.gap(), t.gapTight());
        column_->setSpacing(t.unit() / 2);
    }

    QVBoxLayout* column() const { return column_; }

protected:
    // Paints the raised card, the plan picture in its top part and the border, bright when it has the keyboard.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ring = hasFocus() ? qreal(t.focusRing()) : 1.0;
        const QRectF frame = QRectF(rect()).adjusted(ring / 2, ring / 2, -ring / 2, -ring / 2);
        QPainterPath shape;
        shape.addRoundedRect(frame, t.radiusCard(), t.radiusCard());
        const bool lit = opens_ && (underMouse() || isDown());
        p.fillPath(shape, lit ? t.hover() : t.raised());

        p.save();
        p.setClipPath(shape);
        const QRectF area(0, 0, width(), cardPictureHeight());
        p.fillRect(area, t.ground());
        if (!picture_.isNull()) {
            drawFitted(p, picture_, area);
        } else {
            const QFont font = t.font(TextRole::Small);
            const QFontMetrics metrics(font);
            const int side = t.iconSize();
            const qreal top = area.center().y() - (side + t.gapTight() + metrics.height()) / 2.0;
            const QPixmap mark = iconPixmap(emptyIcon_, side, t.muted(), devicePixelRatioF());
            p.drawPixmap(QPointF(area.center().x() - side / 2.0, top), mark);
            p.setFont(font);
            p.setPen(t.muted());
            p.drawText(QRectF(area.left(), top + side + t.gapTight(), area.width(), metrics.height()),
                       Qt::AlignHCenter | Qt::AlignVCenter, emptyText_);
        }
        p.setPen(QPen(t.divider(), 0));
        p.drawLine(QPointF(area.left(), area.bottom()), QPointF(area.right(), area.bottom()));
        p.restore();

        p.setPen(QPen(hasFocus() ? t.focus() : t.divider(), ring));
        p.setBrush(Qt::NoBrush);
        p.drawPath(shape);
    }

    // Enter opens the project, as a click does.
    void keyPressEvent(QKeyEvent* event) override
    {
        if (opens_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
            click();
            return;
        }
        QAbstractButton::keyPressEvent(event);
    }

private:
    QPixmap picture_;
    std::string_view emptyIcon_;
    QString emptyText_;
    bool opens_ = true;
    QVBoxLayout* column_ = nullptr;
};

// One sample as a row: a small picture, its name and a second quiet line. The picture is the button's icon,
// set when a worker has read it.
class ThumbRow : public QAbstractButton {
public:
    ThumbRow(const QString& title, const QString& second, QWidget* parent) : QAbstractButton(parent), second_(second)
    {
        const Theme& t = Theme::instance();
        setText(title);
        setAttribute(Qt::WA_Hover, true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(rowPictureSize().height() + 2 * t.gapTight());
    }

    // The row is as wide as its column lets it be.
    QSize sizeHint() const override
    {
        const Theme& t = Theme::instance();
        return QSize(t.cardMinWidth(), rowPictureSize().height() + 2 * t.gapTight());
    }

protected:
    // Paints the hover fill, the focus ring, the picture and the two lines of text, cut short when they do not fit.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ring = t.focusRing();
        const QRectF frame = QRectF(rect()).adjusted(ring / 2, ring / 2, -ring / 2, -ring / 2);
        if (underMouse() || isDown()) {
            p.setPen(Qt::NoPen);
            p.setBrush(isDown() ? t.overlay() : t.hover());
            p.drawRoundedRect(frame, t.radiusControl(), t.radiusControl());
        }
        if (hasFocus()) {
            p.setPen(QPen(t.focus(), ring));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(frame, t.radiusControl(), t.radiusControl());
        }

        const QSize size = rowPictureSize();
        const QRectF box(t.gapTight(), (height() - size.height()) / 2.0, size.width(), size.height());
        QPainterPath shape;
        shape.addRoundedRect(box, t.radiusControl() / 2.0, t.radiusControl() / 2.0);
        p.fillPath(shape, t.ground());
        const QPixmap picture = icon().pixmap(size, devicePixelRatioF());
        if (!picture.isNull()) {
            p.save();
            p.setClipPath(shape);
            drawFitted(p, picture, box);
            p.restore();
        }

        const TextStyle& first = t.textStyle(TextRole::Label);
        const TextStyle& quiet = t.textStyle(TextRole::Small);
        const qreal left = box.right() + t.gap();
        const qreal wide = std::max<qreal>(0, width() - left - t.gapTight());
        const qreal top = (height() - first.lineHeight - quiet.lineHeight) / 2.0;
        const QFont titleFont = t.font(TextRole::Label);
        p.setFont(titleFont);
        p.setPen(t.text());
        p.drawText(QRectF(left, top, wide, first.lineHeight), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(titleFont).elidedText(text(), Qt::ElideRight, int(wide)));
        const QFont quietFont = t.font(TextRole::Small);
        p.setFont(quietFont);
        p.setPen(t.muted());
        p.drawText(QRectF(left, top + first.lineHeight, wide, quiet.lineHeight), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(quietFont).elidedText(second_, Qt::ElideRight, int(wide)));
    }

    // Enter runs the row, as a click does.
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            click();
            return;
        }
        QAbstractButton::keyPressEvent(event);
    }

private:
    QString second_;
};

// The place a plan image is dropped to start a project with it: a dashed frame with an icon and two lines.
// It lights up while a picture is held over the home screen.
class DropArea : public QWidget {
public:
    explicit DropArea(QWidget* parent) : QWidget(parent)
    {
        const Theme& t = Theme::instance();
        setFixedHeight(t.unit() * 24);
        setToolTip(QObject::tr("Drop a plan image from the file explorer here. Plynth asks for the project's name and "
                               "place, then opens it with the image as the plan of floor 1"));
    }

    // Shows or ends the look of a picture held over the page.
    void setActive(bool active)
    {
        if (active_ == active)
            return;
        active_ = active;
        update();
    }

protected:
    // Paints the dashed frame, the icon and the two lines, centred.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.setPen(QPen(active_ ? t.accent() : t.line(), active_ ? qreal(t.focusRing()) : 1.0, Qt::DashLine));
        p.setBrush(active_ ? t.selection() : t.panel());
        p.drawRoundedRect(frame, t.radiusCard(), t.radiusCard());

        const TextStyle& first = t.textStyle(TextRole::Label);
        const TextStyle& quiet = t.textStyle(TextRole::Small);
        const int side = t.iconSize();
        const qreal top = (height() - side - t.gapTight() - first.lineHeight - quiet.lineHeight) / 2.0;
        const QPixmap mark = iconPixmap("plan", side, active_ ? t.accent() : t.muted(), devicePixelRatioF());
        p.drawPixmap(QPointF((width() - side) / 2.0, top), mark);
        p.setFont(t.font(TextRole::Label));
        p.setPen(t.text());
        p.drawText(QRectF(0, top + side + t.gapTight(), width(), first.lineHeight), Qt::AlignHCenter | Qt::AlignVCenter,
                   active_ ? QObject::tr("Drop to start a project") : QObject::tr("Drop a plan image here"));
        p.setFont(t.font(TextRole::Small));
        p.setPen(t.muted());
        p.drawText(QRectF(0, top + side + t.gapTight() + first.lineHeight, width(), quiet.lineHeight),
                   Qt::AlignHCenter | Qt::AlignVCenter, QObject::tr("It becomes the plan of floor 1 in a new project"));
    }

private:
    bool active_ = false;
};

// The first picture file in what is being dragged, or nothing when there is none Plynth can read.
QString draggedImage(const QMimeData* data)
{
    if (data == nullptr || !data->hasUrls())
        return QString();
    const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    for (const QUrl& url : data->urls()) {
        if (!url.isLocalFile())
            continue;
        const QFileInfo info(url.toLocalFile());
        if (info.isFile() && formats.contains(info.suffix().toLower().toLatin1()))
            return info.absoluteFilePath();
    }
    return QString();
}

}

// Builds the main column and the right column. Nothing is filled until refresh.
HomeScreen::HomeScreen(LibraryHost& host, QWidget* parent) : QWidget(parent), host_(host)
{
    setAcceptDrops(true);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(buildMain(), 1);
    auto* edge = new QFrame(this);
    edge->setFixedWidth(1);
    Theme::setRole(edge, Role::Divider);
    row->addWidget(edge);
    row->addWidget(buildSide());
    setFocusProxy(create_);
    connect(&host_, &LibraryHost::recentChanged, this, &HomeScreen::refresh);
    connect(&host_, &LibraryHost::libraryChanged, this, &HomeScreen::refresh);
    refresh();
}

// Paints the Ground background.
void HomeScreen::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::instance().ground());
}

// Enter presses the button that has the keyboard. With the keyboard on nothing in particular it starts a new
// project, the main action. The search box keeps its own Enter.
void HomeScreen::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        QWidget* at = focusWidget();
        if (auto* button = qobject_cast<QAbstractButton*>(at)) {
            button->click();
            return;
        }
        if (qobject_cast<QLineEdit*>(at) == nullptr) {
            emit newProjectRequested();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

// Lays the cards out again when the main column gets wider or narrower.
bool HomeScreen::eventFilter(QObject* watched, QEvent* event)
{
    if (mainScroll_ != nullptr && watched == mainScroll_->viewport() && event->type() == QEvent::Resize &&
        cardColumns() != shownColumns_)
        placeCards();
    return QWidget::eventFilter(watched, event);
}

// Takes a picture file held over the page and lights the drop area.
void HomeScreen::dragEnterEvent(QDragEnterEvent* event)
{
    if (draggedImage(event->mimeData()).isEmpty()) {
        event->ignore();
        return;
    }
    static_cast<DropArea*>(dropArea_)->setActive(true);
    event->acceptProposedAction();
}

// Ends the lit look when the picture leaves the page.
void HomeScreen::dragLeaveEvent(QDragLeaveEvent* event)
{
    static_cast<DropArea*>(dropArea_)->setActive(false);
    QWidget::dragLeaveEvent(event);
}

// Starts a new project with the dropped picture, the way a sample plan does. The request goes out after the
// drop has ended, so the file explorer is not held while the New project dialog is open.
void HomeScreen::dropEvent(QDropEvent* event)
{
    static_cast<DropArea*>(dropArea_)->setActive(false);
    const QString file = draggedImage(event->mimeData());
    if (file.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    QTimer::singleShot(0, this, [this, file]() { emit openSampleRequested(file); });
}

// The main column: the heading with its line, the two buttons, the drop area and the recent projects as cards
// under their search box. The whole column scrolls when the window is short.
QWidget* HomeScreen::buildMain()
{
    const Theme& t = Theme::instance();
    mainScroll_ = plainScroll(this);
    auto* page = new QWidget(mainScroll_);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(t.pagePadding(), t.pagePadding(), t.pagePadding(), t.pagePadding());
    column->setSpacing(t.gapWide());

    auto* titles = new QVBoxLayout();
    titles->setSpacing(t.unit());
    titles->addWidget(roleLabel(tr("Start a project"), TextRole::Display, page));
    auto* line = new ElideLabel(tr("Open a recent project, drop a floor plan image or begin with a sample."), page);
    t.setText(line, TextRole::Body);
    Theme::setRole(line, Role::Hint);
    line->setToolTip(line->text());
    titles->addWidget(line);
    column->addLayout(titles);

    auto* actions = new QHBoxLayout();
    actions->setSpacing(t.gapTight());
    create_ = roleButton(tr("New project"), Role::Primary,
                         tr("Name a new project, choose where it goes and create it (Ctrl+N)"), page);
    connect(create_, &QPushButton::clicked, this, &HomeScreen::newProjectRequested);
    actions->addWidget(create_);
    open_ = roleButton(tr("Open project"), Role::Secondary, tr("Open a project folder (Ctrl+O)"), page);
    connect(open_, &QPushButton::clicked, this, &HomeScreen::openProjectRequested);
    actions->addWidget(open_);
    back_ = roleButton(QString(), Role::Ghost, tr("Go back to the project that is open"), page);
    back_->hide();
    connect(back_, &QPushButton::clicked, this, &HomeScreen::backRequested);
    actions->addWidget(back_);
    actions->addStretch(1);
    column->addLayout(actions);

    dropArea_ = new DropArea(page);
    column->addWidget(dropArea_);
    column->addSpacing(t.gapTight());

    auto* head = new QHBoxLayout();
    head->setSpacing(t.gapWide());
    head->addWidget(roleLabel(tr("Recent projects"), TextRole::Caption, page));
    head->addStretch(1);
    search_ = new QLineEdit(page);
    search_->setPlaceholderText(tr("Search projects"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icon("search"), QLineEdit::LeadingPosition);
    search_->setMaximumWidth(t.cardMinWidth());
    search_->setToolTip(tr("Type part of a project name or folder to filter the list"));
    connect(search_, &QLineEdit::textChanged, this, &HomeScreen::fillRecent);
    head->addWidget(search_, 1);
    column->addLayout(head);

    recentBody_ = new QWidget(page);
    recentGrid_ = new QGridLayout(recentBody_);
    recentGrid_->setContentsMargins(0, 0, 0, 0);
    recentGrid_->setSpacing(t.gapWide());
    column->addWidget(recentBody_);
    column->addStretch(1);

    mainScroll_->setWidget(page);
    mainScroll_->viewport()->installEventFilter(this);
    return mainScroll_;
}

// The right column: the samples and the help pages in a part that scrolls, and under a line the setup state
// with Fix, the projects folder and the version, which stay at the bottom.
QWidget* HomeScreen::buildSide()
{
    const Theme& t = Theme::instance();
    auto* side = new QFrame(this);
    Theme::setRole(side, Role::Toolbar);
    side->setFixedWidth(t.cardMinWidth() + 2 * t.pagePadding());
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    QScrollArea* scroll = plainScroll(side);
    auto* lists = new QWidget(scroll);
    auto* listColumn = new QVBoxLayout(lists);
    listColumn->setContentsMargins(t.gapWide(), t.pagePadding(), t.gapWide(), t.gapWide());
    listColumn->setSpacing(t.sectionGap());
    samplesBox_ = new QWidget(lists);
    samplesColumn_ = new QVBoxLayout(samplesBox_);
    samplesColumn_->setContentsMargins(0, 0, 0, 0);
    samplesColumn_->setSpacing(t.unit());
    listColumn->addWidget(samplesBox_);
    helpBox_ = new QWidget(lists);
    helpColumn_ = new QVBoxLayout(helpBox_);
    helpColumn_->setContentsMargins(t.gapTight(), 0, t.gapTight(), 0);
    helpColumn_->setSpacing(t.gapTight());
    listColumn->addWidget(helpBox_);
    listColumn->addStretch(1);
    scroll->setWidget(lists);
    column->addWidget(scroll, 1);

    auto* edge = new QFrame(side);
    edge->setFixedHeight(1);
    Theme::setRole(edge, Role::Divider);
    column->addWidget(edge);

    auto* foot = new QVBoxLayout();
    foot->setContentsMargins(t.sectionGap(), t.gapWide(), t.sectionGap(), t.gapWide());
    foot->setSpacing(t.unit());
    auto* state = new QHBoxLayout();
    state->setSpacing(t.gapTight());
    setupMark_ = new QLabel(side);
    setupMark_->setFixedSize(t.iconSizeSmall(), t.iconSizeSmall());
    state->addWidget(setupMark_);
    setupStatus_ = new ElideLabel(side);
    t.setText(setupStatus_, TextRole::Label);
    state->addWidget(setupStatus_, 1);
    setupFix_ = roleButton(tr("Fix"), Role::Secondary, tr("Open the setup check"), side);
    QSizePolicy keep = setupFix_->sizePolicy();
    keep.setRetainSizeWhenHidden(true);
    setupFix_->setSizePolicy(keep);
    connect(setupFix_, &QPushButton::clicked, this, &HomeScreen::setupRequested);
    state->addWidget(setupFix_);
    foot->addLayout(state);
    setupPath_ = new ElideLabel(side);
    t.setText(setupPath_, TextRole::Mono);
    Theme::setRole(setupPath_, Role::Hint);
    setupPath_->hide();
    foot->addWidget(setupPath_);
    foot->addSpacing(t.gapTight());

    foot->addWidget(roleLabel(tr("Projects folder"), TextRole::Caption, side));
    projectsLink_ = new QPushButton(side);
    Theme::setRole(projectsLink_, Role::Link);
    projectsLink_->setFont(t.font(TextRole::Mono));
    projectsLink_->setCursor(Qt::PointingHandCursor);
    projectsLink_->setAutoDefault(false);
    connect(projectsLink_, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(host_.projectsFolder()));
    });
    foot->addWidget(projectsLink_);
    foot->addSpacing(t.gapTight());

    versionLabel_ = roleLabel(tr("Plynth %1").arg(QString::fromUtf8(plynth::version().data(),
                                                                    static_cast<qsizetype>(plynth::version().size()))),
                              TextRole::Mono, side);
    Theme::setRole(versionLabel_, Role::Hint);
    versionLabel_->setToolTip(tr("The version of Plynth that is running"));
    foot->addWidget(versionLabel_);
    column->addLayout(foot);
    return side;
}

// Reads everything shown from the settings and the setup check.
void HomeScreen::refresh()
{
    fillSide();
    fillRecent();
}

// Fills only the recent list again.
void HomeScreen::refreshRecent()
{
    fillRecent();
}

// Gives each sample row its picture: kept ones at once, the others after a worker has read and shrunk them
// for this screen's pixel ratio.
void HomeScreen::loadSampleIcons()
{
    const qreal ratio = devicePixelRatioF();
    const QSize box = rowPictureSize();
    const QSize pixels = box * ratio;
    const auto stamp = [](const QString& file) {
        const QFileInfo info(file);
        return file + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|') +
               QString::number(info.lastModified().toMSecsSinceEpoch());
    };
    QStringList wanted;
    for (auto it = sampleLinks_.begin(); it != sampleLinks_.end();) {
        if (it.value().isNull()) {
            it = sampleLinks_.erase(it);
            continue;
        }
        const auto kept = sampleIcons_.constFind(stamp(it.key()));
        if (kept != sampleIcons_.constEnd()) {
            if (!kept->isNull()) {
                QPixmap picture = QPixmap::fromImage(*kept);
                picture.setDevicePixelRatio(ratio);
                it.value()->setIcon(QIcon(picture));
                it.value()->setIconSize(box);
                it.value()->update();
            }
            it = sampleLinks_.erase(it);
            continue;
        }
        if (!wanted.contains(it.key()))
            wanted.append(it.key());
        ++it;
    }
    if (wanted.isEmpty() || (sampleTask_ != nullptr && sampleTask_->running()))
        return;
    if (sampleTask_ == nullptr) {
        sampleTask_ = new BackgroundTask(nullptr, tr("Read sample pictures"), this);
        connect(sampleTask_, &BackgroundTask::finished, this, [this](const QVariant& result, bool cancelled) {
            const QVariantMap found = result.toMap();
            for (auto it = found.cbegin(); it != found.cend(); ++it)
                sampleIcons_.insert(it.key(), it.value().value<QImage>());
            if (!cancelled && !found.isEmpty())
                loadSampleIcons();
        });
    }
    sampleTask_->start([wanted, pixels, stamp](std::stop_token stop, const std::function<void(const QString&, int)>&) {
        QVariantMap found;
        for (const QString& file : wanted) {
            if (stop.stop_requested())
                break;
            const QImage image(file);
            found.insert(stamp(file), QVariant::fromValue(
                                          image.isNull() ? QImage()
                                                         : image.scaled(pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        }
        return QVariant(found);
    });
}

// Names the open project and shows or hides the way back to it.
void HomeScreen::setOpenProject(const QString& name)
{
    back_->setText(tr("Back to %1").arg(name));
    back_->setVisible(!name.isEmpty());
}

// Fills the sample rows, the help links, the setup line and the projects folder.
void HomeScreen::fillSide()
{
    const Theme& t = Theme::instance();
    const auto clear = [](QVBoxLayout* column) {
        while (QLayoutItem* item = column->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
    };
    clear(helpColumn_);
    clear(samplesColumn_);
    sampleLinks_.clear();
    sideStops_.clear();

    // A section title in the samples column, set in from the edge like the text of the rows, with a clear gap
    // above every title but the first.
    const auto startSection = [this, &t](const QString& title) {
        if (samplesColumn_->count() > 0)
            samplesColumn_->addSpacing(t.sectionGap() - t.unit());
        QLabel* label = roleLabel(title, TextRole::Caption, samplesBox_);
        label->setContentsMargins(t.gapTight(), 0, t.gapTight(), t.unit());
        samplesColumn_->addWidget(label);
    };
    const std::filesystem::path sampleRoot = plynth::resourceFolder(plynth::ResourceKind::Samples);
    const plynth::SamplesRead index = sampleRoot.empty() ? plynth::SamplesRead{} : plynth::readSamples(sampleRoot);
    if (index.status.ok() && !index.index.projects.empty()) {
        startSection(tr("Sample projects"));
        for (const plynth::SampleProject& project : index.index.projects) {
            const QString about = fromCore(project.description);
            auto* row = new ThumbRow(fromCore(project.name), about, samplesBox_);
            row->setToolTip(plainToolTip(tr("Open a copy of this sample project that you can change. %1").arg(about)));
            samplesColumn_->addWidget(row);
            sideStops_.append(row);
            const std::filesystem::path planImage = plynth::samplePlanImage(sampleRoot, project);
            // The picture is read and shrunk on a worker; the row gets it when it is ready.
            const QString pictureFile = QString::fromStdWString(
                (planImage.empty() ? sampleRoot / plynth::pathFromUtf8(project.image) : planImage).wstring());
            sampleLinks_.insert(pictureFile, row);
            const QString id = fromCore(project.id);
            connect(row, &QAbstractButton::clicked, this, [this, id]() { emit openSampleProjectRequested(id); });
        }
    }
    const QString samples = samplePlansFolder();
    if (!samples.isEmpty()) {
        const QFileInfoList images = QDir(samples).entryInfoList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
        if (!images.isEmpty())
            startSection(tr("Sample plans"));
        for (const QFileInfo& image : images) {
            auto* row = new ThumbRow(image.completeBaseName(), tr("Plan image"), samplesBox_);
            row->setToolTip(tr("Start a new project with this sample as the plan image of floor 1"));
            samplesColumn_->addWidget(row);
            sideStops_.append(row);
            const QString file = image.absoluteFilePath();
            sampleLinks_.insert(file, row);
            connect(row, &QAbstractButton::clicked, this, [this, file]() { emit openSampleRequested(file); });
        }
    }
    samplesBox_->setVisible(samplesColumn_->count() > 0);
    loadSampleIcons();

    const std::filesystem::path docs = plynth::resourceFolder(plynth::ResourceKind::Docs);
    if (!docs.empty()) {
        bool any = false;
        for (const plynth::HelpPageEntry& page : plynth::helpPages()) {
            if (!page.listed || page.kind != plynth::HelpPageKind::File || page.id == "generators")
                continue;
            std::error_code ec;
            if (!std::filesystem::is_regular_file(docs / plynth::pathFromUtf8(page.file), ec))
                continue;
            if (!any) {
                helpColumn_->addWidget(roleLabel(tr("Help"), TextRole::Caption, helpBox_));
                any = true;
            }
            const QString id = fromCore(page.id);
            QPushButton* link = roleButton(fromCore(page.title), Role::Link, tr("Open this help page in the Help window"), helpBox_);
            link->setCursor(Qt::PointingHandCursor);
            helpColumn_->addWidget(link);
            sideStops_.append(link);
            connect(link, &QPushButton::clicked, this, [this, id]() { emit helpPageRequested(id); });
        }
    }
    helpBox_->setVisible(helpColumn_->count() > 0);

    const plynth::SetupReport quick = plynth::quickSetupCheck(host_.settings(), host_.settingsExisted(), appGraphics());
    QString problem;
    QString problemPath;
    QString problemDetail;
    for (const plynth::SetupItem& item : quick.items) {
        if (item.state == plynth::CheckState::Missing || item.state == plynth::CheckState::TooOld ||
            (item.state == plynth::CheckState::NeedsAttention && item.required)) {
            problem = tr("%1 needs attention.").arg(fromCore(item.name));
            problemPath = QDir::toNativeSeparators(QString::fromStdWString(item.path.wstring()));
            problemDetail = fromCore(item.detail);
            break;
        }
    }
    const bool attention = !problem.isEmpty() || quick.firstRun;
    if (problem.isEmpty() && quick.firstRun)
        problem = tr("Setup has not been checked yet.");
    const Tone tone = attention ? Tone::Warning : Tone::Success;
    setupMark_->setPixmap(iconPixmap(attention ? "warning" : "check", t.iconSizeSmall(), t.tone(tone), devicePixelRatioF()));
    setupStatus_->setText(attention ? problem : tr("Setup is ready."));
    Theme::setTone(setupStatus_, attention ? Tone::Warning : Tone::Neutral);
    setupStatus_->setToolTip(problemDetail.isEmpty() ? tr("Whether Blender, the library folder and the add-ons are ready")
                                                     : plainToolTip(problemDetail));
    setupPath_->setText(problemPath);
    setupPath_->setToolTip(plainToolTip(problemPath));
    setupPath_->setVisible(!problemPath.isEmpty());
    setupFix_->setVisible(attention);
    const QString folder = QDir::toNativeSeparators(host_.projectsFolder());
    const QString unreachable = host_.unreachableProjectsFolder();
    const QString shown = unreachable.isEmpty() ? folder : tr("%1 (not reachable)").arg(unreachable);
    const int room = t.cardMinWidth() + 2 * t.pagePadding() - 2 * t.sectionGap();
    projectsLink_->setText(QFontMetrics(projectsLink_->font()).elidedText(shown, Qt::ElideMiddle, room));
    projectsLink_->setToolTip(unreachable.isEmpty()
                                  ? tr("Open the folder where new projects go: %1").arg(folder)
                                  : tr("The projects folder %1 cannot be reached now, so new projects go to %2. "
                                       "Unlock or connect its drive, or pick another folder in the setup check")
                                        .arg(unreachable, folder));
}

// How many cards fit side by side in the main column: as many of the smallest card as its width holds.
int HomeScreen::cardColumns() const
{
    const Theme& t = Theme::instance();
    const int room = mainScroll_->viewport()->width() - 2 * t.pagePadding();
    return std::max(1, (room + t.gapWide()) / (t.cardMinWidth() + t.gapWide()));
}

// Puts the cards in rows of equal columns. Columns a short last row leaves free keep their width, so a card
// never stretches across the page. The empty note takes the whole row.
void HomeScreen::placeCards()
{
    while (QLayoutItem* item = recentGrid_->takeAt(0))
        delete item;
    const int columns = cardColumns();
    for (int c = 0; c < std::max(columns, shownColumns_); ++c)
        recentGrid_->setColumnStretch(c, c < columns ? 1 : 0);
    shownColumns_ = columns;
    const int count = static_cast<int>(cards_.size());
    if (count == 1 && qobject_cast<EmptyState*>(cards_.front()) != nullptr) {
        recentGrid_->addWidget(cards_.front(), 0, 0, 1, columns);
        return;
    }
    for (int i = 0; i < count; ++i)
        recentGrid_->addWidget(cards_.at(i), i / columns, i % columns);
    for (int c = count; c < columns; ++c)
        recentGrid_->addItem(new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum), 0, c);
}

// Sets the Tab order to the reading order: the buttons, the search box, each card with its own buttons, then
// the right column from the samples down to the projects folder.
void HomeScreen::chainTabOrder()
{
    QList<QWidget*> stops{create_, open_, back_, search_};
    for (QWidget* card : std::as_const(cards_)) {
        if (card->focusPolicy() != Qt::NoFocus)
            stops.append(card);
        for (QPushButton* button : card->findChildren<QPushButton*>())
            stops.append(button);
    }
    stops.append(sideStops_);
    stops.append(setupFix_);
    stops.append(projectsLink_);
    for (qsizetype i = 1; i < stops.size(); ++i)
        QWidget::setTabOrder(stops.at(i - 1), stops.at(i));
}

// Fills the recent cards, filtered by the search text. Folders that are gone show as missing.
void HomeScreen::fillRecent()
{
    const Theme& t = Theme::instance();
    while (QLayoutItem* item = recentGrid_->takeAt(0))
        delete item;
    for (QWidget* card : std::as_const(cards_)) {
        card->hide();
        card->deleteLater();
    }
    cards_.clear();
    const QString filter = search_->text().trimmed();
    const int pictureSide = t.cardMinWidth() + t.pagePadding();
    QStringList missingThumbs;
    for (const plynth::RecentProject& recent : host_.settings().recentProjects) {
        const QString folder = QString::fromStdWString(recent.path.wstring());
        const QString name = fromCore(recent.name);
        if (!filter.isEmpty() && !name.contains(filter, Qt::CaseInsensitive) && !folder.contains(filter, Qt::CaseInsensitive))
            continue;
        const LibraryHost::FolderReach reach = LibraryHost::reach(recent.path);
        const bool missing = reach != LibraryHost::FolderReach::Here;
        const bool unreachable = reach == LibraryHost::FolderReach::NotReachable;
        QPixmap picture;
        if (!missing) {
            picture = AssetPreview::loadPixmap(QString::fromStdWString(plynth::recentThumbnailPath(recent.path).wstring()),
                                               pictureSide, devicePixelRatioF());
            if (picture.isNull() && !triedThumbs_.contains(folder)) {
                triedThumbs_.insert(folder);
                missingThumbs << folder;
            }
        }
        const std::string_view emptyIcon = missing ? std::string_view("warning") : std::string_view("plan");
        auto* card = new ProjectCard(picture, emptyIcon,
                                     unreachable ? tr("Not reachable") : missing ? tr("Missing") : tr("No preview"),
                                     !missing, recentBody_);
        card->setToolTip(plainToolTip(unreachable ? tr("This project folder cannot be reached now. Unlock or connect "
                                                       "its drive, or remove it from the list")
                                      : missing   ? tr("This project folder is gone. Remove it from the list")
                                                  : tr("Open %1").arg(name)));
        card->setAccessibleName(name);
        QVBoxLayout* texts = card->column();

        ElideLabel* title = cardLabel(name, TextRole::Heading, card);
        if (missing)
            Theme::setRole(title, Role::Hint);
        texts->addWidget(title);
        ElideLabel* when = cardLabel(missing ? (unreachable ? tr("Folder not reachable") : tr("Folder not found"))
                                             : tr("Opened %1").arg(whenText(recent.lastOpened)),
                                     TextRole::Small, card);
        if (missing)
            Theme::setTone(when, Tone::Warning);
        texts->addWidget(when);
        ElideLabel* path = cardLabel(QDir::toNativeSeparators(folder), TextRole::Mono, card);
        Theme::setRole(path, Role::Hint);
        texts->addWidget(path);

        // Remove sits bottom left and Show folder bottom right; opening is the card itself.
        auto* buttons = new QHBoxLayout();
        buttons->setContentsMargins(0, t.unit(), 0, 0);
        buttons->setSpacing(t.gapTight());
        QPushButton* remove = roleButton(tr("Remove"), Role::Ghost,
                                         tr("Take this project off the list. Nothing on disk is deleted"), card);
        const std::filesystem::path path2 = recent.path;
        connect(remove, &QPushButton::clicked, this, [this, path2]() { host_.forgetProject(path2); });
        buttons->addWidget(remove);
        buttons->addStretch(1);
        if (!missing) {
            QPushButton* show = roleButton(tr("Show folder"), Role::Ghost,
                                           tr("Open the project folder in the file explorer"), card);
            connect(show, &QPushButton::clicked, this, [folder]() { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
            buttons->addWidget(show);
            connect(card, &QAbstractButton::clicked, this, [this, folder]() { emit openRecentRequested(folder); });
        }
        texts->addLayout(buttons);
        cards_.append(card);
    }
    if (!missingThumbs.isEmpty()) {
        // Reading each project and its full plan image is slow, so the pictures are drawn on a worker thread.
        if (thumbTask_ == nullptr)
            thumbTask_ = new BackgroundTask(nullptr, tr("Recent project pictures"), this);
        if (!thumbTask_->running()) {
            connect(
                thumbTask_, &BackgroundTask::finished, this,
                [this](const QVariant& made, bool cancelled) {
                    if (!cancelled && made.toBool())
                        fillRecent();
                },
                Qt::SingleShotConnection);
            thumbTask_->start([missingThumbs](std::stop_token stop, const std::function<void(const QString&, int)>&) {
                bool made = false;
                for (const QString& folder : missingThumbs) {
                    if (stop.stop_requested())
                        break;
                    made = writeRecentThumbnail(std::filesystem::path(folder.toStdWString())) || made;
                }
                return QVariant(made);
            });
        } else {
            // Tried again on the next fill, after the running pictures are done.
            for (const QString& folder : std::as_const(missingThumbs))
                triedThumbs_.remove(folder);
        }
    }
    if (cards_.isEmpty()) {
        const bool none = host_.settings().recentProjects.empty();
        auto* note = new EmptyState(none ? std::string_view("plan") : std::string_view("search"),
                                    none ? tr("Projects you open or save show up here.") : tr("No project matches the search."),
                                    recentBody_);
        QPushButton* action = note->setAction(none ? tr("New project") : tr("Clear search"), Role::Secondary);
        action->setAutoDefault(false);
        if (none) {
            action->setToolTip(tr("Name a new project, choose where it goes and create it (Ctrl+N)"));
            connect(action, &QPushButton::clicked, this, &HomeScreen::newProjectRequested);
        } else {
            action->setToolTip(tr("Show every recent project again"));
            connect(action, &QPushButton::clicked, search_, &QLineEdit::clear);
        }
        cards_.append(note);
    }
    placeCards();
    for (QWidget* card : std::as_const(cards_))
        card->show();
    chainTabOrder();
}

}
