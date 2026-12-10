#include "Card.h"

#include "StateChip.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace plynth::app {

// Builds the header, the body and the empty action row.
Card::Card(QWidget* parent) : QFrame(parent)
{
    const Theme& t = Theme::instance();
    Theme::setRole(this, Role::Card);
    setMinimumWidth(t.cardMinWidth());
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(t.panelPadding(), t.panelPadding(), t.panelPadding(), t.panelPadding());
    layout->setSpacing(t.gap());

    auto* header = new QHBoxLayout;
    header->setSpacing(t.gapTight());
    icon_ = new QLabel(this);
    icon_->hide();
    title_ = new ElideLabel(this);
    t.setText(title_, TextRole::Heading);
    title_->hide();
    state_ = new StateChip(this);
    state_->setFocusPolicy(Qt::NoFocus);
    state_->hide();
    header->addWidget(icon_);
    header->addWidget(title_, 1);
    header->addWidget(state_);
    layout->addLayout(header);

    body_ = new QVBoxLayout;
    body_->setSpacing(t.gapTight());
    layout->addLayout(body_, 1);

    actions_ = new QWidget(this);
    auto* row = new QHBoxLayout(actions_);
    row->setContentsMargins(0, t.unit(), 0, 0);
    row->setSpacing(t.gapTight());
    left_ = new QHBoxLayout;
    right_ = new QHBoxLayout;
    left_->setSpacing(t.gapTight());
    right_->setSpacing(t.gapTight());
    row->addLayout(left_);
    row->addStretch(1);
    row->addLayout(right_);
    actions_->hide();
    layout->addWidget(actions_);
}

// Sets the title and, when named, the icon before it.
void Card::setTitle(const QString& title, std::string_view iconName)
{
    const Theme& t = Theme::instance();
    title_->setText(title);
    title_->setVisible(!title.isEmpty());
    if (!iconName.empty()) {
        icon_->setPixmap(iconPixmap(iconName, t.iconSize(), t.text(), devicePixelRatioF()));
        icon_->show();
    } else {
        icon_->hide();
    }
}

// Shows a state chip in the header; empty text hides it.
void Card::setState(Tone tone, const QString& text)
{
    state_->setState(tone, text);
    state_->setVisible(!text.isEmpty());
}

// The layout the caller fills.
QVBoxLayout* Card::body()
{
    return body_;
}

// Danger goes bottom left; the main action bottom right; other actions just left of the main one.
QPushButton* Card::addAction(const QString& text, Role role)
{
    auto* button = new QPushButton(text, actions_);
    Theme::setRole(button, role);
    if (role == Role::Danger)
        left_->addWidget(button);
    else if (role == Role::Primary)
        right_->addWidget(button);
    else
        right_->insertWidget(secondaryCount_++, button);
    actions_->show();
    return button;
}

}
