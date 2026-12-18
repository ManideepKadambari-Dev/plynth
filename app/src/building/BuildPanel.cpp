#include "BuildPanel.h"

#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/Card.h"
#include "widgets/EmptyState.h"
#include "widgets/InspectorSection.h"

#include <QBoxLayout>
#include <QDateTime>
#include <QDir>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>

#include <functional>
#include <string_view>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Takes every widget and gap out of a layout. The widgets go once the event that asked for it is over, so a
// button can ask for the change that removes it.
void clearLayout(QLayout* layout)
{
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
}

// A one line value that shortens itself: numbers and paths in the mono font, words in the body font.
ElideLabel* valueLabel(const QString& value, bool mono, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* shown = new ElideLabel(value, parent);
    t.setText(shown, mono ? TextRole::Mono : TextRole::Body);
    shown->setMinimumHeight(t.controlHeight());
    shown->setToolTip(plainToolTip(value));
    return shown;
}

// One problem as a list row: the mark in its tone, the sentence and the id of the object. A click or Enter
// activates a row that has an object on the plan.
class ProblemRow : public QWidget {
public:
    ProblemRow(const plynth::BuildProblem& problem, QWidget* parent) : QWidget(parent), problem_(problem)
    {
        const Theme& t = Theme::instance();
        const bool error = problem.severity == plynth::BuildSeverity::Error;
        const QString message = fromCore(problem.message);
        setAttribute(Qt::WA_Hover);
        setMinimumHeight(t.rowHeight());
        setCursor(linked() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        setFocusPolicy(linked() ? Qt::StrongFocus : Qt::NoFocus);
        setToolTip(linked() ? BuildPanel::tr("Show this on the plan: select it and centre the plan on it (Enter)")
                            : BuildPanel::tr("This problem has no object on the plan"));
        setAccessibleName(error ? BuildPanel::tr("Error: %1").arg(message) : BuildPanel::tr("Warning: %1").arg(message));

        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(t.gapTight(), t.unit(), t.gapTight(), t.unit());
        row->setSpacing(t.gapTight());
        auto* mark = new QLabel(this);
        mark->setPixmap(iconPixmap(error ? "error" : "warning", t.iconSizeSmall(),
                                   t.tone(error ? Tone::Danger : Tone::Warning), devicePixelRatioF()));
        mark->setFixedSize(t.iconSizeSmall(), t.textStyle(TextRole::Body).lineHeight);
        mark->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(mark, 0, Qt::AlignTop);
        auto* text = new QLabel(this);
        text->setTextFormat(Qt::PlainText);
        text->setText(breakable(message));
        text->setWordWrap(true);
        t.setText(text, TextRole::Body);
        text->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(text, 1);
        if (linked()) {
            auto* id = new QLabel(this);
            id->setTextFormat(Qt::PlainText);
            id->setText(fromCore(problem.object));
            t.setText(id, TextRole::Mono);
            Theme::setRole(id, Role::Hint);
            id->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(id, 0, Qt::AlignTop);
        }
    }

    std::function<void(const QString&)> onActivate;

protected:
    // Draws the hover fill and the focus ring of a row that can be activated.
    void paintEvent(QPaintEvent*) override
    {
        const bool hot = linked() && underMouse();
        if (!hot && !hasFocus())
            return;
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal ring = t.focusRing();
        const QRectF box = QRectF(rect()).adjusted(ring / 2, ring / 2, -ring / 2, -ring / 2);
        p.setPen(hasFocus() ? QPen(t.focus(), ring) : QPen(Qt::NoPen));
        p.setBrush(hot ? QBrush(t.hover()) : QBrush(Qt::NoBrush));
        p.drawRoundedRect(box, t.radiusControl(), t.radiusControl());
    }
    // Activates the row on a left click inside it.
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            activate();
    }
    // Activates the row on Enter or Space. Other keys go on to the panel.
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space)
            activate();
        else
            QWidget::keyPressEvent(event);
    }

private:
    // True when the problem points at an object on the plan.
    bool linked() const { return !problem_.object.empty(); }
    // Reports the object of the row to the panel.
    void activate()
    {
        if (linked() && onActivate)
            onActivate(fromCore(problem_.object));
    }

    plynth::BuildProblem problem_;
};

}

// Builds the status line with the Check build button and the scrolling body, and shows the empty page.
BuildPanel::BuildPanel(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* bar = new QWidget(this);
    bar->setFixedHeight(t.rowHeight() + t.gapTight());
    auto* barRow = new QHBoxLayout(bar);
    barRow->setContentsMargins(t.panelPadding(), 0, t.panelPadding(), 0);
    barRow->setSpacing(t.gapTight());
    statusIcon_ = new QLabel(bar);
    statusIcon_->setFixedSize(t.iconSizeSmall(), t.iconSizeSmall());
    status_ = new ElideLabel(bar);
    t.setText(status_, TextRole::Label);
    checkButton_ = new QPushButton(tr("Check build"), bar);
    Theme::setRole(checkButton_, Role::Secondary);
    checkButton_->setToolTip(tr("List the problems a build would have without running Blender, the same list as "
                                "plynth build --check gives"));
    barRow->addWidget(statusIcon_);
    barRow->addWidget(status_, 1);
    barRow->addWidget(checkButton_);
    outer->addWidget(bar);
    connect(checkButton_, &QPushButton::clicked, this, &BuildPanel::checkRequested);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    body_ = new QWidget();
    split_ = new QBoxLayout(QBoxLayout::LeftToRight, body_);
    split_->setContentsMargins(t.panelPadding(), 0, t.panelPadding(), t.panelPadding());
    split_->setSpacing(t.sectionGap());
    auto* main = new QWidget(body_);
    column_ = new QVBoxLayout(main);
    column_->setContentsMargins(0, 0, 0, 0);
    column_->setSpacing(t.unit());
    side_ = new QWidget(body_);
    sideColumn_ = new QVBoxLayout(side_);
    sideColumn_->setContentsMargins(0, 0, 0, 0);
    sideColumn_->setSpacing(t.gap());
    split_->addWidget(main, 1);
    split_->addWidget(side_, 0, Qt::AlignTop);
    scroll->setWidget(body_);
    outer->addWidget(scroll, 1);

    setFocusProxy(checkButton_);
    rebuild();
}

// Keeps the report and the check and draws the body again.
void BuildPanel::setResults(const plynth::BuildReport* report, bool stale, const plynth::BuildCheck* check, bool checkStale)
{
    report_.reset();
    if (report != nullptr)
        report_ = *report;
    stale_ = stale;
    check_.reset();
    if (check != nullptr)
        check_ = *check;
    checkStale_ = checkStale;
    rebuild();
}

// Counts the error rows of the last check and the last build.
int BuildPanel::errorCount() const
{
    int count = 0;
    if (check_ && check_->status.ok())
        count += check_->errors;
    if (report_)
        count += report_->errorCount();
    return count;
}

// Counts the warning rows of the last check and the last build.
int BuildPanel::warningCount() const
{
    int count = 0;
    if (check_ && check_->status.ok())
        count += check_->warnings;
    if (report_)
        count += report_->warningCount();
    return count;
}

// Puts the card beside the rows when there is room for both, else under them.
void BuildPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    arrange();
}

// Draws the status line, the last check, the last build and its card, or the page for nothing yet.
void BuildPanel::rebuild()
{
    clearLayout(column_);
    clearLayout(sideColumn_);
    updateStatus();
    if (check_)
        addCheck(*check_);
    if (report_)
        addReport(*report_);

    const bool built = report_.has_value();
    checkButton_->setEnabled(built);
    checkButton_->setToolTip(built ? tr("List the problems a build would have without running Blender, the same list as "
                                        "plynth build --check gives")
                                   : tr("Needs a build first. Build the building (Ctrl+B), then check it here"));
    if (!report_ && !check_) {
        auto* empty = new EmptyState("problems", tr("No build yet. Build to see its problems here."), body_);
        QPushButton* build = empty->setAction(tr("Build"));
        build->setToolTip(tr("Build the building (Ctrl+B)"));
        connect(build, &QPushButton::clicked, this, &BuildPanel::buildRequested);
        column_->addWidget(empty, 1);
    } else if (!check_ && report_->status.ok() && report_->problems.empty()) {
        column_->addWidget(new EmptyState("check", tr("Built clean. No problems."), body_), 1);
    } else {
        column_->addStretch(1);
    }
    side_->setVisible(report_.has_value());
    arrange();
    orderFocus();
    emit resultsChanged();
}

// Puts the rows and the card after the Check build button in the Tab order, top to bottom. New widgets would
// otherwise come last in the whole window.
void BuildPanel::orderFocus()
{
    QWidget* before = checkButton_;
    const QList<QWidget*> widgets = body_->findChildren<QWidget*>();
    for (QWidget* widget : widgets) {
        if ((widget->focusPolicy() & Qt::TabFocus) == 0)
            continue;
        QWidget::setTabOrder(before, widget);
        before = widget;
    }
}

// Writes the state of the last build or check in one line, with a mark in its tone.
void BuildPanel::updateStatus()
{
    const Theme& t = Theme::instance();
    const int errors = errorCount();
    const int warnings = warningCount();
    Tone tone = Tone::Neutral;
    std::string_view mark = "info";
    QString text;
    if (report_ && !report_->status.ok()) {
        tone = Tone::Danger;
        mark = "error";
        text = tr("Build failed");
    } else if (!report_ && !check_) {
        text = tr("No build yet");
    } else if (!report_ && !check_->status.ok()) {
        tone = Tone::Warning;
        mark = "warning";
        text = tr("Check could not run");
    } else if (errors + warnings == 0) {
        tone = Tone::Success;
        mark = "check";
        text = report_ ? tr("Built clean") : tr("Check found no problems");
    } else {
        tone = errors > 0 ? Tone::Danger : Tone::Warning;
        mark = errors > 0 ? "error" : "warning";
        text = tr("Errors %1, warnings %2").arg(errors).arg(warnings);
    }
    statusIcon_->setPixmap(iconPixmap(mark, t.iconSizeSmall(), t.tone(tone), devicePixelRatioF()));
    status_->setText(text);
    status_->setToolTip(text);
}

// Chooses the side by side or the stacked layout from the width.
void BuildPanel::arrange()
{
    const Theme& t = Theme::instance();
    const bool wide = width() >= 2 * t.inspectorWidth() + 2 * t.panelPadding() + t.sectionGap();
    split_->setDirection(wide ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    if (wide) {
        side_->setFixedWidth(t.inspectorWidth());
    } else {
        side_->setMinimumWidth(0);
        side_->setMaximumWidth(QWIDGETSIZE_MAX);
    }
}

// Adds a small section header above a group of rows.
void BuildPanel::addHeading(const QString& title)
{
    const Theme& t = Theme::instance();
    auto* heading = new QLabel(title, body_);
    heading->setTextFormat(Qt::PlainText);
    heading->setContentsMargins(t.gapTight(), t.gapTight(), t.gapTight(), 0);
    t.setText(heading, TextRole::Caption);
    column_->addWidget(heading);
}

// Adds a line of plain text in a tone; neutral is the quiet secondary colour.
QLabel* BuildPanel::addNote(const QString& text, Tone tone)
{
    const Theme& t = Theme::instance();
    auto* note = new QLabel(body_);
    note->setTextFormat(Qt::PlainText);
    note->setText(breakable(text));
    note->setWordWrap(true);
    note->setContentsMargins(t.gapTight(), t.unit(), t.gapTight(), t.unit());
    t.setText(note, TextRole::Small);
    if (tone != Tone::Neutral)
        Theme::setTone(note, tone);
    column_->addWidget(note);
    return note;
}

// Adds one row for each problem.
void BuildPanel::addProblems(const std::vector<plynth::BuildProblem>& problems)
{
    for (const plynth::BuildProblem& problem : problems) {
        auto* row = new ProblemRow(problem, body_);
        row->onActivate = [this](const QString& object) { emit problemActivated(object); };
        column_->addWidget(row);
    }
}

// Adds what Check build found: its notes and one row per problem.
void BuildPanel::addCheck(const plynth::BuildCheck& check)
{
    addHeading(tr("Check build"));
    if (!check.status.ok()) {
        addNote(fromCore(check.status.message), Tone::Warning);
        return;
    }
    if (check.problems.empty())
        addNote(tr("No problems found."), Tone::Neutral);
    if (!check.libraryOpened)
        addNote(tr("No library is open, so every item is listed as having no library."), Tone::Neutral);
    if (checkStale_)
        addNote(tr("The plan changed since this check. Press Check build again."), Tone::Warning);
    addProblems(check.problems);
}

// Adds the last build: its failure, its notes, one row per problem and the card with its details.
void BuildPanel::addReport(const plynth::BuildReport& report)
{
    if (check_)
        addHeading(tr("Last build"));
    if (!report.status.ok())
        addNote(fromCore(report.status.message), Tone::Danger);
    if (stale_)
        addNote(tr("The plan changed since this build."), Tone::Warning);
    addProblems(report.problems);
    addDetails(report);
}

// Fills the card of the last build: the summary, the files with their buttons and the time of each step.
void BuildPanel::addDetails(const plynth::BuildReport& report)
{
    const Theme& t = Theme::instance();
    auto* card = new Card(side_);
    card->setTitle(tr("Last build"), "build");
    if (!report.status.ok())
        card->setState(Tone::Danger, tr("Failed"));
    else if (stale_)
        card->setState(Tone::Warning, tr("Outdated"));
    else
        card->setState(Tone::Success, tr("Built"));

    const QLocale locale;
    auto* summary = new InspectorSection(tr("Summary"), card);
    const auto fact = [](InspectorSection* section, const QString& name, const QString& value) {
        section->addRow(name, valueLabel(value, true, section));
    };
    const QDateTime when = QDateTime::fromSecsSinceEpoch(report.startedAt.time_since_epoch().count()).toLocalTime();
    fact(summary, tr("Built at"), when.toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    fact(summary, tr("Took"), tr("%1 s").arg(report.elapsedMs / 1000.0, 0, 'f', 1));
    fact(summary, tr("Engine"), fromCore(std::string(plynth::buildEngineLabel(report.engine))));
    if (!report.blenderVersion.empty())
        fact(summary, tr("Blender"), fromCore(report.blenderVersion));
    if (report.status.ok()) {
        fact(summary, tr("Objects"), locale.toString(report.objects));
        fact(summary, tr("Triangles"), locale.toString(report.triangles));
        fact(summary, tr("Openings cut"), QString::number(report.counts.openingsCut));
        fact(summary, tr("Doors and windows"), QString::number(report.counts.fills));
        fact(summary, tr("Rooms"), QString::number(report.counts.rooms));
        fact(summary, tr("Items"), QString::number(report.counts.items));
        fact(summary, tr("Generators"), QString::number(report.counts.generators));
        fact(summary, tr("Materials"), QString::number(report.counts.materials));
    }
    card->body()->addWidget(summary);

    if (!report.blendFile.empty() || !report.fbxFile.empty() || !report.glbFile.empty()) {
        auto* files = new InspectorSection(tr("Files"), card);
        if (!report.glbFile.empty())
            fact(files, tr("GLB"), QDir::toNativeSeparators(QString::fromStdWString(report.glbFile.wstring())));
        if (!report.blendFile.empty())
            fact(files, tr("Blender"), QDir::toNativeSeparators(QString::fromStdWString(report.blendFile.wstring())));
        if (!report.fbxFile.empty())
            fact(files, tr("FBX"), QDir::toNativeSeparators(QString::fromStdWString(report.fbxFile.wstring())));
        card->body()->addWidget(files);
        QPushButton* folder = card->addAction(tr("Open folder"), Role::Secondary);
        folder->setToolTip(tr("Open the build folder in Explorer"));
        QPushButton* blender = card->addAction(tr("Open in Blender"), Role::Secondary);
        blender->setToolTip(tr("Open building.blend in Blender"));
        blender->setEnabled(!report.blendFile.empty());
        connect(folder, &QPushButton::clicked, this, &BuildPanel::openFolderRequested);
        connect(blender, &QPushButton::clicked, this, &BuildPanel::openBlenderRequested);
    }

    if (!report.steps.empty()) {
        auto* steps = new InspectorSection(tr("Steps"), card);
        for (const plynth::BuildStepTime& step : report.steps) {
            auto* line = new QWidget(steps);
            auto* row = new QHBoxLayout(line);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(t.gap());
            row->addWidget(valueLabel(fromCore(step.step), false, line), 1);
            auto* time = new QLabel(tr("%1 ms").arg(step.ms), line);
            t.setText(time, TextRole::Mono);
            Theme::setRole(time, Role::Hint);
            row->addWidget(time);
            steps->addWide(line);
        }
        steps->setAdvanced(true);
        card->body()->addWidget(steps);
    }

    sideColumn_->addWidget(card);
}

}
