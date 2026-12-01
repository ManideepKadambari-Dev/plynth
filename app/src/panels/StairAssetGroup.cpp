#include "StairAssetGroup.h"

#include "document/Selection.h"
#include "materials/MaterialRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/StairAssets.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/StairAssetInfo.h>
#include <plynth/core/commands/StairAssetCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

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

// The material set on a slot of a stair's asset, if any.
std::optional<std::string> slotMaterial(const plynth::StairAsset& asset, const std::string& slotName)
{
    for (const plynth::ItemMaterial& entry : asset.materials)
        if (entry.slot == slotName)
            return entry.material;
    return std::nullopt;
}

// Makes a small muted label.
QLabel* mutedLabel(const QString& text, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(text, parent);
    label->setFont(t.uiFont(t.sizeSmall()));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    label->setWordWrap(true);
    return label;
}

// Says whether an asset record is in the stair category.
bool isStairCategory(const plynth::AssetRecord& record)
{
    return std::find(record.categories.begin(), record.categories.end(), std::string(plynth::kStairCategory)) !=
           record.categories.end();
}

}

// Builds the group: the Built by choice, the asset row, the top step height, the stretch note and the Look rows.
StairAssetGroup::StairAssetGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                                 QGridLayout* grid, MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection),
      materials_(std::move(materials))
{
    const Theme& t = Theme::instance();
    auto* box = new QWidget(grid->parentWidget());
    auto* content = new QVBoxLayout(box);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(t.unit() * 2);

    auto* builtRow = new QWidget(box);
    auto* builtLayout = new QHBoxLayout(builtRow);
    builtLayout->setContentsMargins(0, 0, 0, 0);
    builtLayout->setSpacing(t.unit() * 2);
    auto* builtName = mutedLabel(tr("Built by"), builtRow);
    builtBy_ = new QComboBox(builtRow);
    builtBy_->setFont(t.uiFont(t.sizeNormal()));
    builtBy_->setStyle(t.controlStyle());
    builtBy_->addItem(tr("Plynth steps"));
    builtBy_->addItem(tr("Asset"));
    const QString builtTip = tr("Plynth builds the steps from the stair type, or one asset from the catalog is placed "
                                "in their place. The hole, the guard and the upper floor follow the asset's box.");
    builtName->setToolTip(builtTip);
    builtBy_->setToolTip(builtTip);
    builtLayout->addWidget(builtName);
    builtLayout->addWidget(builtBy_, 1);
    content->addWidget(builtRow);

    assetBox_ = new QWidget(box);
    auto* assetLayout = new QVBoxLayout(assetBox_);
    assetLayout->setContentsMargins(0, 0, 0, 0);
    assetLayout->setSpacing(t.unit() * 2);
    assetButton_ = new QPushButton(assetBox_);
    assetButton_->setToolTip(tr("Pick another asset from the catalog. The stair keeps its place and its type."));
    assetLayout->addWidget(assetButton_);
    typeNote_ = mutedLabel(tr("The stair's Type says what kind of stair this asset is: straight, L, U or spiral. "
                              "Its Turn says which way it turns."),
                           assetBox_);
    assetLayout->addWidget(typeNote_);

    auto* topRow = new QWidget(assetBox_);
    auto* topLayout = new QHBoxLayout(topRow);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(t.unit() * 2);
    auto* topName = mutedLabel(tr("Top step height"), topRow);
    const QString topTip = tr("The height of the asset's top step above its bottom. Plynth guesses it from the "
                              "asset. Change it when the guess is wrong, so the top step meets the floor above.");
    topName->setToolTip(topTip);
    top_ = new QDoubleSpinBox(topRow);
    top_->setDecimals(3);
    top_->setRange(0.05, 10.0);
    top_->setSingleStep(0.05);
    top_->setSuffix(tr(" m"));
    top_->setFont(t.monoFont(t.sizeNormal()));
    top_->setKeyboardTracking(false);
    top_->setStyle(t.controlStyle());
    top_->setToolTip(topTip);
    top_->installEventFilter(this);
    topLayout->addWidget(topName);
    topLayout->addWidget(top_, 1);
    assetLayout->addWidget(topRow);

    stretch_ = mutedLabel(QString(), assetBox_);
    stretch_->setToolTip(tr("The asset keeps its size on the plan and is stretched in height only, by at most 10 "
                            "percent, so the top step meets the floor above."));
    assetLayout->addWidget(stretch_);

    lookBox_ = new QWidget(assetBox_);
    lookBox_->setToolTip(tr("How this stair looks: a library material on each of the asset's material slots, and "
                            "which of its parts are shown. Changes show in the 3D view after the next build."));
    auto* lookLayout = new QVBoxLayout(lookBox_);
    lookLayout->setContentsMargins(0, 0, 0, 0);
    lookLayout->setSpacing(t.unit() * 2);
    auto* lookTitle = new QLabel(tr("Look"), lookBox_);
    lookTitle->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    lookTitle->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    lookTitle->setToolTip(lookBox_->toolTip());
    lookLayout->addWidget(lookTitle);
    dynamic_ = new QWidget(lookBox_);
    auto* dynamicLayout = new QVBoxLayout(dynamic_);
    dynamicLayout->setContentsMargins(0, 0, 0, 0);
    dynamicLayout->setSpacing(t.unit() * 2);
    lookLayout->addWidget(dynamic_);
    lookNote_ = mutedLabel(QString(), lookBox_);
    lookLayout->addWidget(lookNote_);
    resetAll_ = new QPushButton(tr("Reset look"), lookBox_);
    resetAll_->setToolTip(tr("Take every material and every hidden part off this stair, so it looks like the asset "
                             "in the library"));
    lookLayout->addWidget(resetAll_);
    assetLayout->addWidget(lookBox_);

    content->addWidget(assetBox_);
    grid->addWidget(box, grid->rowCount(), 0, 1, 2);
    assetBox_->setVisible(false);

    connect(builtBy_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_)
            return;
        const plynth::Stair* stair = selected();
        if (stair == nullptr)
            return;
        if (index == 0) {
            if (stair->asset &&
                !controller_.run(std::make_unique<plynth::SetStairAssetCommand>(stair->id, std::nullopt)).ok())
                refresh();
            return;
        }
        if (!stair->asset)
            choose();
        refresh();
    });
    connect(assetButton_, &QPushButton::clicked, this, [this]() { choose(); });
    connect(top_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_)
            return;
        const plynth::Stair* stair = selected();
        if (stair == nullptr || !stair->asset)
            return;
        if (topKey_ == 0)
            topKey_ = controller_.nextMergeKey();
        if (!controller_.run(std::make_unique<plynth::SetStairAssetTopCommand>(stair->id, value, topKey_)).ok())
            refresh();
    });
    connect(resetAll_, &QPushButton::clicked, this, [this]() {
        const plynth::Stair* stair = selected();
        if (stair == nullptr)
            return;
        if (!controller_.run(std::make_unique<plynth::ResetStairLookCommand>(stair->id)).ok())
            refresh();
    });
}

// A new visit to the top step box starts a new undo step.
bool StairAssetGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == top_ && event->type() == QEvent::FocusIn)
        topKey_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The selected stair of the shown floor, or null.
const plynth::Stair* StairAssetGroup::selected() const
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Stair)
        return nullptr;
    return plynth::findStair(*floor, selection_.id().toStdString());
}

// Says whether the selected stair is built from an asset.
bool StairAssetGroup::selectedIsAssetStair() const
{
    const plynth::Stair* stair = selected();
    return stair != nullptr && stair->asset.has_value();
}

// Opens the asset list: assets of the category stair first, and every asset when Show all assets is on.
void StairAssetGroup::choose()
{
    plynth::AssetCatalog* catalog = controller_.catalog();
    if (catalog == nullptr) {
        QMessageBox::information(assetBox_->window(), tr("Stair asset"),
                                 tr("There is no library open. Open the Assets window and set up a library first."));
        return;
    }
    std::vector<plynth::AssetRecord> records;
    for (const plynth::AssetRecord& record : catalog->search(plynth::AssetQuery{}))
        if (record.state != plynth::AssetState::Broken)
            records.push_back(record);
    std::stable_partition(records.begin(), records.end(), isStairCategory);
    const bool anyStair = !records.empty() && isStairCategory(records.front());

    QDialog dialog(assetBox_->window());
    dialog.setWindowTitle(tr("Choose a stair asset"));
    auto* column = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(anyStair ? tr("Assets in the category stair.")
                                     : tr("No asset is in the category stair yet, so every asset is listed."),
                            &dialog);
    hint->setWordWrap(true);
    column->addWidget(hint);
    auto* showAll = new QCheckBox(tr("Show all assets"), &dialog);
    showAll->setChecked(!anyStair);
    showAll->setEnabled(anyStair);
    showAll->setToolTip(tr("List every asset of the library, with the stair assets first"));
    column->addWidget(showAll);
    auto* list = new QListWidget(&dialog);
    column->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    column->addWidget(buttons);

    const auto fill = [&]() {
        list->clear();
        for (const plynth::AssetRecord& record : records) {
            if (!showAll->isChecked() && !isStairCategory(record))
                continue;
            auto* item = new QListWidgetItem(fromCore(record.name), list);
            item->setData(Qt::UserRole, fromCore(record.id));
            item->setToolTip(fromCore(record.id));
        }
        if (list->count() > 0)
            list->setCurrentRow(0);
    };
    fill();
    connect(showAll, &QCheckBox::toggled, &dialog, fill);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted || list->currentItem() == nullptr)
        return;
    pick(list->currentItem()->data(Qt::UserRole).toString().toStdString());
}

// Puts the chosen asset on the selected stair. An asset without a size yet is refused with the reason.
void StairAssetGroup::pick(const std::string& assetId)
{
    const plynth::Stair* stair = selected();
    plynth::AssetCatalog* catalog = controller_.catalog();
    if (stair == nullptr || catalog == nullptr)
        return;
    const std::optional<plynth::AssetRecord> record = catalog->asset(assetId);
    if (!record)
        return;
    const plynth::AssetInfoRead read = plynth::readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        QMessageBox::warning(assetBox_->window(), tr("Stair asset"), fromCore(read.status.message));
        return;
    }
    const plynth::StairAssetPick chosen = plynth::stairAssetFor(read.info);
    if (!chosen.status.ok()) {
        QMessageBox::warning(assetBox_->window(), tr("Stair asset"), fromCore(chosen.status.message));
        return;
    }
    controller_.run(std::make_unique<plynth::SetStairAssetCommand>(stair->id, chosen.asset));
}

// Opens the material picker beside a slot's row and puts the choice on the slot.
void StairAssetGroup::pickSlot(const std::string& slotName)
{
    const plynth::Stair* stair = selected();
    if (stair == nullptr || !stair->asset || !materials_.pick)
        return;
    MaterialRow* row = nullptr;
    for (const SlotRow& entry : slotRows_)
        if (entry.slotName == slotName)
            row = entry.material;
    if (row == nullptr)
        return;
    const plynth::Id id = stair->id;
    materials_.pick(row, slotMaterial(*stair->asset, slotName),
                    [this, id, slotName](const std::optional<std::string>& chosen) {
                        const plynth::Stair* now = selected();
                        if (now == nullptr || now->id != id)
                            return;
                        if (!controller_.run(std::make_unique<plynth::SetStairSlotMaterialCommand>(id, slotName, chosen))
                                 .ok())
                            refresh();
                    });
}

// Replaces the slot and part rows when the asset or its lists changed.
void StairAssetGroup::rebuild(const std::string& key, const std::vector<std::string>& slotNames,
                              const PartList& parts)
{
    if (key == key_)
        return;
    key_ = key;
    const Theme& t = Theme::instance();
    slotRows_.clear();
    partRows_.clear();
    auto* column = static_cast<QVBoxLayout*>(dynamic_->layout());
    while (QLayoutItem* entry = column->takeAt(0)) {
        if (QWidget* widget = entry->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete entry;
    }

    if (!slotNames.empty()) {
        column->addWidget(mutedLabel(tr("Materials"), dynamic_));
        for (const std::string& slotName : slotNames) {
            auto* name = new QLabel(fromCore(slotName), dynamic_);
            name->setFont(t.uiFont(t.sizeNormal()));
            name->setToolTip(tr("The material slot %1 of the asset. Pick a library material to put on it.")
                                 .arg(fromCore(slotName)));
            auto* line = new QWidget(dynamic_);
            auto* box = new QHBoxLayout(line);
            box->setContentsMargins(0, 0, 0, 0);
            box->setSpacing(t.unit() * 2);
            auto* material = new MaterialRow(line);
            material->setToolTip(tr("Click to choose a library material for the slot %1").arg(fromCore(slotName)));
            auto* reset = new QPushButton(tr("Reset"), line);
            reset->setToolTip(
                tr("Take the material off the slot %1, so it shows the asset's own material").arg(fromCore(slotName)));
            box->addWidget(material, 1);
            box->addWidget(reset, 0, Qt::AlignTop);
            column->addWidget(name);
            column->addWidget(line);
            slotRows_.push_back({slotName, material, reset});
            connect(material, &QAbstractButton::clicked, this, [this, slotName]() { pickSlot(slotName); });
            connect(reset, &QPushButton::clicked, this, [this, slotName]() {
                const plynth::Stair* stair = selected();
                if (stair == nullptr)
                    return;
                if (!controller_
                         .run(std::make_unique<plynth::SetStairSlotMaterialCommand>(stair->id, slotName, std::nullopt))
                         .ok())
                    refresh();
            });
        }
    }
    if (!parts.empty()) {
        column->addWidget(mutedLabel(tr("Parts"), dynamic_));
        for (const auto& [part, materials] : parts) {
            QString text = fromCore(part);
            if (!materials.empty()) {
                QStringList names;
                for (const std::string& material : materials)
                    names << fromCore(material);
                text += QStringLiteral("  (%1)").arg(names.join(QStringLiteral(", ")));
            }
            auto* shown = new QCheckBox(text, dynamic_);
            shown->setFont(t.uiFont(t.sizeNormal()));
            shown->setStyle(t.controlStyle());
            shown->setToolTip(tr("Show or hide the part %1 of this stair. The materials it uses are in brackets.")
                                  .arg(fromCore(part)));
            column->addWidget(shown);
            partRows_.push_back({part, shown});
            connect(shown, &QCheckBox::clicked, this, [this, part](bool on) {
                const plynth::Stair* stair = selected();
                if (stair == nullptr)
                    return;
                if (!controller_.run(std::make_unique<plynth::SetStairPartHiddenCommand>(stair->id, part, !on)).ok())
                    refresh();
            });
        }
    }
}

// Fills the Look rows from the stair's asset, or hides them when the asset cannot be read from the library.
void StairAssetGroup::refreshLook(const plynth::Stair& stair)
{
    const plynth::StairAsset& asset = *stair.asset;
    plynth::AssetCatalog* catalog = controller_.catalog();
    const std::optional<plynth::AssetRecord> record = catalog ? catalog->asset(asset.id) : std::nullopt;
    plynth::AssetInfo info;
    bool haveInfo = false;
    if (record && record->state != plynth::AssetState::Broken) {
        const plynth::AssetInfoRead read = plynth::readAssetInfo(record->folder / "info.json", record->id);
        if (read.status.ok()) {
            info = read.info;
            haveInfo = true;
        }
    }
    if (!haveInfo) {
        lookBox_->setVisible(false);
        return;
    }
    lookBox_->setVisible(true);

    PartList parts;
    const bool partsKnown = info.parts.has_value();
    if (partsKnown)
        for (const plynth::AssetPart& part : *info.parts)
            parts.emplace_back(part.name, part.materials);
    std::string key = asset.id;
    for (const std::string& slotName : info.materials)
        key += "|m:" + slotName;
    for (const auto& part : parts)
        key += "|p:" + part.first;
    rebuild(key, info.materials, parts);

    const bool readOnly = document_.isReadOnly();
    for (const SlotRow& row : slotRows_) {
        const std::optional<std::string> own = slotMaterial(asset, row.slotName);
        if (own.has_value() && materials_.show)
            materials_.show(row.material, own, plynth::Surface::Stair);
        else
            row.material->setContent(QPixmap(), tr("Asset's own"), tr("from the asset"), QString());
        row.material->setEnabled(!readOnly);
        row.reset->setEnabled(own.has_value() && !readOnly);
    }
    for (const PartRow& row : partRows_) {
        const bool hidden =
            std::find(asset.hiddenParts.begin(), asset.hiddenParts.end(), row.part) != asset.hiddenParts.end();
        const QSignalBlocker blocker(row.shown);
        row.shown->setChecked(!hidden);
        row.shown->setEnabled(!readOnly);
    }
    resetAll_->setEnabled(!readOnly && (!asset.materials.empty() || !asset.hiddenParts.empty()));
    if (!partsKnown)
        lookNote_->setText(tr("This asset was imported before parts were listed. Refresh it in the Assets window to "
                              "hide parts."));
    else if (info.materials.empty() && parts.empty())
        lookNote_->setText(tr("This asset has no material slots or parts to change."));
    else
        lookNote_->clear();
    lookNote_->setVisible(!lookNote_->text().isEmpty());
}

// Shows the selected stair: how it is built, the asset, the top step height, the stretch and the look.
void StairAssetGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Stair* stair = selected();
    if (floor == nullptr || stair == nullptr)
        return;
    const bool readOnly = document_.isReadOnly();
    refreshing_ = true;
    {
        const QSignalBlocker blocker(builtBy_);
        builtBy_->setCurrentIndex(stair->asset ? 1 : 0);
    }
    builtBy_->setEnabled(!readOnly && stair->type != "ramp");
    builtBy_->setToolTip(stair->type == "ramp" ? tr("A ramp cannot be built from an asset.") : builtBy_->toolTip());
    assetBox_->setVisible(stair->asset.has_value());
    if (stair->asset) {
        const plynth::StairAsset& asset = *stair->asset;
        plynth::AssetCatalog* catalog = controller_.catalog();
        const std::optional<plynth::AssetRecord> record = catalog ? catalog->asset(asset.id) : std::nullopt;
        assetButton_->setText(record ? fromCore(record->name) : tr("%1, not in the library").arg(fromCore(asset.id)));
        assetButton_->setEnabled(!readOnly);

        {
            const QSignalBlocker blocker(top_);
            top_->setRange(0.05, std::max(0.05, asset.size.height));
            top_->setValue(asset.top);
        }
        top_->setEnabled(!readOnly);

        const plynth::StairLayout layout = plynth::stairLayout(document_.plan(), *floor, *stair);
        if (layout.status.ok() && layout.rise > 0.0) {
            const double stretch = plynth::stairAssetStretch(*stair, layout.rise);
            if (stretch > plynth::kMaxStairAssetStretch) {
                stretch_->setText(tr("Stretched %1 percent, the most allowed. The problem below says how far the top "
                                     "step misses the floor above.")
                                      .arg(plynth::kMaxStairAssetStretch * 100.0, 0, 'f', 0));
                stretch_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::instance().signalAmber().name()));
            } else {
                stretch_->setText(stretch < 0.0005
                                      ? tr("Fits the floor above.")
                                      : tr("Stretched %1 percent in height to meet the floor above.")
                                            .arg(stretch * 100.0, 0, 'f', 1));
                stretch_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::instance().muted().name()));
            }
            stretch_->setVisible(true);
        } else {
            stretch_->setVisible(false);
        }
        refreshLook(*stair);
    }
    refreshing_ = false;
}

}
