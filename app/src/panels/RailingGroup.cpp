#include "RailingGroup.h"

#include "canvas/RailingPaint.h"
#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/RailingTool.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Railings.h>
#include <plynth/core/commands/RailingCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted title that spans the page, above a group of rows.
void addTitle(QGridLayout* grid, const QString& title)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(title, grid->parentWidget());
    label->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int row = grid->rowCount();
    grid->addWidget(label, row, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(row, t.unit() * 6);
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip, QLabel** out = nullptr)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    if (out != nullptr)
        *out = name;
    return row;
}

// Adds a row with a text value, in JetBrains Mono unless mono is false.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip, bool mono = true)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    value->setFont(mono ? t.monoFont(t.sizeNormal()) : t.uiFont(t.sizeNormal()));
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// Adds a row with a metre spin box in JetBrains Mono that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        QLabel** nameOut = nullptr)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, nameOut);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.05);
    spin->setSuffix(QObject::tr(" m"));
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    return spin;
}

// Adds a row with a drop down list.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* combo = new QComboBox(grid->parentWidget());
    combo->setFont(t.uiFont(t.sizeNormal()));
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    return combo;
}

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

}

// Adds the rows of the group and connects each one to an edit of the selected railing.
RailingGroup::RailingGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                           QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Railing"));
    id_ = addValue(grid, tr("Id"), tr("The id of this railing. The build names its part after it."));
    style_ = addCombo(grid, tr("Style"),
                      tr("How the railing is made: posts and rails, spindles, flat bars, glass panels, cables or a half "
                         "wall. The height must suit the style."));
    for (const plynth::RailingStyle* style : plynth::allRailingStyles()) {
        const std::string id(style->id());
        style_->addItem(fromCore(style->name()), fromCore(id));
        style_->setItemData(style_->count() - 1, railingStyleTip(id), Qt::ToolTipRole);
    }
    height_ = addSpin(grid, tr("Height"), plynth::kMinDrawnRailingHeight, plynth::kMaxDrawnRailingHeight,
                      tr("Height of the top of the railing above what it stands on, within what its style allows"));
    host_ = addCombo(grid, tr("Stands on"),
                     tr("A deck of this floor the railing stands on, or the floor at its base height. On a deck it "
                        "follows the deck's top."));
    base_ = addSpin(grid, tr("Base"), 0.0, plynth::kMaxRailingBase,
                    tr("Height of the foot of the railing above the floor's level, when it stands on no deck"),
                    &baseLabel_);
    closed_ = new QCheckBox(tr("Closed loop"), grid->parentWidget());
    closed_->setFont(t.uiFont(t.sizeNormal()));
    closed_->setStyle(t.controlStyle());
    closed_->setToolTip(tr("Join the last point back to the first, round a whole balcony or terrace. Needs at least "
                           "three points."));
    grid->addWidget(closed_, grid->rowCount(), 1);
    line_ = addValue(grid, tr("Line"),
                     tr("How many points the line has and how long it is. Drag a point on the plan to move it, or the "
                        "line to move all of it."));

    addTitle(grid, tr("Your own assets"));
    postAsset_ = addCombo(grid, tr("Post asset"),
                          tr("A catalog asset set at every post place instead of the style's posts. Rails and the shoe "
                             "stay. None keeps the style's posts."));
    panelAsset_ = addCombo(grid, tr("Panel asset"),
                           tr("A catalog asset repeated between the posts instead of the style's bars, spindles, glass "
                              "or cables. It is stretched to fill each gap. None keeps the style's infill."));

    addTitle(grid, tr("Materials"));
    material_ = addValue(grid, tr("Railing"),
                         tr("The material of the posts, rails, bars and shoe. Without one, the project default for "
                            "railings shows, set on the project page."),
                         false);
    glassMaterial_ = addValue(grid, tr("Glass"),
                              tr("The material of the glass panels. Without one, the project default for glass shows."),
                              false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    problems_->setToolTip(tr("What is wrong with this railing now, as the build would report it"));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {style_, height_, host_, base_, closed_, postAsset_, panelAsset_};
    for (QDoubleSpinBox* spin : {height_, base_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(style_, &QComboBox::activated, this, [this](int index) {
        const std::string id = style_->itemData(index).toString().toStdString();
        edit(
            [id](plynth::Railing& railing) {
                railing.style = id;
                if (const plynth::RailingStyle* style = plynth::findRailingStyle(id))
                    railing.height = std::clamp(railing.height, style->minHeight(), style->maxHeight());
            },
            false);
    });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        edit([value](plynth::Railing& railing) { railing.height = value; }, true);
    });
    connect(host_, &QComboBox::activated, this, [this](int index) {
        const QString deck = host_->itemData(index).toString();
        edit(
            [deck](plynth::Railing& railing) {
                if (deck.isEmpty())
                    railing.host.reset();
                else
                    railing.host = deck.toStdString();
            },
            false);
    });
    connect(base_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        edit([value](plynth::Railing& railing) { railing.base = value; }, true);
    });
    const auto assetPicked = [this](QComboBox* box, bool post) {
        connect(box, &QComboBox::activated, this, [this, box, post](int index) {
            const QString id = box->itemData(index).toString();
            edit(
                [id, post](plynth::Railing& railing) {
                    std::optional<std::string>& slot = post ? railing.postAsset : railing.panelAsset;
                    if (id.isEmpty())
                        slot.reset();
                    else
                        slot = id.toStdString();
                },
                false);
        });
    };
    assetPicked(postAsset_, true);
    assetPicked(panelAsset_, false);
    connect(closed_, &QCheckBox::clicked, this, [this](bool on) {
        edit([on](plynth::Railing& railing) { railing.closed = on; }, false);
    });
}

// A new visit to a box starts a new undo step.
bool RailingGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The railing the selection names on the shown floor, or null.
const plynth::Railing* RailingGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Railing)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findRailing(*floor, selection_.id().toStdString()) : nullptr;
}

// Lists None and every catalog asset in a picker, and marks the current one. An asset that is no longer in the
// catalog stays listed so the railing's value is not hidden.
void RailingGroup::fillAssets(QComboBox* box, const std::optional<std::string>& current)
{
    const QSignalBlocker blocker(box);
    box->clear();
    box->addItem(tr("None"), QString());
    const plynth::AssetCatalog* catalog = controller_.library() ? controller_.library()->catalog() : nullptr;
    if (catalog != nullptr) {
        for (const plynth::AssetRecord& asset : catalog->search(plynth::AssetQuery{})) {
            if (asset.state != plynth::AssetState::Ready)
                continue;
            box->addItem(fromCore(asset.name), fromCore(asset.id));
            box->setItemData(box->count() - 1, fromCore(asset.id), Qt::ToolTipRole);
        }
    }
    int index = 0;
    if (current) {
        index = box->findData(fromCore(*current));
        if (index < 0) {
            box->addItem(tr("%1, not in the catalog").arg(fromCore(*current)), fromCore(*current));
            index = box->count() - 1;
        }
    }
    box->setCurrentIndex(index);
}

// Runs SetRailingCommand with the selected railing after a change. Edits from one visit to a box merge into one
// undo step. The rows go back to the real values on a refusal.
void RailingGroup::edit(const std::function<void(plynth::Railing&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::Railing* railing = selected();
    if (railing == nullptr)
        return;
    plynth::Railing values = *railing;
    change(values);
    if (values == *railing)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = railing->id;
    if (!controller_.run(std::make_unique<plynth::SetRailingCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Fills the rows from the selected railing.
void RailingGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Railing* railing = selected();
    if (floor == nullptr || railing == nullptr)
        return;
    refreshing_ = true;
    id_->setText(fromCore(railing->id));

    {
        const QSignalBlocker blocker(style_);
        int index = style_->findData(fromCore(railing->style));
        for (int i = style_->count() - 1; i >= 0; --i)
            if (i != index && plynth::findRailingStyle(style_->itemData(i).toString().toStdString()) == nullptr)
                style_->removeItem(i);
        index = style_->findData(fromCore(railing->style));
        if (index < 0) {
            style_->addItem(tr("%1, not installed").arg(fromCore(railing->style)), fromCore(railing->style));
            index = style_->count() - 1;
        }
        style_->setCurrentIndex(index);
    }

    const plynth::RailingStyle* style = plynth::findRailingStyle(railing->style);
    {
        const QSignalBlocker blocker(height_);
        height_->setRange(style ? style->minHeight() : plynth::kMinDrawnRailingHeight,
                          style ? style->maxHeight() : plynth::kMaxDrawnRailingHeight);
    }
    height_->setToolTip(tr("Height of the top of the railing above what it stands on. %1.")
                            .arg(railingStyleTip(railing->style)));
    setSpin(height_, railing->height);

    {
        const QSignalBlocker blocker(host_);
        host_->clear();
        host_->addItem(tr("The floor, at its base"), QString());
        for (const plynth::Deck& deck : floor->decks)
            host_->addItem(tr("Deck %1").arg(fromCore(deck.id)), fromCore(deck.id));
        if (railing->host && plynth::findDeck(*floor, *railing->host) == nullptr)
            host_->addItem(tr("Deck %1, gone").arg(fromCore(*railing->host)), fromCore(*railing->host));
        host_->setCurrentIndex(railing->host ? std::max(0, host_->findData(fromCore(*railing->host))) : 0);
    }
    const bool onDeck = railing->host && plynth::findDeck(*floor, *railing->host) != nullptr;
    setSpin(base_, railing->base);
    base_->setVisible(!onDeck);
    baseLabel_->setVisible(!onDeck);

    {
        const QSignalBlocker blocker(closed_);
        closed_->setChecked(railing->closed);
    }
    double length = 0.0;
    for (std::size_t i = 1; i < railing->points.size(); ++i)
        length += std::hypot(railing->points[i].x - railing->points[i - 1].x,
                             railing->points[i].y - railing->points[i - 1].y);
    if (railing->closed && railing->points.size() >= 3)
        length += std::hypot(railing->points.front().x - railing->points.back().x,
                             railing->points.front().y - railing->points.back().y);
    line_->setText(tr("%1 points, %2 m").arg(railing->points.size()).arg(length, 0, 'f', 2));

    fillAssets(postAsset_, railing->postAsset);
    fillAssets(panelAsset_, railing->panelAsset);

    const QString fallback = tr("Project default");
    material_->setText(railing->material ? fromCore(*railing->material) : fallback);
    glassMaterial_->setText(railing->glassMaterial ? fromCore(*railing->glassMaterial) : fallback);

    const QStringList problems = railingProblemTexts(*floor, *railing);
    problems_->setText(problems.join(QLatin1Char('\n')));
    problems_->setVisible(!problems.isEmpty());
    refreshing_ = false;
}

}
