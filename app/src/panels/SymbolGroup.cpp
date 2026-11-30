#include "SymbolGroup.h"

#include "catalog/LibraryHost.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/SymbolAssets.h>
#include <plynth/core/detection/PlanSymbols.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <string>

namespace plynth::app {

namespace {

constexpr int kIndexRole = Qt::UserRole;
constexpr int kMaxAssets = 300;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// "kitchen_counter" becomes "Kitchen counter".
QString kindName(const std::string& kind)
{
    QString text = fromCore(kind);
    text.replace(QLatin1Char('_'), QLatin1Char(' '));
    if (!text.isEmpty())
        text[0] = text[0].toUpper();
    return text;
}

// Sets a spin box without sending a change, and only when the value differs, so typing is not disturbed.
void setSpinQuietly(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 0.0005)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

// A muted title that spans the page, above a group of rows.
QLabel* addTitle(QGridLayout* grid, const QString& title)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(title, grid->parentWidget());
    label->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int row = grid->rowCount();
    grid->addWidget(label, row, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(row, t.unit() * 6);
    return label;
}

}

// Builds the rows.
SymbolGroup::SymbolGroup(ToolController& controller, SymbolSession& session, QGridLayout* grid, QObject* parent)
    : QObject(parent), controller_(controller), session_(session)
{
    const Theme& t = Theme::instance();
    QWidget* page = grid->parentWidget();

    addTitle(grid, tr("Furniture, railings and stairs"));

    enable_ = new QCheckBox(tr("Find furniture, railings and stairs"), page);
    enable_->setFont(t.uiFont(t.sizeNormal()));
    enable_->setStyle(t.controlStyle());
    enable_->setToolTip(tr("Also look for drawn furniture, railings and stairs and list them to accept"));
    grid->addWidget(enable_, grid->rowCount(), 0, 1, 2);

    auto* scoreName = new QLabel(tr("Minimum match"), page);
    scoreName->setFont(t.uiFont(t.sizeSmall()));
    scoreName->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    minScore_ = new QDoubleSpinBox(page);
    minScore_->setRange(0.1, 1.0);
    minScore_->setSingleStep(0.05);
    minScore_->setDecimals(2);
    minScore_->setFont(t.monoFont(t.sizeNormal()));
    minScore_->setKeyboardTracking(false);
    minScore_->setStyle(t.controlStyle());
    minScore_->setToolTip(tr("How well a drawing must match a symbol to be listed. Raise it to list fewer."));
    const int scoreRow = grid->rowCount();
    grid->addWidget(scoreName, scoreRow, 0, Qt::AlignVCenter);
    grid->addWidget(minScore_, scoreRow, 1);

    status_ = new QLabel(page);
    status_->setTextFormat(Qt::PlainText);
    status_->setFont(t.uiFont(t.sizeSmall()));
    status_->setWordWrap(true);
    status_->setToolTip(tr("What symbol detection found, or why it could not run"));
    grid->addWidget(status_, grid->rowCount(), 0, 1, 2);

    furnitureList_ = addList(grid, tr("Furniture"), Kind::Furniture);
    railingList_ = addList(grid, tr("Railings"), Kind::Railing);
    stairList_ = addList(grid, tr("Stairs"), Kind::Stair);

    editTitle_ = addTitle(grid, tr("Selected proposal"));
    kindCombo_ = new QComboBox(page);
    kindCombo_->setFont(t.uiFont(t.sizeNormal()));
    kindCombo_->setStyle(t.controlStyle());
    kindCombo_->setToolTip(tr("What the drawing is. Changing it looks for an asset of the new kind."));
    for (const std::string& kind : plynth::symbolKinds())
        kindCombo_->addItem(kindName(kind), fromCore(kind));
    kindCombo_->addItem(tr("Plain footprint"), fromCore(plynth::kFootprintKind));
    addEditorRow(grid, tr("Kind"), kindCombo_, kindRow_);
    widthSpin_ = makeSpin(grid, tr("Width"), 0.1, 20.0, 0.05, tr(" m"), tr("Across the item, or across the stair"),
                          widthRow_);
    depthSpin_ = makeSpin(grid, tr("Depth"), 0.1, 20.0, 0.05, tr(" m"), tr("Front to back"), depthRow_);
    rotationSpin_ = makeSpin(grid, tr("Rotation"), 0.0, 360.0, 5.0, QString::fromUtf8("\xC2\xB0"),
                             tr("Which way the front faces, in degrees clockwise"), rotationRow_);
    rotationSpin_->setDecimals(1);
    rotationSpin_->setWrapping(true);
    heightSpin_ = makeSpin(grid, tr("Height"), 0.3, 3.0, 0.05, tr(" m"), tr("The height of the railing"),
                           heightRow_);
    assetCombo_ = new QComboBox(page);
    assetCombo_->setFont(t.uiFont(t.sizeNormal()));
    assetCombo_->setStyle(t.controlStyle());
    assetCombo_->setToolTip(tr("The library asset this becomes. Furniture without one is not added."));
    addEditorRow(grid, tr("Asset"), assetCombo_, assetRow_);
    assetNote_ = new QLabel(page);
    assetNote_->setTextFormat(Qt::PlainText);
    assetNote_->setFont(t.uiFont(t.sizeSmall()));
    assetNote_->setWordWrap(true);
    assetNote_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(assetNote_, grid->rowCount(), 0, 1, 2);
    assetRow_.push_back(assetNote_);

    addButton_ = new QPushButton(tr("Add furniture, railings and stairs"), page);
    addButton_->setToolTip(tr("Add the ticked proposals to the plan as one step"));
    grid->addWidget(addButton_, grid->rowCount(), 0, 1, 2);

    connect(enable_, &QCheckBox::toggled, this, [this](bool on) {
        if (!refreshing_)
            session_.setEnabled(on);
    });
    connect(minScore_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_)
            return;
        plynth::SymbolParams params = session_.params();
        params.minScore = value;
        session_.setParams(params);
    });
    connect(kindCombo_, &QComboBox::activated, this, [this](int index) {
        if (!refreshing_ && session_.selectedKind() == Kind::Furniture && session_.selectedIndex() >= 0)
            session_.setFurnitureKind(session_.selectedIndex(), kindCombo_->itemData(index).toString().toStdString());
    });
    connect(widthSpin_, &QDoubleSpinBox::valueChanged, this, [this]() { sizeEdited(); });
    connect(depthSpin_, &QDoubleSpinBox::valueChanged, this, [this]() { sizeEdited(); });
    connect(rotationSpin_, &QDoubleSpinBox::valueChanged, this, [this]() { rotationEdited(); });
    connect(heightSpin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (!refreshing_ && session_.selectedKind() == Kind::Railing && session_.selectedIndex() >= 0)
            session_.setRailingHeight(session_.selectedIndex(), value);
    });
    connect(assetCombo_, &QComboBox::activated, this, [this](int index) {
        if (!refreshing_ && session_.selectedKind() == Kind::Furniture && session_.selectedIndex() >= 0)
            session_.setFurnitureAsset(session_.selectedIndex(), assetCombo_->itemData(index).toString().toStdString());
    });
    connect(addButton_, &QPushButton::clicked, this, [this]() { session_.accept(); });

}

// Adds a titled list that lists the proposals of one kind.
QListWidget* SymbolGroup::addList(QGridLayout* grid, const QString& title, Kind kind)
{
    const Theme& t = Theme::instance();
    addTitle(grid, title);
    auto* list = new QListWidget(grid->parentWidget());
    list->setFont(t.uiFont(t.sizeNormal()));
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setMaximumHeight(t.unit() * 30);
    list->setMinimumHeight(t.unit() * 12);
    list->setToolTip(tr("Untick a proposal to leave it out. Select one to edit it."));
    grid->addWidget(list, grid->rowCount(), 0, 1, 2);
    connect(list, &QListWidget::itemChanged, this, [this, list, kind]() { listTicked(list, kind); });
    connect(list, &QListWidget::currentRowChanged, this, [this, list, kind]() { listSelected(list, kind); });
    return list;
}

// Adds a label and a field for the editor and remembers both, so the row can be hidden.
void SymbolGroup::addEditorRow(QGridLayout* grid, const QString& label, QWidget* field,
                               std::vector<QWidget*>& rowWidgets)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(field, row, 1);
    rowWidgets = {name, field};
}

// Adds a spin box row for the editor.
QDoubleSpinBox* SymbolGroup::makeSpin(QGridLayout* grid, const QString& label, double min, double max, double step,
                                      const QString& suffix, const QString& tip, std::vector<QWidget*>& rowWidgets)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(suffix);
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    addEditorRow(grid, label, spin, rowWidgets);
    return spin;
}

// Writes the width and depth boxes to the selected furniture or stair.
void SymbolGroup::sizeEdited()
{
    const int index = session_.selectedIndex();
    if (refreshing_ || index < 0)
        return;
    if (session_.selectedKind() == Kind::Furniture)
        session_.setFurnitureSize(index, widthSpin_->value(), depthSpin_->value());
    else if (session_.selectedKind() == Kind::Stair)
        session_.setStairWidth(index, widthSpin_->value());
}

// Writes the rotation box to the selected furniture or stair.
void SymbolGroup::rotationEdited()
{
    const int index = session_.selectedIndex();
    if (refreshing_ || index < 0 || session_.selectedKind() == Kind::Railing)
        return;
    session_.setRotation(session_.selectedKind(), index, rotationSpin_->value());
}

// A tick was changed in a list: passes it to the session.
void SymbolGroup::listTicked(QListWidget* list, Kind kind)
{
    if (refreshing_)
        return;
    for (int row = 0; row < list->count(); ++row) {
        const QListWidgetItem* item = list->item(row);
        if (!(item->flags() & Qt::ItemIsUserCheckable))
            continue;
        const int index = item->data(kIndexRole).toInt();
        const bool ticked = item->checkState() == Qt::Checked;
        const plynth::SymbolProposals& found = session_.proposals();
        const bool was = kind == Kind::Furniture ? found.furniture[static_cast<std::size_t>(index)].accepted
                         : kind == Kind::Railing ? found.railings[static_cast<std::size_t>(index)].accepted
                                                 : found.stairs[static_cast<std::size_t>(index)].accepted;
        if (was != ticked) {
            session_.setAccepted(kind, index, ticked);
            return;
        }
    }
}

// A row was selected in a list: the other lists let go, and the session selects it.
void SymbolGroup::listSelected(QListWidget* list, Kind kind)
{
    if (refreshing_)
        return;
    const QListWidgetItem* item = list->currentItem();
    if (item == nullptr)
        return;
    refreshing_ = true;
    for (QListWidget* other : {furnitureList_, railingList_, stairList_})
        if (other != list)
            other->setCurrentRow(-1);
    refreshing_ = false;
    session_.select(kind, item->data(kIndexRole).toInt());
}

// Fills a list from the session. Rows are updated in place when their number is the same, so a tick being
// clicked is never deleted under the mouse.
void SymbolGroup::fillList(QListWidget* list, Kind kind)
{
    const plynth::SymbolProposals& found = session_.proposals();
    const std::size_t count = kind == Kind::Furniture ? found.furniture.size()
                              : kind == Kind::Railing ? found.railings.size()
                                                      : found.stairs.size();
    const bool rebuild = static_cast<std::size_t>(list->count()) != count;
    if (rebuild)
        list->clear();
    for (std::size_t i = 0; i < count; ++i) {
        QString text;
        plynth::ProposalState state = plynth::ProposalState::New;
        bool accepted = true;
        if (kind == Kind::Furniture) {
            const plynth::ProposedFurniture& f = found.furniture[i];
            text = QStringLiteral("f%1  %2  %3 x %4 m")
                       .arg(i + 1)
                       .arg(f.kind == plynth::kFootprintKind ? tr("Footprint") : kindName(f.kind))
                       .arg(f.width, 0, 'f', 2)
                       .arg(f.depth, 0, 'f', 2);
            if (f.asset.empty())
                text += tr("  needs an asset");
            state = f.state;
            accepted = f.accepted;
        } else if (kind == Kind::Railing) {
            const plynth::ProposedRailing& r = found.railings[i];
            double length = 0.0;
            for (std::size_t k = 1; k < r.points.size(); ++k)
                length += std::hypot(r.points[k].x - r.points[k - 1].x, r.points[k].y - r.points[k - 1].y);
            text = QStringLiteral("r%1  %2 m").arg(i + 1).arg(length, 0, 'f', 2);
            state = r.state;
            accepted = r.accepted;
        } else {
            const plynth::ProposedStair& s = found.stairs[i];
            text = QStringLiteral("s%1  %2 m wide, %3 treads").arg(i + 1).arg(s.width, 0, 'f', 2).arg(s.treads);
            if (!s.directionKnown)
                text += tr("  check the direction");
            state = s.state;
            accepted = s.accepted;
        }
        const bool existing = state != plynth::ProposalState::New;
        if (existing)
            text += tr("  already on the plan");
        QListWidgetItem* item = rebuild ? new QListWidgetItem(list) : list->item(static_cast<int>(i));
        item->setText(text);
        item->setData(kIndexRole, static_cast<int>(i));
        item->setFlags(existing ? Qt::ItemFlags(Qt::ItemIsSelectable)
                                : Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(!existing && accepted ? Qt::Checked : Qt::Unchecked);
    }
    if (rebuild && session_.selectedKind() == kind && session_.selectedIndex() >= 0 &&
        session_.selectedIndex() < list->count())
        list->setCurrentRow(session_.selectedIndex());
}

// Fills the asset list for the selected furniture: the assets of its kind, or all of them for a footprint.
void SymbolGroup::refillAssets(const QString& key)
{
    assetKey_ = key;
    const QSignalBlocker blocker(assetCombo_);
    assetCombo_->clear();
    assetCombo_->addItem(tr("None"), QString());
    LibraryHost* library = controller_.library();
    const int index = session_.selectedIndex();
    const plynth::SymbolProposals& found = session_.proposals();
    if (library == nullptr || library->catalog() == nullptr || index < 0 ||
        static_cast<std::size_t>(index) >= found.furniture.size())
        return;
    const plynth::ProposedFurniture& f = found.furniture[static_cast<std::size_t>(index)];
    plynth::AssetQuery query;
    if (const auto rule = plynth::symbolAssetRule(f.kind))
        query.category = rule->category;
    query.limit = kMaxAssets;
    bool listed = false;
    for (const plynth::AssetRecord& record : library->catalog()->search(query)) {
        if (record.state == plynth::AssetState::Broken || !plynth::isMeasured(record.size))
            continue;
        assetCombo_->addItem(fromCore(record.name), fromCore(record.id));
        listed = listed || record.id == f.asset;
    }
    if (!f.asset.empty() && !listed)
        assetCombo_->addItem(fromCore(f.asset), fromCore(f.asset));
}

// Shows the selected proposal in the editor, with only the rows its kind uses.
void SymbolGroup::refreshEditor(bool readOnly)
{
    const plynth::SymbolProposals& found = session_.proposals();
    const Kind kind = session_.selectedKind();
    const int index = session_.selectedIndex();
    const auto at = static_cast<std::size_t>(std::max(index, 0));
    const bool valid = index >= 0 && at < (kind == Kind::Furniture ? found.furniture.size()
                                           : kind == Kind::Railing ? found.railings.size()
                                                                   : found.stairs.size());
    const auto show = [](const std::vector<QWidget*>& row, bool on) {
        for (QWidget* widget : row)
            widget->setVisible(on);
    };
    const bool furniture = valid && kind == Kind::Furniture;
    const bool railing = valid && kind == Kind::Railing;
    const bool stair = valid && kind == Kind::Stair;
    editTitle_->setVisible(valid);
    show(kindRow_, furniture);
    show(widthRow_, furniture || stair);
    show(depthRow_, furniture);
    show(rotationRow_, furniture || stair);
    show(heightRow_, railing);
    show(assetRow_, furniture);
    if (!valid)
        return;

    if (furniture) {
        const plynth::ProposedFurniture& f = found.furniture[at];
        editTitle_->setText(tr("Furniture f%1").arg(index + 1));
        const int kindIndex = kindCombo_->findData(fromCore(f.kind));
        if (kindIndex >= 0 && kindCombo_->currentIndex() != kindIndex) {
            const QSignalBlocker blocker(kindCombo_);
            kindCombo_->setCurrentIndex(kindIndex);
        }
        setSpinQuietly(widthSpin_, f.width);
        setSpinQuietly(depthSpin_, f.depth);
        setSpinQuietly(rotationSpin_, f.rotation);
        const QString key = QStringLiteral("%1:%2").arg(index).arg(fromCore(f.kind));
        if (key != assetKey_)
            refillAssets(key);
        const int assetIndex = assetCombo_->findData(fromCore(f.asset));
        if (assetIndex >= 0 && assetCombo_->currentIndex() != assetIndex) {
            const QSignalBlocker blocker(assetCombo_);
            assetCombo_->setCurrentIndex(assetIndex);
        }
        const bool noLibrary = controller_.library() == nullptr || controller_.library()->catalog() == nullptr;
        assetCombo_->setEnabled(!readOnly && !noLibrary);
        assetNote_->setText(noLibrary ? tr("There is no library, so no asset can be picked.")
                            : f.asset.empty() ? tr("Pick an asset or this piece is not added.")
                                              : QString());
        assetNote_->setVisible(!assetNote_->text().isEmpty());
    } else if (railing) {
        editTitle_->setText(tr("Railing r%1").arg(index + 1));
        setSpinQuietly(heightSpin_, found.railings[at].height);
        assetKey_.clear();
    } else {
        editTitle_->setText(tr("Stair s%1").arg(index + 1));
        setSpinQuietly(widthSpin_, found.stairs[at].width);
        setSpinQuietly(rotationSpin_, found.stairs[at].rotation);
        assetKey_.clear();
    }
}

// Shows what the session has now.
void SymbolGroup::refresh(bool readOnly)
{
    refreshing_ = true;
    {
        const QSignalBlocker blocker(enable_);
        enable_->setChecked(session_.enabled());
    }
    setSpinQuietly(minScore_, session_.params().minScore);
    const bool on = session_.enabled();
    minScore_->setEnabled(on && !readOnly);
    status_->setVisible(on);
    status_->setText(session_.statusText());
    const Theme& t = Theme::instance();
    status_->setStyleSheet(QStringLiteral("color: %1;")
                               .arg((session_.statusIsRefusal() ? t.signalAmber() : t.text()).name()));
    fillList(furnitureList_, Kind::Furniture);
    fillList(railingList_, Kind::Railing);
    fillList(stairList_, Kind::Stair);
    refreshEditor(readOnly);
    addButton_->setEnabled(session_.canAccept() && !readOnly);
    for (QWidget* widget : {static_cast<QWidget*>(furnitureList_), static_cast<QWidget*>(railingList_),
                            static_cast<QWidget*>(stairList_)})
        widget->setEnabled(!readOnly);
    refreshing_ = false;
}

}
