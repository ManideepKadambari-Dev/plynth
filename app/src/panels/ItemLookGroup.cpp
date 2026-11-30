#include "ItemLookGroup.h"

#include "document/Selection.h"
#include "materials/MaterialRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/ItemOverrideCommands.h>

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The material set on a slot of an item, if any.
std::optional<std::string> slotMaterial(const plynth::Item& item, const std::string& slotName)
{
    for (const plynth::ItemMaterial& entry : item.materials)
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

}

// Builds the empty group with its title, the area for the rows and Reset look.
ItemLookGroup::ItemLookGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                             QGridLayout* grid, MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection),
      materials_(std::move(materials))
{
    const Theme& t = Theme::instance();
    box_ = new QWidget(grid->parentWidget());
    box_->setToolTip(tr("How this placed asset looks: a library material on each of its material slots, and which of "
                        "its parts are shown. Changes show in the 3D view after the next build."));
    auto* content = new QVBoxLayout(box_);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(t.unit() * 2);

    auto* title = new QLabel(tr("Look"), box_);
    title->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    title->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    title->setToolTip(box_->toolTip());
    content->addWidget(title);

    dynamic_ = new QWidget(box_);
    auto* dynamicLayout = new QVBoxLayout(dynamic_);
    dynamicLayout->setContentsMargins(0, 0, 0, 0);
    dynamicLayout->setSpacing(t.unit() * 2);
    content->addWidget(dynamic_);

    note_ = mutedLabel(QString(), box_);
    content->addWidget(note_);

    resetAll_ = new QPushButton(tr("Reset look"), box_);
    resetAll_->setToolTip(tr("Take every material and every hidden part off this item, so it looks like the asset "
                             "in the library"));
    content->addWidget(resetAll_);

    grid->addWidget(box_, grid->rowCount(), 0, 1, 2);
    box_->setVisible(false);

    connect(resetAll_, &QPushButton::clicked, this, [this]() {
        const plynth::Item* item = selected();
        if (item == nullptr)
            return;
        if (!controller_.run(std::make_unique<plynth::ResetItemLookCommand>(item->id)).ok())
            refresh();
    });
}

// The selected item when it places an asset.
const plynth::Item* ItemLookGroup::selected() const
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Item)
        return nullptr;
    const plynth::Item* item = plynth::findItem(*floor, selection_.id().toStdString());
    return item != nullptr && !plynth::isGeneratorItem(*item) ? item : nullptr;
}

// Opens the material picker beside a slot's row and puts the choice on the slot.
void ItemLookGroup::pickSlot(const std::string& slotName)
{
    const plynth::Item* item = selected();
    if (item == nullptr || !materials_.pick)
        return;
    MaterialRow* row = nullptr;
    for (const SlotRow& entry : slotRows_)
        if (entry.slotName == slotName)
            row = entry.material;
    if (row == nullptr)
        return;
    const plynth::Id id = item->id;
    materials_.pick(row, slotMaterial(*item, slotName), [this, id, slotName](const std::optional<std::string>& chosen) {
        const plynth::Item* now = selected();
        if (now == nullptr || now->id != id)
            return;
        if (!controller_.run(std::make_unique<plynth::SetItemMaterialCommand>(id, slotName, chosen)).ok())
            refresh();
    });
}

// Replaces the slot and part rows when the asset or its lists changed.
void ItemLookGroup::rebuild(const std::string& key, const std::vector<std::string>& slotNames, const PartList& parts)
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
                const plynth::Item* item = selected();
                if (item == nullptr)
                    return;
                if (!controller_.run(std::make_unique<plynth::SetItemMaterialCommand>(item->id, slotName, std::nullopt))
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
            shown->setToolTip(tr("Show or hide the part %1 of this item. The materials it uses are in brackets.")
                                  .arg(fromCore(part)));
            column->addWidget(shown);
            partRows_.push_back({part, shown});
            connect(shown, &QCheckBox::clicked, this, [this, part](bool on) {
                const plynth::Item* item = selected();
                if (item == nullptr)
                    return;
                if (!controller_.run(std::make_unique<plynth::SetItemPartHiddenCommand>(item->id, part, !on)).ok())
                    refresh();
            });
        }
    }
}

// Shows the selected item's slots and parts, or hides the group.
void ItemLookGroup::refresh()
{
    const plynth::Item* item = selected();
    if (item == nullptr) {
        box_->setVisible(false);
        return;
    }
    plynth::AssetCatalog* catalog = controller_.catalog();
    const std::optional<plynth::AssetRecord> record = catalog ? catalog->asset(item->asset) : std::nullopt;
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
        box_->setVisible(false);
        return;
    }
    box_->setVisible(true);

    PartList parts;
    const bool partsKnown = info.parts.has_value();
    if (partsKnown)
        for (const plynth::AssetPart& part : *info.parts)
            parts.emplace_back(part.name, part.materials);
    std::string key = item->asset;
    for (const std::string& slotName : info.materials)
        key += "|m:" + slotName;
    for (const auto& part : parts)
        key += "|p:" + part.first;
    rebuild(key, info.materials, parts);

    const bool readOnly = document_.isReadOnly();
    for (const SlotRow& row : slotRows_) {
        const std::optional<std::string> own = slotMaterial(*item, row.slotName);
        if (own.has_value() && materials_.show)
            materials_.show(row.material, own, plynth::Surface::WallInside);
        else
            row.material->setContent(QPixmap(), tr("Asset's own"), tr("from the asset"), QString());
        row.material->setEnabled(!readOnly);
        row.reset->setEnabled(own.has_value() && !readOnly);
    }
    for (const PartRow& row : partRows_) {
        const bool hidden =
            std::find(item->hiddenParts.begin(), item->hiddenParts.end(), row.part) != item->hiddenParts.end();
        const QSignalBlocker blocker(row.shown);
        row.shown->setChecked(!hidden);
        row.shown->setEnabled(!readOnly);
    }
    resetAll_->setEnabled(!readOnly && (!item->materials.empty() || !item->hiddenParts.empty()));
    if (!partsKnown) {
        note_->setText(tr("This asset was imported before parts were listed. Refresh it in the Assets window to "
                          "hide parts."));
    } else if (info.materials.empty() && parts.empty()) {
        note_->setText(tr("This asset has no material slots or parts to change."));
    } else {
        note_->clear();
    }
    note_->setVisible(!note_->text().isEmpty());
}

}
