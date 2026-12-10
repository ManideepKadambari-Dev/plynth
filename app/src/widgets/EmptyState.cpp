#include "EmptyState.h"

#include "theme/Icons.h"

#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace plynth::app {

// Builds the centred icon and line.
EmptyState::EmptyState(std::string_view iconName, const QString& line, QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(t.panelPadding(), t.sectionGap(), t.panelPadding(), t.sectionGap());
    layout->setSpacing(t.gap());
    layout->addStretch(1);

    auto* picture = new QLabel(this);
    picture->setAlignment(Qt::AlignHCenter);
    picture->setPixmap(iconPixmap(iconName, t.iconSize() * 2, t.muted(), devicePixelRatioF()));
    layout->addWidget(picture);

    line_ = new QLabel(line, this);
    line_->setTextFormat(Qt::PlainText);
    line_->setWordWrap(true);
    line_->setAlignment(Qt::AlignHCenter);
    t.setText(line_, TextRole::Body);
    Theme::setRole(line_, Role::Hint);
    layout->addWidget(line_);
    layout->addStretch(1);
}

// Changes the line.
void EmptyState::setLine(const QString& line)
{
    line_->setText(line);
}

// Makes or renames the action, centred under the line.
QPushButton* EmptyState::setAction(const QString& text, Role role)
{
    if (!action_) {
        action_ = new QPushButton(this);
        auto* layout = static_cast<QVBoxLayout*>(this->layout());
        layout->insertWidget(layout->indexOf(line_) + 1, action_, 0, Qt::AlignHCenter);
    }
    action_->setText(text);
    Theme::setRole(action_, role);
    return action_;
}

}
