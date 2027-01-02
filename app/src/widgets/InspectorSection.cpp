#include "InspectorSection.h"

#include "theme/Icons.h"
#include "theme/Theme.h"

#include <QAbstractSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

namespace {

// The fold of each section the user changed, by title: true when folded. Filled from the settings at start.
QHash<QString, bool>& keptFolds()
{
    static QHash<QString, bool> folds;
    return folds;
}

// What to call when a kept fold changes, so the app saves it.
std::function<void(const QHash<QString, bool>&)>& foldsChanged()
{
    static std::function<void(const QHash<QString, bool>&)> changed;
    return changed;
}

// Keeps a unit label at the right end inside its line edit when the edit changes size.
class UnitPlacer : public QObject {
public:
    UnitPlacer(QLineEdit* field, QLabel* unit) : QObject(field), field_(field), unit_(unit) { place(); }

    // Moves the unit when the field is resized or shown.
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == field_ && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
            place();
        return false;
    }

private:
    // Puts the unit at the right end, centred in height, and keeps the text clear of it.
    void place()
    {
        const int pad = Theme::instance().gapTight();
        const QSize hint = unit_->sizeHint();
        unit_->setGeometry(field_->width() - hint.width() - pad, (field_->height() - hint.height()) / 2, hint.width(),
                           hint.height());
        field_->setTextMargins(0, 0, hint.width() + pad / 2, 0);
    }

    QLineEdit* field_;
    QLabel* unit_;
};

}

// Builds the header and the empty label grid.
InspectorSection::InspectorSection(const QString& title, QWidget* parent) : QWidget(parent), title_(title)
{
    const Theme& t = Theme::instance();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(t.gapTight());

    header_ = new QToolButton(this);
    header_->setText(title);
    header_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header_->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    header_->setCheckable(false);
    header_->setAutoRaise(true);
    header_->setCursor(Qt::PointingHandCursor);
    Theme::setRole(header_, Role::SectionHeader);
    t.setText(header_, TextRole::Caption);
    layout->addWidget(header_);

    body_ = new QWidget(this);
    grid_ = new QGridLayout(body_);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(t.gap());
    grid_->setVerticalSpacing(t.rowHeight() - t.controlHeight());
    grid_->setColumnMinimumWidth(0, t.labelColumn());
    grid_->setColumnStretch(1, 1);
    layout->addWidget(body_);

    connect(header_, &QToolButton::clicked, this, [this] {
        setFolded(!folded());
        if (kept_) {
            keptFolds().insert(title_, folded());
            if (foldsChanged())
                foldsChanged()(keptFolds());
        }
    });
    updateHeader();
}

// Adds a labelled row on the grid.
void InspectorSection::addRow(const QString& label, QWidget* field, const QString& unit)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, body_);
    t.setText(name, TextRole::Label);
    Theme::setRole(name, Role::Hint);
    name->setFixedWidth(t.labelColumn());
    // A label wider than its column takes more lines instead of being cut off.
    const QRect lines = name->fontMetrics().boundingRect(QRect(0, 0, t.labelColumn(), QWIDGETSIZE_MAX), Qt::TextWordWrap, label);
    name->setWordWrap(name->fontMetrics().horizontalAdvance(label) > t.labelColumn());
    name->setMinimumHeight(std::max(t.controlHeight(), lines.height()));
    name->setBuddy(field);
    grid_->addWidget(name, rows_, 0, Qt::AlignLeft | Qt::AlignVCenter);
    grid_->addWidget(field, rows_, 1);
    if (!unit.isEmpty()) {
        if (auto* edit = qobject_cast<QLineEdit*>(field)) {
            auto* unitLabel = new QLabel(unit, edit);
            t.setText(unitLabel, TextRole::Mono);
            Theme::setRole(unitLabel, Role::FieldUnit);
            unitLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
            edit->installEventFilter(new UnitPlacer(edit, unitLabel));
        } else {
            // Spin boxes and other fields show the unit just after them on the same row.
            auto* unitLabel = new QLabel(unit, body_);
            t.setText(unitLabel, TextRole::Mono);
            Theme::setRole(unitLabel, Role::FieldUnit);
            grid_->addWidget(unitLabel, rows_, 2);
        }
    }
    ++rows_;
}

// Adds a full width row.
void InspectorSection::addWide(QWidget* widget)
{
    grid_->addWidget(widget, rows_, 0, 1, 3);
    ++rows_;
}

// Folds or opens the section.
void InspectorSection::setFolded(bool folded)
{
    if (folded == this->folded())
        return;
    body_->setVisible(!folded);
    updateHeader();
    emit foldedChanged(folded);
}

// True when the rows are hidden.
bool InspectorSection::folded() const
{
    return body_->isHidden();
}

// Marks the section as advanced and gives it the fold the user left it in, or folded the first time.
void InspectorSection::setAdvanced(bool advanced)
{
    advanced_ = advanced;
    if (!advanced)
        return;
    setFolded(true);
    keepFold();
}

// Applies the kept fold of this title, if the user ever changed one, and keeps the user's changes from now on.
void InspectorSection::keepFold()
{
    kept_ = true;
    const auto it = keptFolds().constFind(title_);
    if (it != keptFolds().cend())
        setFolded(it.value());
}

// Shows another title in the header and its tooltip.
void InspectorSection::setTitle(const QString& title)
{
    header_->setText(title);
    updateHeader();
}

// Takes the folds saved by earlier runs and the call that saves a change.
void InspectorSection::setKeptFolds(const QHash<QString, bool>& folds,
                                    std::function<void(const QHash<QString, bool>&)> changed)
{
    keptFolds() = folds;
    foldsChanged() = std::move(changed);
}

// Points the chevron down when open and right when folded.
void InspectorSection::updateHeader()
{
    header_->setIcon(icon(folded() ? "chevron-right" : "chevron-down"));
    header_->setToolTip(folded() ? tr("Show %1").arg(header_->text()) : tr("Hide %1").arg(header_->text()));
}

}
