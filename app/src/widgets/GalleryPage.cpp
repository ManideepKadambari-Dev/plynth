#include "GalleryPage.h"

#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/Card.h"
#include "widgets/EmptyState.h"
#include "widgets/FocusRing.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"
#include "widgets/SegmentedTabs.h"
#include "widgets/StateChip.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <array>
#include <tuple>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

// The states every control is shown in, one column each.
enum class Look { Normal, Hover, Pressed, Focus, Checked, Disabled };
constexpr std::array<Look, 6> kLooks = {Look::Normal, Look::Hover, Look::Pressed, Look::Focus, Look::Checked,
                                        Look::Disabled};

// The column heading of a state.
QString lookName(Look look)
{
    switch (look) {
    case Look::Normal: return GalleryPage::tr("Normal");
    case Look::Hover: return GalleryPage::tr("Hover");
    case Look::Pressed: return GalleryPage::tr("Pressed");
    case Look::Focus: return GalleryPage::tr("Focus");
    case Look::Checked: return GalleryPage::tr("Checked");
    case Look::Disabled: return GalleryPage::tr("Disabled");
    }
    return QString();
}

// A plain label in a text role.
QLabel* textLabel(const QString& text, TextRole role, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    Theme::instance().setText(label, role);
    return label;
}

// A section heading in the Caption role.
QLabel* caption(const QString& text, QWidget* parent)
{
    return textLabel(text, TextRole::Caption, parent);
}

// Holds a control in a state as if the mouse or the keyboard were on it. Focus gets its ring once the control
// sits in its layout; a state the control cannot have leaves it as it is.
void holdLook(QWidget* widget, Look look)
{
    auto* button = qobject_cast<QAbstractButton*>(widget);
    switch (look) {
    case Look::Normal:
        break;
    case Look::Hover:
        widget->setAttribute(Qt::WA_UnderMouse, true);
        break;
    case Look::Pressed:
        widget->setAttribute(Qt::WA_UnderMouse, true);
        if (button != nullptr)
            button->setDown(true);
        break;
    case Look::Focus:
        FocusRing::pin(widget);
        break;
    case Look::Checked:
        if (button != nullptr) {
            button->setCheckable(true);
            button->setChecked(true);
        }
        break;
    case Look::Disabled:
        widget->setEnabled(false);
        break;
    }
}

// A filled box in a surface step with its shadow and its name, for the elevation row.
class Swatch : public QWidget {
public:
    Swatch(Elevation level, const QString& name, QWidget* parent) : QWidget(parent), level_(level), name_(name)
    {
        const Theme& t = Theme::instance();
        setFixedSize(t.cardMinWidth() / 2, t.rowHeight() * 2);
        t.applyShadow(this, level);
        setToolTip(name);
    }

protected:
    // Paints the fill, a hairline and the name.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t.divider(), 1.0));
        p.setBrush(t.surface(level_));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), t.radiusCard(), t.radiusCard());
        p.setFont(t.font(TextRole::Small));
        p.setPen(level_ == Elevation::Sheet ? t.sheetInk() : t.text());
        p.drawText(rect(), Qt::AlignCenter, name_);
    }

private:
    Elevation level_;
    QString name_;
};

// One style role of the gallery: its name, the widget that shows it and whether it can be checked.
struct RoleSample {
    Role role;
    QString name;
    bool checkable;
};

}

// Builds the page: a title, then the Panel and Raised surfaces side by side.
GalleryPage::GalleryPage(QWidget* parent) : QScrollArea(parent)
{
    const Theme& t = Theme::instance();
    setWindowTitle(tr("Gallery"));
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);

    auto* page = new QWidget(this);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(t.pagePadding(), t.pagePadding(), t.pagePadding(), t.pagePadding());
    column->setSpacing(t.gapWide());
    column->addWidget(textLabel(tr("Gallery"), TextRole::Title, page));
    auto* help = textLabel(tr("Every style role in every state, every text role, tone and surface step."),
                           TextRole::Body, page);
    Theme::setRole(help, Role::Hint);
    column->addWidget(help);

    auto* surfaces = new QHBoxLayout();
    surfaces->setSpacing(t.sectionGap());
    surfaces->addWidget(surface(false), 1);
    surfaces->addWidget(surface(true), 1);
    column->addLayout(surfaces);
    column->addStretch(1);
    setWidget(page);
}

// One surface, Panel or Raised, with every part of the gallery on it.
QWidget* GalleryPage::surface(bool raised)
{
    const Theme& t = Theme::instance();
    auto* host = new QFrame(this);
    Theme::setRole(host, raised ? Role::Card : Role::Toolbar);
    auto* column = new QVBoxLayout(host);
    column->setContentsMargins(t.panelPadding(), t.panelPadding(), t.panelPadding(), t.panelPadding());
    column->setSpacing(t.gap());
    column->addWidget(textLabel(raised ? tr("On raised") : tr("On panel"), TextRole::Heading, host));
    addRoles(column, host);
    addFields(column, host);
    addTextRoles(column, host);
    addTones(column, host);
    addElevations(column, host);
    addSharedWidgets(column, host);
    column->addStretch(1);
    return host;
}

// The grid of style roles, one row each, one column for each state.
void GalleryPage::addRoles(QVBoxLayout* column, QWidget* host)
{
    const Theme& t = Theme::instance();
    column->addSpacing(t.gapTight());
    column->addWidget(caption(tr("Buttons and roles"), host));
    auto* gridHost = new QWidget(host);
    auto* grid = new QGridLayout(gridHost);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(t.gap());
    grid->setVerticalSpacing(t.gapTight());
    column->addWidget(gridHost);
    for (size_t i = 0; i < kLooks.size(); ++i)
        grid->addWidget(caption(lookName(kLooks[i]), gridHost), 0, static_cast<int>(i) + 1);

    const std::vector<RoleSample> roles = {
        {Role::Primary, tr("Primary"), false},     {Role::Secondary, tr("Secondary"), true},
        {Role::Ghost, tr("Ghost"), true},          {Role::Danger, tr("Danger"), false},
        {Role::Link, tr("Link"), false},           {Role::IconButton, tr("Icon button"), true},
        {Role::ToolButton, tr("Tool button"), true}, {Role::Chip, tr("Chip"), false},
        {Role::SectionHeader, tr("Section header"), false}, {Role::SegmentTab, tr("Segment tab"), true},
        {Role::PillTab, tr("Pill tab"), true},
    };
    int row = 1;
    std::vector<QWidget*> focusHeld;
    for (const RoleSample& sample : roles) {
        grid->addWidget(textLabel(sample.name, TextRole::Label, gridHost), row, 0);
        for (size_t i = 0; i < kLooks.size(); ++i) {
            const Look look = kLooks[i];
            QWidget* widget = nullptr;
            if (look == Look::Checked && !sample.checkable) {
                auto* none = textLabel(tr("none"), TextRole::Small, gridHost);
                Theme::setRole(none, Role::Hint);
                widget = none;
            } else if (sample.role == Role::IconButton || sample.role == Role::ToolButton ||
                       sample.role == Role::SectionHeader) {
                auto* button = new QToolButton(gridHost);
                const bool icons = sample.role != Role::SectionHeader;
                button->setIcon(icon(icons ? (sample.role == Role::ToolButton ? "wall" : "settings") : "chevron-down"));
                button->setIconSize(QSize(t.iconSize(), t.iconSize()));
                button->setText(sample.name);
                button->setToolButtonStyle(icons ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
                button->setToolTip(sample.name);
                if (sample.role == Role::SectionHeader)
                    t.setText(button, TextRole::Caption);
                Theme::setRole(button, sample.role);
                widget = button;
            } else {
                auto* button = new QPushButton(sample.role == Role::Chip ? tr("2 problems") : tr("Build"), gridHost);
                button->setToolTip(sample.name);
                if (sample.role == Role::Chip)
                    t.setText(button, TextRole::Small);
                Theme::setRole(button, sample.role);
                widget = button;
            }
            grid->addWidget(widget, row, static_cast<int>(i) + 1, Qt::AlignLeft | Qt::AlignVCenter);
            if (look == Look::Focus && qobject_cast<QAbstractButton*>(widget) != nullptr)
                focusHeld.push_back(widget);
            else
                holdLook(widget, look);
        }
        ++row;
    }
    for (QWidget* widget : focusHeld)
        holdLook(widget, Look::Focus);
}

// Text fields, a spin box, a combo box, a check box and a radio button in each state they have.
void GalleryPage::addFields(QVBoxLayout* column, QWidget* host)
{
    const Theme& t = Theme::instance();
    column->addSpacing(t.gapTight());
    column->addWidget(caption(tr("Fields"), host));
    auto* gridHost = new QWidget(host);
    auto* grid = new QGridLayout(gridHost);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(t.gap());
    grid->setVerticalSpacing(t.gapTight());
    column->addWidget(gridHost);
    for (size_t i = 0; i < kLooks.size(); ++i)
        grid->addWidget(caption(lookName(kLooks[i]), gridHost), 0, static_cast<int>(i) + 1);

    const QStringList names = {tr("Text field"), tr("Number"), tr("Choice"), tr("Check box"), tr("Radio button")};
    for (int kind = 0; kind < names.size(); ++kind) {
        grid->addWidget(textLabel(names[kind], TextRole::Label, gridHost), kind + 1, 0);
        for (size_t i = 0; i < kLooks.size(); ++i) {
            const Look look = kLooks[i];
            QWidget* widget = nullptr;
            if (look == Look::Checked && kind < 3) {
                auto* none = textLabel(tr("none"), TextRole::Small, gridHost);
                Theme::setRole(none, Role::Hint);
                grid->addWidget(none, kind + 1, static_cast<int>(i) + 1, Qt::AlignLeft | Qt::AlignVCenter);
                continue;
            }
            if (kind == 0) {
                auto* edit = new QLineEdit(QStringLiteral("2.40"), gridHost);
                edit->setFont(t.font(TextRole::Mono));
                widget = edit;
            } else if (kind == 1) {
                auto* spin = new QSpinBox(gridHost);
                spin->setValue(3);
                spin->setStyle(t.controlStyle());
                widget = spin;
            } else if (kind == 2) {
                auto* combo = new QComboBox(gridHost);
                combo->addItem(tr("Gable"));
                combo->setStyle(t.controlStyle());
                widget = combo;
            } else if (kind == 3) {
                widget = new QCheckBox(tr("Roofs"), gridHost);
            } else {
                widget = new QRadioButton(tr("Inside"), gridHost);
            }
            widget->setToolTip(names[kind]);
            if (kind < 3)
                widget->setFixedWidth(t.labelColumn());
            grid->addWidget(widget, kind + 1, static_cast<int>(i) + 1, Qt::AlignLeft | Qt::AlignVCenter);
            holdLook(widget, look);
        }
    }
}

// One line in each text role, named with its size.
void GalleryPage::addTextRoles(QVBoxLayout* column, QWidget* host)
{
    const Theme& t = Theme::instance();
    column->addSpacing(t.gapTight());
    column->addWidget(caption(tr("Text roles"), host));
    const std::array<std::pair<TextRole, QString>, 9> roles = {{
        {TextRole::Display, tr("Display")}, {TextRole::Title, tr("Title")}, {TextRole::Heading, tr("Heading")},
        {TextRole::Body, tr("Body")}, {TextRole::Label, tr("Label")}, {TextRole::Small, tr("Small")},
        {TextRole::Caption, tr("Caption")}, {TextRole::Mono, tr("Mono 12.40 m")},
        {TextRole::MonoStrong, tr("Mono strong 3.05 m")},
    }};
    for (const auto& [role, name] : roles) {
        const TextStyle& style = t.textStyle(role);
        column->addWidget(textLabel(tr("%1, %2 / %3").arg(name).arg(style.pixelSize).arg(style.lineHeight), role, host));
    }
}

// A chip and a label in every tone, a busy chip and a chip with a running job.
void GalleryPage::addTones(QVBoxLayout* column, QWidget* host)
{
    const Theme& t = Theme::instance();
    column->addSpacing(t.gapTight());
    column->addWidget(caption(tr("Tones"), host));
    const std::array<std::pair<Tone, QString>, 6> tones = {{
        {Tone::Neutral, tr("Not built yet")}, {Tone::Accent, tr("Found by Plynth")}, {Tone::Working, tr("Building")},
        {Tone::Success, tr("Built 12:04")}, {Tone::Warning, tr("2 problems")}, {Tone::Danger, tr("Build failed")},
    }};
    auto* chips = new QHBoxLayout();
    chips->setSpacing(t.gapTight());
    auto* labels = new QHBoxLayout();
    labels->setSpacing(t.gap());
    for (const auto& [tone, text] : tones) {
        auto* chip = new StateChip(host);
        chip->setState(tone, text);
        chip->setToolTip(text);
        chips->addWidget(chip);
        auto* label = textLabel(text, TextRole::Small, host);
        Theme::setTone(label, tone);
        labels->addWidget(label);
    }
    chips->addStretch(1);
    labels->addStretch(1);
    column->addLayout(chips);
    column->addLayout(labels);

    auto* busy = new QHBoxLayout();
    busy->setSpacing(t.gapTight());
    auto* waiting = new StateChip(host);
    waiting->setState(Tone::Working, tr("Checking"), true);
    waiting->setToolTip(tr("A busy chip"));
    auto* running = new StateChip(host);
    running->setProgress(tr("Making collision"), 2, 5, 42);
    running->setToolTip(tr("A chip with a running job"));
    busy->addWidget(waiting);
    busy->addWidget(running);
    busy->addStretch(1);
    column->addLayout(busy);
}

// One box for each surface step, with its shadow.
void GalleryPage::addElevations(QVBoxLayout* column, QWidget* host)
{
    const Theme& t = Theme::instance();
    column->addSpacing(t.gapTight());
    column->addWidget(caption(tr("Surface steps"), host));
    const std::array<std::pair<Elevation, QString>, 7> levels = {{
        {Elevation::Ground, tr("Ground")}, {Elevation::Canvas, tr("Canvas")}, {Elevation::Panel, tr("Panel")},
        {Elevation::Raised, tr("Raised")}, {Elevation::Overlay, tr("Overlay")}, {Elevation::Dialog, tr("Dialog")},
        {Elevation::Sheet, tr("Sheet")},
    }};
    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(t.gapWide());
    grid->setVerticalSpacing(t.gapWide());
    for (size_t i = 0; i < levels.size(); ++i)
        grid->addWidget(new Swatch(levels[i].first, levels[i].second, host), static_cast<int>(i / 4),
                        static_cast<int>(i % 4));
    column->addLayout(grid);
}

// The shared widgets: a folding section, a card with its action row, an empty state, a progress line, the
// segmented tabs with a badge and a floating group of view buttons.
void GalleryPage::addSharedWidgets(QVBoxLayout* column, QWidget* host)
{
    const Theme& t = Theme::instance();
    column->addSpacing(t.gapTight());
    column->addWidget(caption(tr("Shared widgets"), host));

    auto* tabs = new SegmentedTabs(host);
    tabs->addTab(tr("Plan"), QStringLiteral("1"));
    tabs->addTab(tr("3D"), QStringLiteral("2"));
    const int problems = tabs->addTab(tr("Problems"));
    tabs->setBadge(problems, 2, Tone::Warning);
    tabs->setCurrent(0);
    column->addWidget(tabs, 0, Qt::AlignLeft);

    auto* section = new InspectorSection(tr("Opening"), host);
    auto* width = new QLineEdit(QStringLiteral("1.20"), section);
    width->setFont(t.font(TextRole::Mono));
    width->setToolTip(tr("Width"));
    section->addRow(tr("Width"), width, tr("m"));
    auto* sill = new QLineEdit(QStringLiteral("0.90"), section);
    sill->setFont(t.font(TextRole::Mono));
    sill->setToolTip(tr("Sill"));
    section->addRow(tr("Sill"), sill, tr("m"));
    column->addWidget(section);

    auto* card = new Card(host);
    card->setTitle(tr("Unreal Engine"), "export");
    card->setState(Tone::Success, tr("Ready"));
    auto* line = textLabel(tr("Send the building to the open editor."), TextRole::Body, card);
    Theme::setRole(line, Role::Hint);
    card->body()->addWidget(line);
    card->addAction(tr("Send"), Role::Primary)->setToolTip(tr("The main action"));
    card->addAction(tr("Check"), Role::Secondary)->setToolTip(tr("A second action"));
    card->addAction(tr("Remove"), Role::Danger)->setToolTip(tr("A destructive action"));
    column->addWidget(card);

    auto* empty = new EmptyState("folder", tr("No assets yet. Add a library folder to fill this list."), host);
    empty->setAction(tr("Add folder"))->setToolTip(tr("The action that fills the list"));
    column->addWidget(empty);

    auto* progress = new ProgressLine(host);
    progress->start(tr("Build"));
    progress->setStep(tr("Making collision"), 2, 5, 42);
    progress->setCancel([]() {});
    column->addWidget(progress);

    auto* floating = new QFrame(host);
    Theme::setRole(floating, Role::Floating);
    auto* pill = new QHBoxLayout(floating);
    pill->setContentsMargins(t.unit(), t.unit(), t.unit(), t.unit());
    pill->setSpacing(t.unit());
    for (const auto& [name, tip, checked] :
         {std::tuple{"plan", tr("Top view"), false}, std::tuple{"view-3d", tr("Three quarter view"), true}}) {
        auto* button = new QToolButton(floating);
        button->setIcon(icon(name));
        button->setIconSize(QSize(t.iconSize(), t.iconSize()));
        button->setCheckable(true);
        button->setChecked(checked);
        button->setToolTip(tip);
        Theme::setRole(button, Role::Ghost);
        pill->addWidget(button);
    }
    t.applyShadow(floating, Elevation::Overlay);
    column->addWidget(floating, 0, Qt::AlignLeft);
}

}
