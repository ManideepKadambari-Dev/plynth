#include "HelpWindow.h"

#include "AboutPage.h"
#include "CenterColumn.h"

#include <plynth/core/ProjectFiles.h>

#include <QDesktopServices>
#include <QFile>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMargins>
#include <QMetaObject>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace plynth::guide {

namespace {

constexpr int kPageIndex = 0;
constexpr int kResultsIndex = 1;
constexpr int kAboutIndex = 2;
constexpr int kSnippetRole = Qt::UserRole + 2;

// Text from core as a Qt string.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A Qt string as UTF-8 for core.
std::string toCore(const QString& text)
{
    const QByteArray bytes = text.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

// A search snippet without the Markdown marks for bold, code and list items, as a reader sees the text.
QString plainSnippet(QString text)
{
    text.remove(QStringLiteral("**"));
    text.remove(QLatin1Char('`'));
    if (text.startsWith(QStringLiteral("- ")))
        text.remove(0, 2);
    return text.trimmed();
}

// A quiet button with its tooltip.
QPushButton* navButton(const QString& text, const QString& tip, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setToolTip(tip);
    setGuideRole(button, "ghost");
    return button;
}

// The page view. It keeps the text at the reading width by growing its side margins on a wide window, so the
// scroll bar stays at the edge of the window.
class PageView : public QTextBrowser {
public:
    PageView(int measure, int padding, QWidget* parent) : QTextBrowser(parent), measure_(measure), padding_(padding) {}

protected:
    // Sets the side margins for the new width before the text is laid out. The event is the viewport's, which
    // the margins resize, so the margins come from the view's own width and are only set when they change.
    void resizeEvent(QResizeEvent* event) override
    {
        const int extra = measure_ > 0 ? (width() - measure_ - 2 * padding_) / 2 : 0;
        const int side = std::max(0, extra);
        if (viewportMargins() != QMargins(side, 0, side, 0)) setViewportMargins(side, 0, side, 0);
        QTextBrowser::resizeEvent(event);
    }

private:
    int measure_ = 0;
    int padding_ = 0;
};

// Draws a search hit: the page and heading in the label font, the matching line below in small muted text.
class ResultDelegate : public QStyledItemDelegate {
public:
    ResultDelegate(const GuideStyle& style, QObject* parent) : QStyledItemDelegate(parent), s_(style) {}

    // Paints one row, with a soft fill when it is hovered or current.
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const int half = s_.unit / 2;
        const QRect box = option.rect.adjusted(0, half, 0, -half);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        if (selected || hovered) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(selected ? s_.raised : s_.hover);
            painter->drawRoundedRect(box, s_.radiusControl, s_.radiusControl);
        }
        const QFontMetrics labelMetrics(s_.label);
        const QFontMetrics snippetMetrics(s_.smallText);
        const int left = box.left() + s_.gapTight;
        const int width = std::max(0, box.width() - 2 * s_.gapTight);
        const int top = box.top() + std::max(0, (box.height() - labelMetrics.height() - snippetMetrics.height()) / 2);
        painter->setFont(s_.label);
        painter->setPen(selected ? s_.accent : s_.text);
        painter->drawText(QRect(left, top, width, labelMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          labelMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, width));
        painter->setFont(s_.smallText);
        painter->setPen(s_.muted);
        painter->drawText(QRect(left, top + labelMetrics.height(), width, snippetMetrics.height()),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          snippetMetrics.elidedText(index.data(kSnippetRole).toString(), Qt::ElideRight, width));
        painter->restore();
    }

    // Two lines of text with the padding of a row.
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override
    {
        const int lines = QFontMetrics(s_.label).height() + QFontMetrics(s_.smallText).height();
        return QSize(0, lines + s_.gapTight + s_.unit);
    }

private:
    GuideStyle s_;
};

}

// Lays out the contents column on the left and the page on the right.
HelpWindow::HelpWindow(const GuideStyle& style, const std::filesystem::path& docs,
                       const std::filesystem::path& licenses, const QPixmap& logo, QWidget* parent)
    : QWidget(parent, Qt::Window), style_(style), docs_(docs), licenses_(licenses)
{
    setObjectName(QStringLiteral("guideRoot"));
    setWindowTitle(tr("Plynth help"));
    setStyleSheet(guideRowsStyleSheet(style));
    setFont(style.body);
    if (style.canvas.isValid()) {
        QPalette windowPalette = palette();
        windowPalette.setColor(QPalette::Window, style.canvas);
        setPalette(windowPalette);
        setAutoFillBackground(true);
    }

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* left = new QWidget(this);
    left->setAttribute(Qt::WA_StyledBackground, true);
    setGuideRole(left, "toolbar");
    if (style.listWidth > 0) left->setFixedWidth(style.listWidth);
    auto* leftColumn = new QVBoxLayout(left);
    leftColumn->setContentsMargins(style.panelPadding, style.panelPadding, style.panelPadding, style.panelPadding);
    leftColumn->setSpacing(style.gap);

    search_ = new QLineEdit(left);
    search_->setPlaceholderText(tr("Search help"));
    search_->setToolTip(tr("Type words to find them in every help page (Ctrl+F or / to come here, Esc to clear)"));
    search_->setClearButtonEnabled(true);
    if (!style.searchIcon.isNull()) search_->addAction(style.searchIcon, QLineEdit::LeadingPosition);
    leftColumn->addWidget(search_);

    auto* contents = new QLabel(tr("Contents"), left);
    setGuideText(contents, style.caption, "caption");
    leftColumn->addWidget(contents);

    pages_ = new QListWidget(left);
    pages_->setObjectName(QStringLiteral("guideRows"));
    pages_->setToolTip(tr("The help pages. Click one, or press Enter on it, to read it"));
    pages_->setFont(style.label);
    pages_->setTextElideMode(Qt::ElideRight);
    pages_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pages_->setUniformItemSizes(true);
    pages_->viewport()->setMouseTracking(true);
    const QSize rowSize(0, style.rowHeight);
    for (const plynth::HelpSection section : {plynth::HelpSection::UsingPlynth, plynth::HelpSection::ForDevelopers}) {
        QListWidgetItem* groupTitle = nullptr;
        for (const plynth::HelpPageEntry& entry : plynth::helpPages()) {
            if (!entry.listed || entry.section != section) continue;
            if (entry.kind == plynth::HelpPageKind::File) {
                std::error_code ec;
                if (docs_.empty() || !std::filesystem::is_regular_file(docs_ / plynth::pathFromUtf8(entry.file), ec)) continue;
            }
            if (!groupTitle) {
                groupTitle = new QListWidgetItem(fromCore(std::string(plynth::helpSectionTitle(section))), pages_);
                groupTitle->setFlags(Qt::NoItemFlags);
                groupTitle->setFont(style.caption);
                groupTitle->setSizeHint(rowSize);
            }
            auto* item = new QListWidgetItem(fromCore(entry.title), pages_);
            item->setData(Qt::UserRole, fromCore(entry.id));
            item->setSizeHint(rowSize);
        }
    }
    leftColumn->addWidget(pages_, 1);
    root->addWidget(left);

    auto* verticalRule = new QWidget(this);
    verticalRule->setAttribute(Qt::WA_StyledBackground, true);
    verticalRule->setFixedWidth(1);
    setGuideRole(verticalRule, "divider");
    root->addWidget(verticalRule);

    auto* right = new QWidget(this);
    auto* rightColumn = new QVBoxLayout(right);
    rightColumn->setContentsMargins(0, 0, 0, 0);
    rightColumn->setSpacing(0);

    auto* bar = new QWidget;
    auto* barRow = new QHBoxLayout(bar);
    barRow->setContentsMargins(style.pagePadding, 0, style.pagePadding, 0);
    barRow->setSpacing(style.gapTight);
    back_ = navButton(tr("Back"), tr("Go back to the page you saw before (Alt+Left)"), bar);
    forward_ = navButton(tr("Forward"), tr("Go forward again (Alt+Right)"), bar);
    back_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    forward_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    title_ = new QLabel(bar);
    title_->setToolTip(tr("The page you are reading"));
    setGuideText(title_, style.title);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    barRow->addWidget(back_);
    barRow->addWidget(forward_);
    barRow->addSpacing(style.gapTight);
    barRow->addWidget(title_, 1);
    auto* header = new CenterColumn(bar, style.measure > 0 ? style.measure + 2 * style.pagePadding : 0, right);
    header->setFixedHeight(style.controlHeight + 2 * style.gap);
    rightColumn->addWidget(header);

    auto* horizontalRule = new QWidget(right);
    horizontalRule->setAttribute(Qt::WA_StyledBackground, true);
    horizontalRule->setFixedHeight(1);
    setGuideRole(horizontalRule, "divider");
    rightColumn->addWidget(horizontalRule);

    stack_ = new QStackedWidget(right);
    auto* view = new PageView(style.measure, style.pagePadding, stack_);
    page_ = view;
    page_->setObjectName(QStringLiteral("helpPage"));
    page_->setToolTip(tr("The help page. Links to other pages open here, web links in your browser"));
    page_->setOpenLinks(false);
    page_->setOpenExternalLinks(false);
    QPalette pagePalette = page_->palette();
    if (style.accent.isValid()) {
        pagePalette.setColor(QPalette::Link, style.accent);
        pagePalette.setColor(QPalette::LinkVisited, style.accent);
        page_->setPalette(pagePalette);
    }
    page_->document()->setDefaultFont(style.reading);
    page_->document()->setDocumentMargin(style.pagePadding);

    waiting_ = new QTextDocument(this);
    waiting_->setDefaultFont(style.reading);
    waiting_->setDocumentMargin(style.pagePadding);
    waiting_->setPlainText(tr("Opening the page."));
    if (style.muted.isValid()) {
        QTextCharFormat quiet;
        quiet.setForeground(style.muted);
        QTextCursor all(waiting_);
        all.select(QTextCursor::Document);
        all.mergeCharFormat(quiet);
    }
    renderPool_.setMaxThreadCount(2);

    auto* resultsBox = new QWidget;
    auto* resultsColumn = new QVBoxLayout(resultsBox);
    resultsColumn->setContentsMargins(style.pagePadding, style.gapWide, style.pagePadding, style.gapWide);
    resultsColumn->setSpacing(style.gap);
    results_ = new QListWidget(resultsBox);
    results_->setObjectName(QStringLiteral("guideRows"));
    results_->setToolTip(tr("Every place the words appear, headings first. Click one to open the page there"));
    results_->setItemDelegate(new ResultDelegate(style, results_));
    results_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    results_->viewport()->setMouseTracking(true);
    resultsColumn->addWidget(results_, 1);
    emptyState_ = new QWidget(resultsBox);
    auto* emptyColumn = new QVBoxLayout(emptyState_);
    emptyColumn->setContentsMargins(0, style.sectionGap, 0, 0);
    emptyColumn->setSpacing(style.gapTight);
    emptyTitle_ = new QLabel(emptyState_);
    emptyTitle_->setWordWrap(true);
    setGuideText(emptyTitle_, style.heading);
    auto* emptyHint = new QLabel(tr("Try fewer words, or check the spelling."), emptyState_);
    emptyHint->setWordWrap(true);
    setGuideText(emptyHint, style.body);
    setGuideRole(emptyHint, "hint");
    emptyColumn->addWidget(emptyTitle_);
    emptyColumn->addWidget(emptyHint);
    emptyColumn->addStretch(1);
    emptyState_->hide();
    resultsColumn->addWidget(emptyState_, 1);
    auto* resultsPage = new CenterColumn(resultsBox, style.measure > 0 ? style.measure + 2 * style.pagePadding : 0, stack_);

    about_ = new AboutPage(style, logo, licenses_, stack_);
    stack_->insertWidget(kPageIndex, page_);
    stack_->insertWidget(kResultsIndex, resultsPage);
    stack_->insertWidget(kAboutIndex, about_);
    rightColumn->addWidget(stack_, 1);
    root->addWidget(right, 1);

    setTabOrder(search_, pages_);
    setTabOrder(pages_, back_);
    setTabOrder(back_, forward_);
    setTabOrder(forward_, page_);
    setTabOrder(page_, results_);

    searchTimer_ = new QTimer(this);
    searchTimer_->setSingleShot(true);
    searchTimer_->setInterval(250);
    connect(searchTimer_, &QTimer::timeout, this, &HelpWindow::runSearch);
    connect(search_, &QLineEdit::textChanged, searchTimer_, qOverload<>(&QTimer::start));
    connect(search_, &QLineEdit::returnPressed, this, &HelpWindow::runSearch);
    const auto openPage = [this](QListWidgetItem* item) {
        showPage(item->data(Qt::UserRole).toString());
    };
    connect(pages_, &QListWidget::itemClicked, this, openPage);
    connect(pages_, &QListWidget::itemActivated, this, openPage);
    const auto openHit = [this](QListWidgetItem* item) {
        showPage(item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toString());
    };
    connect(results_, &QListWidget::itemClicked, this, openHit);
    connect(results_, &QListWidget::itemActivated, this, openHit);
    connect(page_, &QTextBrowser::anchorClicked, this, &HelpWindow::followLink);
    connect(about_, &AboutPage::linkClicked, this, &HelpWindow::followLink);
    connect(about_, &AboutPage::licenseFileRequested, this, [this](const std::filesystem::path& file) {
        go(Place{QString(), QString(), file}, true);
    });
    connect(back_, &QPushButton::clicked, this, [this] {
        if (historyIndex_ > 0) go(history_[static_cast<std::size_t>(--historyIndex_)], false);
    });
    connect(forward_, &QPushButton::clicked, this, [this] {
        if (historyIndex_ + 1 < static_cast<int>(history_.size())) go(history_[static_cast<std::size_t>(++historyIndex_)], false);
    });

    const auto focusSearch = [this] {
        search_->setFocus();
        search_->selectAll();
    };
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, focusSearch);
    connect(new QShortcut(QKeySequence(Qt::Key_Slash), this), &QShortcut::activated, this, focusSearch);
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated, this, [this] {
        if (search_->text().isEmpty() && stack_->currentIndex() != kResultsIndex) return;
        searchTimer_->stop();
        search_->clear();
        leaveSearch();
        stack_->currentWidget()->setFocus();
    });
    updateButtons();
}

// Lets a page that is still being built finish before the window goes.
HelpWindow::~HelpWindow()
{
    renderPool_.clear();
    renderPool_.waitForDone();
}

// Shows a page, or asks for the setup check when that row is picked.
void HelpWindow::showPage(const QString& id, const QString& anchor)
{
    const plynth::HelpPageEntry* entry = plynth::helpPage(toCore(id));
    if (!entry) {
        if (id != QStringLiteral("getting-started")) showPage(QStringLiteral("getting-started"));
        return;
    }
    if (entry->kind == plynth::HelpPageKind::SetupCheck) {
        emit setupCheckRequested();
        return;
    }
    go(Place{id, anchor, {}}, true);
}

// Fills the search box and searches at once.
void HelpWindow::showSearch(const QString& text)
{
    search_->setText(text);
    searchTimer_->stop();
    runSearch();
}

// Shows a place and, when remember is true, adds it to the history.
void HelpWindow::go(const Place& place, bool remember)
{
    if (!place.licenseFile.empty()) {
        showLicenseFile(place.licenseFile);
    } else {
        const plynth::HelpPageEntry* entry = plynth::helpPage(toCore(place.page));
        if (!entry) return;
        title_->setText(fromCore(entry->title));
        for (int i = 0; i < pages_->count(); ++i) {
            if (pages_->item(i)->data(Qt::UserRole).toString() == place.page) pages_->setCurrentRow(i);
        }
        if (entry->kind == plynth::HelpPageKind::About) {
            stack_->setCurrentIndex(kAboutIndex);
            headings_.clear();
        } else {
            stack_->setCurrentIndex(kPageIndex);
            showFilePage(place);
        }
    }
    current_ = place;
    if (remember && (historyIndex_ < 0 || history_[static_cast<std::size_t>(historyIndex_)] != place)) {
        history_.resize(static_cast<std::size_t>(historyIndex_ + 1));
        history_.push_back(place);
        historyIndex_ = static_cast<int>(history_.size()) - 1;
    }
    updateButtons();
}

// Shows a page from its kept document, or starts building it and shows a short note until it is ready.
void HelpWindow::showFilePage(const Place& place)
{
    auto found = cache_.find(place.page);
    if (found == cache_.end()) {
        renderPage(place.page);
        found = cache_.find(place.page);
    }
    if (found == cache_.end()) {
        headings_.clear();
        showDocument(waiting_);
        return;
    }
    headings_ = found->second.headings;
    showDocument(found->second.document);
    if (place.anchor.isEmpty()) page_->verticalScrollBar()->setValue(0);
    else scrollToAnchor(place.anchor);
}

// Builds a page once. In the background the finished page comes back on the main thread, and is shown when
// it is still the page asked for.
void HelpWindow::renderPage(const QString& id)
{
    if (cache_.count(id) || rendering_.count(id)) return;
    if (!background_) {
        keepPage(id, renderHelpPage(docs_, toCore(id), look()));
        return;
    }
    rendering_.insert(id);
    renderPool_.start([this, docs = docs_, id, pageLook = look(), home = thread()] {
        auto page = std::make_shared<RenderedHelpPage>(renderHelpPage(docs, toCore(id), pageLook));
        page->document->moveToThread(home);
        QMetaObject::invokeMethod(this, [this, id, page] {
            rendering_.erase(id);
            keepPage(id, std::move(*page));
            if (current_.page == id && current_.licenseFile.empty() && stack_->currentIndex() == kPageIndex &&
                page_->document() == waiting_) {
                showFilePage(current_);
            }
        }, Qt::QueuedConnection);
    });
}

// Keeps a built page for the life of the window.
void HelpWindow::keepPage(const QString& id, RenderedHelpPage page)
{
    QTextDocument* document = page.document.release();
    document->setParent(this);
    cache_[id] = CachedPage{document, std::move(page.headings)};
}

// Puts a document in the page view, unless it is there already.
void HelpWindow::showDocument(QTextDocument* document)
{
    if (page_->document() != document) page_->setDocument(document);
}

// The look pages are built with, from the style.
HelpPageLook HelpWindow::look() const
{
    return helpPageLook(style_);
}

// Shows a license text as it is, in the mono font.
void HelpWindow::showLicenseFile(const std::filesystem::path& file)
{
    QFile in(QString::fromStdWString(file.wstring()));
    const QString text = in.open(QIODevice::ReadOnly) ? QString::fromUtf8(in.readAll()) : tr("The license text could not be read.");
    title_->setText(QString::fromStdWString(file.filename().wstring()));
    QTextDocument* previous = licenseDocument_;
    licenseDocument_ = renderHelpPlainText(text, look()).release();
    licenseDocument_->setParent(this);
    showDocument(licenseDocument_);
    if (previous) previous->deleteLater();
    stack_->setCurrentIndex(kPageIndex);
    page_->verticalScrollBar()->setValue(0);
    headings_.clear();
    pages_->clearSelection();
}

// Finds the heading with this anchor and scrolls it to the top. The Markdown view has no anchors of its
// own, so headings are matched by their order in the page.
void HelpWindow::scrollToAnchor(const QString& anchor)
{
    int wanted = -1;
    for (std::size_t i = 0; i < headings_.size(); ++i) {
        if (fromCore(headings_[i].anchor) == anchor) wanted = static_cast<int>(i);
    }
    if (wanted < 0) return;
    int seen = 0;
    for (QTextBlock block = page_->document()->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() <= 0) continue;
        if (seen++ != wanted) continue;
        QTextCursor cursor(block);
        page_->setTextCursor(cursor);
        const QRect at = page_->cursorRect(cursor);
        page_->verticalScrollBar()->setValue(page_->verticalScrollBar()->value() + at.top() - style_.gap);
        return;
    }
}

// Opens a link through core: another page, a license text, or a web address in the browser.
void HelpWindow::followLink(const QUrl& url)
{
    const QString from = stack_->currentIndex() == kAboutIndex ? QStringLiteral("about") : current_.page;
    const plynth::HelpLink link = plynth::resolveHelpLink(docs_, licenses_, toCore(from), toCore(url.toString()));
    if (!link.status.ok()) return;
    if (!link.url.empty()) {
        QDesktopServices::openUrl(QUrl(fromCore(link.url)));
    } else if (!link.licenseFile.empty()) {
        go(Place{QString(), QString(), link.licenseFile}, true);
    } else {
        go(Place{fromCore(link.page), fromCore(link.anchor), {}}, true);
    }
}

// Lists the hits of the search, or goes back to where the reader was when the box is empty.
void HelpWindow::runSearch()
{
    const QString text = search_->text().trimmed();
    if (text.isEmpty()) {
        leaveSearch();
        return;
    }
    if (stack_->currentIndex() != kResultsIndex) returnIndex_ = stack_->currentIndex();
    results_->clear();
    const std::vector<plynth::HelpHit> hits = plynth::searchHelp(docs_, toCore(text));
    for (const plynth::HelpHit& hit : hits) {
        const QString where = hit.heading.empty() ? fromCore(hit.title) : fromCore(hit.title) + QStringLiteral(", ") + fromCore(hit.heading);
        auto* item = new QListWidgetItem(where, results_);
        item->setData(Qt::UserRole, fromCore(hit.page));
        item->setData(Qt::UserRole + 1, fromCore(hit.anchor));
        item->setData(kSnippetRole, plainSnippet(fromCore(hit.snippet)));
        item->setToolTip(tr("Open %1 at this place").arg(fromCore(hit.title)));
    }
    results_->setVisible(!hits.empty());
    emptyState_->setVisible(hits.empty());
    emptyTitle_->setText(tr("Nothing found for \"%1\".").arg(text));
    title_->setText(tr("Search results"));
    stack_->setCurrentIndex(kResultsIndex);
}

// Leaves the search results for the page the reader came from.
void HelpWindow::leaveSearch()
{
    if (stack_->currentIndex() != kResultsIndex) return;
    stack_->setCurrentIndex(returnIndex_);
    showTitle();
}

// Puts the title of the place shown now in the title line.
void HelpWindow::showTitle()
{
    if (!current_.licenseFile.empty()) {
        title_->setText(QString::fromStdWString(current_.licenseFile.filename().wstring()));
        return;
    }
    const plynth::HelpPageEntry* entry = plynth::helpPage(toCore(current_.page));
    title_->setText(entry ? fromCore(entry->title) : QString());
}

// Turns Back and Forward on or off for where the history stands.
void HelpWindow::updateButtons()
{
    back_->setEnabled(historyIndex_ > 0);
    forward_->setEnabled(historyIndex_ + 1 < static_cast<int>(history_.size()));
}

}
