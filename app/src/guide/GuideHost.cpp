#include "guide/GuideHost.h"

#include "theme/Icons.h"
#include "theme/Theme.h"
#include "window/MainWindow.h"

#include <GuideStyle.h>
#include <HelpWindow.h>

#include <plynth/core/Resources.h>

#include <QPixmap>

namespace plynth::app {

namespace {

// The size of the text of a help page. It is the one size outside the type scale: pages are long, so they
// read at 14 px instead of the 13 px of Body.
constexpr int kReadingPixelSize = 14;
// The line height of a help page, the 24 px that goes with the reading size.
constexpr int kReadingLine = 24;
// The width of a column of help text, about 80 characters at the reading size.
constexpr int kMeasure = 680;

// The Help window's colors, fonts, sizes and icons, all from the theme file.
plynth::guide::GuideStyle styleFromTheme()
{
    const Theme& t = Theme::instance();
    plynth::guide::GuideStyle s;
    s.ground = t.ground();
    s.canvas = t.canvas();
    s.panel = t.panel();
    s.raised = t.raised();
    s.overlay = t.overlay();
    s.hover = t.hover();
    s.divider = t.divider();
    s.line = t.line();
    s.text = t.text();
    s.muted = t.muted();
    s.accent = t.accent();
    s.onAccent = t.onAccent();
    s.focus = t.focus();
    s.selection = t.selection();
    s.success = t.success();
    s.warning = t.warning();
    s.danger = t.danger();
    s.info = t.info();
    s.display = t.font(TextRole::Display);
    s.title = t.font(TextRole::Title);
    s.heading = t.font(TextRole::Heading);
    s.body = t.font(TextRole::Body);
    s.reading = t.font(TextRole::Body);
    s.reading.setPixelSize(kReadingPixelSize);
    s.label = t.font(TextRole::Label);
    s.smallText = t.font(TextRole::Small);
    s.caption = t.font(TextRole::Caption);
    s.mono = t.font(TextRole::Mono);
    s.unit = t.unit();
    s.gapTight = t.gapTight();
    s.gap = t.gap();
    s.gapWide = t.gapWide();
    s.sectionGap = t.sectionGap();
    s.pagePadding = t.pagePadding();
    s.panelPadding = t.panelPadding();
    s.controlHeight = t.controlHeight();
    s.rowHeight = t.rowHeight();
    s.radiusControl = t.radiusControl();
    s.radiusCard = t.radiusCard();
    s.measure = kMeasure;
    s.readingLine = kReadingLine;
    s.listWidth = t.helpListWidth();
    s.searchIcon = icon("search");
    return s;
}

// A folder from core as a path.
std::filesystem::path folderOf(plynth::ResourceKind kind)
{
    return plynth::resourceFolder(kind);
}

}

// Keeps the window the Help window belongs to.
GuideHost::GuideHost(MainWindow* window) : QObject(window), window_(window)
{
}

GuideHost::~GuideHost() = default;

// Makes the Help window the first time it is needed.
plynth::guide::HelpWindow* GuideHost::help()
{
    if (!help_) {
        auto* created = new plynth::guide::HelpWindow(styleFromTheme(), folderOf(plynth::ResourceKind::Docs),
                                                      folderOf(plynth::ResourceKind::Licenses),
                                                      QPixmap(QStringLiteral(":/logo.png")), window_);
        created->setWindowIcon(window_->windowIcon());
        created->setBackgroundRendering(!screenshotMode_);
        connect(created, &plynth::guide::HelpWindow::setupCheckRequested, this, &GuideHost::setupCheckRequested);
        help_ = created;
    }
    if (screenshotMode_) {
        help_->resize(window_->size());
        help_->move(window_->pos());
    } else if (!help_->isVisible()) {
        help_->resize(window_->size() * 3 / 4);
    }
    return help_;
}

// Shows a help page in the Help window.
void GuideHost::openHelp(const QString& page, const QString& anchor)
{
    plynth::guide::HelpWindow* window = help();
    window->showPage(page, anchor);
    window->show();
    window->raise();
    window->activateWindow();
}

// Shows search hits in the Help window.
void GuideHost::openSearch(const QString& text)
{
    plynth::guide::HelpWindow* window = help();
    window->showSearch(text);
    window->show();
    window->raise();
}

// Shows About in the Help window.
void GuideHost::openAbout()
{
    openHelp(QStringLiteral("about"));
}

// Says whether the Help window is on screen.
bool GuideHost::helpShown() const
{
    return help_ && help_->isVisible();
}

// A picture of the Help window.
QImage GuideHost::helpPicture() const
{
    return help_ ? help_->grab().toImage() : QImage();
}

}
