#include "PartAssetGroup.h"

#include "materials/MaterialRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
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
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The material set on a slot of an asset, if any.
std::optional<std::string> slotMaterial(const plynth::PartAsset& asset, const std::string& slotName)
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

// What the library says about an asset, for the group: its info when it can be used, otherwise why Plynth's part
// is built instead.
struct AssetLookup {
    std::optional<plynth::AssetRecord> record;
    std::optional<plynth::AssetInfo> info;
    QString reason;
};

// Looks the asset up in the library.
AssetLookup lookUp(plynth::AssetCatalog* catalog, const std::string& assetId)
{
    AssetLookup out;
    if (catalog == nullptr) {
        out.reason = PartAssetGroup::tr("No library is open, so Plynth's own part is built.");
        return out;
    }
    out.record = catalog->asset(assetId);
    if (!out.record) {
        out.reason = PartAssetGroup::tr("The asset %1 is not in the library, so Plynth's own part is built.")
                         .arg(fromCore(assetId));
        return out;
    }
    if (out.record->state == plynth::AssetState::Broken) {
        out.reason = PartAssetGroup::tr("The asset is broken: %1 Plynth's own part is built.").arg(fromCore(out.record->problem));
        return out;
    }
    const plynth::AssetInfoRead read = plynth::readAssetInfo(out.record->folder / "info.json", out.record->id);
    if (!read.status.ok()) {
        out.reason = fromCore(read.status.message);
        return out;
    }
    if (!plynth::isMeasured(read.info.size)) {
        out.reason = PartAssetGroup::tr("The asset has no size yet, so Plynth's own part is built. Refresh it in the "
                                        "Assets window.");
        return out;
    }
    out.info = read.info;
    return out;
}

}

// Builds the empty group; the rows of each role are made by rebuild when a part is shown.
PartAssetGroup::PartAssetGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid,
                               MaterialHooks materials, std::function<plynth::Id()> partId, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), materials_(std::move(materials)),
      partId_(std::move(partId))
{
    const Theme& t = Theme::instance();
    box_ = new QWidget(grid->parentWidget());
    box_->setToolTip(tr("Build a catalog asset in place of Plynth's own part. It is fitted to the part's size. "
                        "Plynth's own part is built whenever the asset is missing or cannot fit."));
    auto* content = new QVBoxLayout(box_);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(t.unit() * 2);
    auto* title = new QLabel(tr("Asset"), box_);
    title->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    title->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    title->setToolTip(box_->toolTip());
    content->addWidget(title);
    dynamic_ = new QWidget(box_);
    auto* dynamicLayout = new QVBoxLayout(dynamic_);
    dynamicLayout->setContentsMargins(0, 0, 0, 0);
    dynamicLayout->setSpacing(t.unit() * 2);
    content->addWidget(dynamic_);
    grid->addWidget(box_, grid->rowCount(), 0, 1, 2);
    box_->setVisible(false);
}

// The asset field of one role of the shown part, or null.
const std::optional<plynth::PartAsset>* PartAssetGroup::field(const std::string& role) const
{
    const plynth::Id id = partId_ ? partId_() : plynth::Id();
    if (id.empty())
        return nullptr;
    return plynth::partAssetField(document_.plan(), id, role);
}

// Opens the asset list: assets of the role's category first, and every asset when Show all assets is on.
void PartAssetGroup::choose(const std::string& role, const std::string& category, const QString& label)
{
    plynth::AssetCatalog* catalog = controller_.catalog();
    if (catalog == nullptr) {
        QMessageBox::information(box_->window(), tr("Part asset"),
                                 tr("There is no library open. Open the Assets window and set up a library first."));
        return;
    }
    const auto inCategory = [&category](const plynth::AssetRecord& record) {
        return std::find(record.categories.begin(), record.categories.end(), category) != record.categories.end();
    };
    std::vector<plynth::AssetRecord> records;
    for (const plynth::AssetRecord& record : catalog->search(plynth::AssetQuery{}))
        if (record.state != plynth::AssetState::Broken)
            records.push_back(record);
    std::stable_partition(records.begin(), records.end(), inCategory);
    const bool anyInCategory = !records.empty() && inCategory(records.front());

    QDialog dialog(box_->window());
    dialog.setWindowTitle(tr("Choose an asset for %1").arg(label));
    auto* column = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(anyInCategory ? tr("Assets in the category %1.").arg(fromCore(category))
                                          : tr("No asset is in the category %1 yet, so every asset is listed.")
                                                .arg(fromCore(category)),
                            &dialog);
    hint->setWordWrap(true);
    column->addWidget(hint);
    auto* showAll = new QCheckBox(tr("Show all assets"), &dialog);
    showAll->setChecked(!anyInCategory);
    showAll->setEnabled(anyInCategory);
    showAll->setToolTip(tr("List every asset of the library, with the assets of the category first"));
    column->addWidget(showAll);
    auto* list = new QListWidget(&dialog);
    column->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    column->addWidget(buttons);

    const auto fill = [&]() {
        list->clear();
        for (const plynth::AssetRecord& record : records) {
            if (!showAll->isChecked() && !inCategory(record))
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
    pick(role, list->currentItem()->data(Qt::UserRole).toString().toStdString());
}

// Puts the chosen asset on a role. An asset without a size yet is refused with the reason.
void PartAssetGroup::pick(const std::string& role, const std::string& assetId)
{
    const plynth::Id id = partId_ ? partId_() : plynth::Id();
    plynth::AssetCatalog* catalog = controller_.catalog();
    if (id.empty() || catalog == nullptr)
        return;
    const std::optional<plynth::AssetRecord> record = catalog->asset(assetId);
    if (!record)
        return;
    const plynth::AssetInfoRead read = plynth::readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        QMessageBox::warning(box_->window(), tr("Part asset"), fromCore(read.status.message));
        return;
    }
    const std::optional<plynth::PartAsset> chosen = plynth::partAssetFor(read.info);
    if (!chosen) {
        QMessageBox::warning(box_->window(), tr("Part asset"),
                             tr("The asset %1 has no size yet. Refresh it in the Assets window first.").arg(fromCore(assetId)));
        return;
    }
    if (!controller_.run(std::make_unique<plynth::SetPartAssetCommand>(id, role, chosen)).ok())
        refresh();
}

// Sets the look of the asset on a role as one undo step.
void PartAssetGroup::setLook(const std::string& role, std::vector<plynth::ItemMaterial> materials,
                             std::vector<std::string> hidden)
{
    const plynth::Id id = partId_ ? partId_() : plynth::Id();
    if (id.empty())
        return;
    if (!controller_.run(std::make_unique<plynth::SetPartAssetLookCommand>(id, role, std::move(materials), std::move(hidden)))
             .ok())
        refresh();
}

// Opens the material picker beside a slot's row and puts the choice on the slot.
void PartAssetGroup::pickSlot(const std::string& role, const std::string& slotName, MaterialRow* row)
{
    const std::optional<plynth::PartAsset>* now = field(role);
    if (now == nullptr || !now->has_value() || !materials_.pick)
        return;
    const plynth::Id id = partId_();
    materials_.pick(row, slotMaterial(**now, slotName), [this, id, role, slotName](const std::optional<std::string>& chosen) {
        const std::optional<plynth::PartAsset>* current = field(role);
        if (partId_() != id || current == nullptr || !current->has_value())
            return;
        std::vector<plynth::ItemMaterial> materials = (*current)->materials;
        materials.erase(std::remove_if(materials.begin(), materials.end(),
                                       [&](const plynth::ItemMaterial& m) { return m.slot == slotName; }),
                        materials.end());
        if (chosen)
            materials.push_back({slotName, *chosen});
        setLook(role, std::move(materials), (*current)->hiddenParts);
    });
}

// Replaces every role's rows when the part, its roles, its assets or their slots and parts changed.
void PartAssetGroup::rebuild(const std::string& key)
{
    if (key == key_)
        return;
    key_ = key;
    const Theme& t = Theme::instance();
    roles_.clear();
    auto* column = static_cast<QVBoxLayout*>(dynamic_->layout());
    while (QLayoutItem* entry = column->takeAt(0)) {
        if (QWidget* widget = entry->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete entry;
    }
    const plynth::Id id = partId_ ? partId_() : plynth::Id();
    const std::vector<plynth::PartAssetRoleOf> offered = plynth::partAssetRolesFor(document_.plan(), id);
    plynth::AssetCatalog* catalog = controller_.catalog();
    for (const plynth::PartAssetRoleOf& offer : offered) {
        RoleRows rows;
        rows.role = offer.role.role;
        rows.category = offer.role.category;
        const std::string role = rows.role;
        const std::string category = rows.category;
        const QString label = fromCore(offer.role.label);

        auto* name = new QLabel(label, dynamic_);
        name->setFont(t.uiFont(t.sizeNormal()));
        column->addWidget(name);
        auto* line = new QWidget(dynamic_);
        auto* lineLayout = new QHBoxLayout(line);
        lineLayout->setContentsMargins(0, 0, 0, 0);
        lineLayout->setSpacing(t.unit() * 2);
        rows.asset = new QPushButton(line);
        rows.asset->setToolTip(tr("Pick an asset from the catalog to build in place of %1").arg(label.toLower()));
        rows.plynth = new QPushButton(tr("Built by Plynth"), line);
        rows.plynth->setToolTip(tr("Take the asset off, so Plynth builds its own %1").arg(label.toLower()));
        lineLayout->addWidget(rows.asset, 1);
        lineLayout->addWidget(rows.plynth);
        column->addWidget(line);
        rows.status = mutedLabel(QString(), dynamic_);
        column->addWidget(rows.status);
        connect(rows.asset, &QPushButton::clicked, this, [this, role, category, label]() { choose(role, category, label); });
        connect(rows.plynth, &QPushButton::clicked, this, [this, role]() {
            const plynth::Id part = partId_ ? partId_() : plynth::Id();
            if (part.empty())
                return;
            if (!controller_.run(std::make_unique<plynth::SetPartAssetCommand>(part, role, std::nullopt)).ok())
                refresh();
        });

        const std::optional<plynth::PartAsset>* now = plynth::partAssetField(document_.plan(), id, role);
        const AssetLookup found =
            now != nullptr && now->has_value() ? lookUp(catalog, (*now)->id) : AssetLookup{};
        rows.look = new QWidget(dynamic_);
        auto* lookLayout = new QVBoxLayout(rows.look);
        lookLayout->setContentsMargins(0, 0, 0, 0);
        lookLayout->setSpacing(t.unit() * 2);
        if (found.info) {
            const plynth::AssetInfo& info = *found.info;
            if (!info.materials.empty()) {
                lookLayout->addWidget(mutedLabel(tr("Materials"), rows.look));
                for (const std::string& slotName : info.materials) {
                    auto* slotLabel = new QLabel(fromCore(slotName), rows.look);
                    slotLabel->setFont(t.uiFont(t.sizeNormal()));
                    auto* slotLine = new QWidget(rows.look);
                    auto* slotLayout = new QHBoxLayout(slotLine);
                    slotLayout->setContentsMargins(0, 0, 0, 0);
                    slotLayout->setSpacing(t.unit() * 2);
                    auto* material = new MaterialRow(slotLine);
                    material->setToolTip(tr("Click to choose a library material for the slot %1").arg(fromCore(slotName)));
                    auto* reset = new QPushButton(tr("Reset"), slotLine);
                    reset->setToolTip(tr("Take the material off the slot %1, so it shows the asset's own material")
                                          .arg(fromCore(slotName)));
                    slotLayout->addWidget(material, 1);
                    slotLayout->addWidget(reset, 0, Qt::AlignTop);
                    lookLayout->addWidget(slotLabel);
                    lookLayout->addWidget(slotLine);
                    rows.slotRows.push_back({slotName, material, reset});
                    connect(material, &QAbstractButton::clicked, this,
                            [this, role, slotName, material]() { pickSlot(role, slotName, material); });
                    connect(reset, &QPushButton::clicked, this, [this, role, slotName]() {
                        const std::optional<plynth::PartAsset>* current = field(role);
                        if (current == nullptr || !current->has_value())
                            return;
                        std::vector<plynth::ItemMaterial> materials = (*current)->materials;
                        materials.erase(std::remove_if(materials.begin(), materials.end(),
                                                       [&](const plynth::ItemMaterial& m) { return m.slot == slotName; }),
                                        materials.end());
                        setLook(role, std::move(materials), (*current)->hiddenParts);
                    });
                }
            }
            if (info.parts && !info.parts->empty()) {
                lookLayout->addWidget(mutedLabel(tr("Parts"), rows.look));
                for (const plynth::AssetPart& part : *info.parts) {
                    QString text = fromCore(part.name);
                    if (!part.materials.empty()) {
                        QStringList names;
                        for (const std::string& material : part.materials)
                            names << fromCore(material);
                        text += QStringLiteral("  (%1)").arg(names.join(QStringLiteral(", ")));
                    }
                    auto* shown = new QCheckBox(text, rows.look);
                    shown->setFont(t.uiFont(t.sizeNormal()));
                    shown->setStyle(t.controlStyle());
                    shown->setToolTip(tr("Show or hide the part %1 of the asset. The materials it uses are in brackets.")
                                          .arg(fromCore(part.name)));
                    lookLayout->addWidget(shown);
                    const std::string partName = part.name;
                    rows.parts.push_back({partName, shown});
                    connect(shown, &QCheckBox::clicked, this, [this, role, partName](bool on) {
                        const std::optional<plynth::PartAsset>* current = field(role);
                        if (current == nullptr || !current->has_value())
                            return;
                        std::vector<std::string> hidden = (*current)->hiddenParts;
                        hidden.erase(std::remove(hidden.begin(), hidden.end(), partName), hidden.end());
                        if (!on)
                            hidden.push_back(partName);
                        setLook(role, (*current)->materials, std::move(hidden));
                    });
                }
            }
        }
        rows.lookNote = mutedLabel(QString(), rows.look);
        lookLayout->addWidget(rows.lookNote);
        rows.resetLook = new QPushButton(tr("Reset look"), rows.look);
        rows.resetLook->setToolTip(tr("Take every material and every hidden part off this asset, so it looks like the "
                                      "asset in the library"));
        lookLayout->addWidget(rows.resetLook);
        connect(rows.resetLook, &QPushButton::clicked, this, [this, role]() { setLook(role, {}, {}); });
        column->addWidget(rows.look);
        roles_.push_back(std::move(rows));
    }
}

// Fills one role's rows from the plan and the library.
void PartAssetGroup::refreshRole(RoleRows& rows)
{
    const Theme& t = Theme::instance();
    const bool readOnly = document_.isReadOnly();
    const std::optional<plynth::PartAsset>* now = field(rows.role);
    const bool has = now != nullptr && now->has_value();
    const AssetLookup found = has ? lookUp(controller_.catalog(), (*now)->id) : AssetLookup{};
    rows.asset->setText(!has ? tr("Built by Plynth: choose an asset")
                             : found.record ? fromCore(found.record->name)
                                            : tr("%1, not in the library").arg(fromCore((*now)->id)));
    rows.asset->setEnabled(!readOnly);
    rows.plynth->setEnabled(has && !readOnly);
    if (has && !found.reason.isEmpty()) {
        rows.status->setText(found.reason);
        rows.status->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    } else if (has) {
        rows.status->setText(tr("Fitted to the part's size. When it cannot fit, Plynth's own is built and the build "
                                "says why."));
        rows.status->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    } else {
        rows.status->clear();
    }
    rows.status->setVisible(!rows.status->text().isEmpty());
    rows.look->setVisible(has && found.info.has_value());
    if (!has || !found.info)
        return;
    const plynth::PartAsset& asset = **now;
    for (const SlotRow& row : rows.slotRows) {
        const std::optional<std::string> own = slotMaterial(asset, row.slotName);
        if (own.has_value() && materials_.show)
            materials_.show(row.material, own, plynth::Surface::WallOutside);
        else
            row.material->setContent(QPixmap(), tr("Asset's own"), tr("from the asset"), QString());
        row.material->setEnabled(!readOnly);
        row.reset->setEnabled(own.has_value() && !readOnly);
    }
    for (const PartRow& row : rows.parts) {
        const bool hidden =
            std::find(asset.hiddenParts.begin(), asset.hiddenParts.end(), row.part) != asset.hiddenParts.end();
        const QSignalBlocker blocker(row.shown);
        row.shown->setChecked(!hidden);
        row.shown->setEnabled(!readOnly);
    }
    rows.resetLook->setEnabled(!readOnly && (!asset.materials.empty() || !asset.hiddenParts.empty()));
    if (!found.info->parts)
        rows.lookNote->setText(tr("This asset was imported before parts were listed. Refresh it in the Assets window "
                                  "to hide parts."));
    else if (found.info->materials.empty() && found.info->parts->empty())
        rows.lookNote->setText(tr("This asset has no material slots or parts to change."));
    else
        rows.lookNote->clear();
    rows.lookNote->setVisible(!rows.lookNote->text().isEmpty());
}

// Shows the part partId names: one block per role, or nothing when it offers none.
void PartAssetGroup::refresh()
{
    const plynth::Id id = partId_ ? partId_() : plynth::Id();
    const std::vector<plynth::PartAssetRoleOf> offered =
        id.empty() ? std::vector<plynth::PartAssetRoleOf>{} : plynth::partAssetRolesFor(document_.plan(), id);
    box_->setVisible(!offered.empty());
    if (offered.empty()) {
        rebuild(std::string());
        return;
    }
    plynth::AssetCatalog* catalog = controller_.catalog();
    std::string key = id;
    for (const plynth::PartAssetRoleOf& offer : offered) {
        key += "|r:" + offer.role.role;
        const std::optional<plynth::PartAsset>* now = plynth::partAssetField(document_.plan(), id, offer.role.role);
        if (now == nullptr || !now->has_value())
            continue;
        key += "|a:" + (*now)->id;
        const AssetLookup found = lookUp(catalog, (*now)->id);
        if (!found.info)
            continue;
        for (const std::string& slotName : found.info->materials)
            key += "|m:" + slotName;
        if (found.info->parts)
            for (const plynth::AssetPart& part : *found.info->parts)
                key += "|p:" + part.name;
    }
    rebuild(key);
    for (RoleRows& rows : roles_)
        refreshRole(rows);
}

}
