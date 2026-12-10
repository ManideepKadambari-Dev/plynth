#include "SegmentedTabs.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

#include <algorithm>

namespace plynth::app {

namespace {

// A tab button whose size comes from the labels laid out inside it.
class SegmentButton : public QPushButton {
public:
    explicit SegmentButton(QWidget* parent) : QPushButton(parent) {}

    // The width of the key, text and badge, at the theme's control height.
    QSize sizeHint() const override
    {
        const QSize inner = layout() ? layout()->sizeHint() : QPushButton::sizeHint();
        return QSize(inner.width(), std::max(inner.height(), Theme::instance().controlHeight()));
    }
    QSize minimumSizeHint() const override { return sizeHint(); }
};

// A label inside a tab that lets clicks through to the button.
QLabel* tabLabel(const QString& text, QWidget* parent, TextRole role)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    Theme::instance().setText(label, role);
    return label;
}

}

// An empty row of tabs, one checked at a time.
SegmentedTabs::SegmentedTabs(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(0, 0, 0, 0);
    row_->setSpacing(t.unit());
    row_->addStretch(1);
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    connect(group_, &QButtonGroup::idClicked, this, &SegmentedTabs::setCurrent);
}

// Adds a tab at the end and returns its index. The first tab added becomes current.
int SegmentedTabs::addTab(const QString& text, const QString& key)
{
    const Theme& t = Theme::instance();
    auto* button = new SegmentButton(this);
    button->setCheckable(true);
    button->setAccessibleName(text);
    Theme::setRole(button, Role::SegmentTab);
    auto* inner = new QHBoxLayout(button);
    inner->setContentsMargins(t.gap(), 0, t.gap(), 0);
    inner->setSpacing(t.gapTight() - t.unit());
    if (!key.isEmpty()) {
        QLabel* keyLabel = tabLabel(key, button, TextRole::Small);
        Theme::setRole(keyLabel, Role::FieldUnit);
        inner->addWidget(keyLabel);
    }
    inner->addWidget(tabLabel(text, button, TextRole::Label));
    QLabel* badge = tabLabel(QString(), button, TextRole::MonoStrong);
    badge->hide();
    inner->addWidget(badge);

    const int index = static_cast<int>(tabs_.size());
    tabs_.push_back(Tab{button, badge});
    group_->addButton(button, index);
    row_->insertWidget(index, button);
    if (current_ < 0)
        setCurrent(index);
    return index;
}

// Checks a tab and says so when it changed.
void SegmentedTabs::setCurrent(int index)
{
    if (index < 0 || index >= count())
        return;
    tabs_[static_cast<size_t>(index)].button->setChecked(true);
    if (index == current_)
        return;
    current_ = index;
    emit currentChanged(index);
}

// The checked tab, or -1 when there is none.
int SegmentedTabs::current() const
{
    return current_;
}

// Shows a count on a tab.
void SegmentedTabs::setBadge(int index, int count, Tone tone)
{
    if (index < 0 || index >= this->count())
        return;
    QLabel* badge = tabs_[static_cast<size_t>(index)].badge;
    badge->setText(count > 0 ? QString::number(count) : QString());
    Theme::setTone(badge, tone);
    badge->setVisible(count > 0);
}

// Turns a tab on or off.
void SegmentedTabs::setTabEnabled(int index, bool enabled)
{
    if (QPushButton* button = tabButton(index))
        button->setEnabled(enabled);
}

// Sets a tab's tooltip.
void SegmentedTabs::setTabToolTip(int index, const QString& tip)
{
    if (QPushButton* button = tabButton(index))
        button->setToolTip(tip);
}

// The button of a tab, or null.
QPushButton* SegmentedTabs::tabButton(int index) const
{
    if (index < 0 || index >= count())
        return nullptr;
    return tabs_[static_cast<size_t>(index)].button;
}

}
