#include "GalleryPage.h"

#include "Card.h"
#include "EmptyState.h"
#include "ProgressLine.h"
#include "SegmentedTabs.h"
#include "StateChip.h"
#include "theme/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace plynth::app {

namespace {

// A row of buttons in one role: normal, checked, disabled and focused.
QWidget* roleRow(Role role, const QString& name, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* row = new QWidget(parent);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.gapTight());
    auto* label = new QLabel(name, row);
    t.setText(label, TextRole::Label);
    label->setFixedWidth(t.labelColumn());
    line->addWidget(label);
    const QStringList states{QStringLiteral("Normal"), QStringLiteral("Checked"), QStringLiteral("Disabled")};
    for (int i = 0; i < states.size(); ++i) {
        auto* button = new QPushButton(states[i], row);
        Theme::setRole(button, role);
        button->setCheckable(i == 1);
        button->setChecked(i == 1);
        button->setEnabled(i != 2);
        line->addWidget(button);
    }
    line->addStretch(1);
    return row;
}

// A column of every role, text role, tone and field on one surface step.
QWidget* surfaceColumn(Elevation level, const QString& title, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* column = new QWidget(parent);
    column->setAutoFillBackground(true);
    QPalette palette = column->palette();
    palette.setColor(QPalette::Window, t.surface(level));
    column->setPalette(palette);
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(t.panelPadding(), t.panelPadding(), t.panelPadding(), t.panelPadding());
    layout->setSpacing(t.gap());

    auto* heading = new QLabel(title, column);
    t.setText(heading, TextRole::Title);
    layout->addWidget(heading);

    const std::pair<TextRole, QString> roles[] = {
        {TextRole::Display, QStringLiteral("Display 28")}, {TextRole::Title, QStringLiteral("Title 20")},
        {TextRole::Heading, QStringLiteral("Heading 15")}, {TextRole::Body, QStringLiteral("Body 13")},
        {TextRole::Label, QStringLiteral("Label 13")},     {TextRole::Small, QStringLiteral("Small 12")},
        {TextRole::Caption, QStringLiteral("Caption 11")}, {TextRole::Mono, QStringLiteral("Mono 12.50 m")},
        {TextRole::MonoStrong, QStringLiteral("MonoStrong 3.20 m")}};
    for (const auto& [role, text] : roles) {
        auto* label = new QLabel(text, column);
        t.setText(label, role);
        layout->addWidget(label);
    }

    const std::pair<Role, QString> buttons[] = {
        {Role::Primary, QStringLiteral("Primary")}, {Role::Secondary, QStringLiteral("Secondary")},
        {Role::Ghost, QStringLiteral("Ghost")},     {Role::Danger, QStringLiteral("Danger")},
        {Role::Link, QStringLiteral("Link")},       {Role::SegmentTab, QStringLiteral("Segment tab")},
        {Role::PillTab, QStringLiteral("Pill tab")}, {Role::ToolButton, QStringLiteral("Tool button")}};
    for (const auto& [role, name] : buttons)
        layout->addWidget(roleRow(role, name, column));

    auto* chips = new QHBoxLayout;
    const std::pair<Tone, QString> tones[] = {
        {Tone::Neutral, QStringLiteral("Neutral")}, {Tone::Accent, QStringLiteral("Accent")},
        {Tone::Working, QStringLiteral("Working")}, {Tone::Success, QStringLiteral("Success")},
        {Tone::Warning, QStringLiteral("Warning")}, {Tone::Danger, QStringLiteral("Danger")}};
    for (const auto& [tone, name] : tones) {
        auto* chip = new StateChip(column);
        chip->setState(tone, name, tone == Tone::Working);
        chips->addWidget(chip);
    }
    chips->addStretch(1);
    layout->addLayout(chips);

    auto* tabs = new SegmentedTabs(column);
    tabs->addTab(QStringLiteral("Plan"), QStringLiteral("1"));
    tabs->addTab(QStringLiteral("3D"), QStringLiteral("2"));
    tabs->addTab(QStringLiteral("Export"), QStringLiteral("3"));
    tabs->setBadge(2, 2, Tone::Warning);
    layout->addWidget(tabs);

    auto* field = new QLineEdit(QStringLiteral("2.70"), column);
    layout->addWidget(field);
    auto* combo = new QComboBox(column);
    combo->addItems({QStringLiteral("Gable"), QStringLiteral("Hip")});
    layout->addWidget(combo);
    auto* check = new QCheckBox(QStringLiteral("Check box"), column);
    check->setChecked(true);
    layout->addWidget(check);

    auto* progress = new ProgressLine(column);
    progress->start(QStringLiteral("Build"));
    progress->setStep(QStringLiteral("Making collision"), 2, 5, 42);
    progress->setCancel([]() {});
    layout->addWidget(progress);

    auto* card = new Card(column);
    card->setTitle(QStringLiteral("Card title"), "export");
    card->setState(Tone::Success, QStringLiteral("Ready"));
    card->addAction(QStringLiteral("Remove"), Role::Danger);
    card->addAction(QStringLiteral("Check"), Role::Secondary);
    card->addAction(QStringLiteral("Export"), Role::Primary);
    layout->addWidget(card);

    layout->addWidget(new EmptyState("assets", QStringLiteral("Nothing here yet."), column));
    layout->addStretch(1);
    return column;
}

}

// Lays out the gallery on panel and on raised, side by side, in a scroll area.
GalleryPage::GalleryPage(QWidget* parent) : QWidget(parent)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* inner = new QWidget(scroll);
    auto* row = new QHBoxLayout(inner);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(surfaceColumn(Elevation::Panel, QStringLiteral("On panel"), inner), 1);
    row->addWidget(surfaceColumn(Elevation::Raised, QStringLiteral("On raised"), inner), 1);
    scroll->setWidget(inner);
    outer->addWidget(scroll);
}

}
