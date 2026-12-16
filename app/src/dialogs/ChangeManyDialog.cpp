#include "ChangeManyDialog.h"

#include "catalog/LibraryHost.h"
#include "dialogs/DialogParts.h"
#include "theme/Theme.h"

#include <plynth/core/DisplayNames.h>
#include <plynth/core/Document.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/SurfaceUvs.h>
#include <plynth/core/catalog/BuildChoices.h>
#include <plynth/core/catalog/ItemAssets.h>
#include <plynth/core/commands/SelectionCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

constexpr int kWallPage = 0;
constexpr int kOpeningPage = 1;
constexpr int kItemPage = 2;
constexpr int kRoomPage = 3;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The label a section made for a field, so a filter that does not apply can be greyed with its name.
QLabel* rowLabel(InspectorSection* section, QWidget* field)
{
    const QList<QLabel*> labels = section->findChildren<QLabel*>();
    for (QLabel* label : labels)
        if (label->buddy() == field)
            return label;
    return nullptr;
}

// The name of the parts of a kind, as a count text.
QString countPhrase(plynth::SelectKind kind, int count)
{
    switch (kind) {
    case plynth::SelectKind::Wall: return QObject::tr("%n wall(s) match", nullptr, count);
    case plynth::SelectKind::Opening: return QObject::tr("%n opening(s) match", nullptr, count);
    case plynth::SelectKind::Item: return QObject::tr("%n item(s) match", nullptr, count);
    case plynth::SelectKind::Room: return QObject::tr("%n room(s) match", nullptr, count);
    }
    return QString();
}

}

// Builds the filter rows, the change pages, the match count and the buttons.
ChangeManyDialog::ChangeManyDialog(LibraryHost& host, plynth::Document& document, Runner runner, QWidget* parent)
    : DialogFrame(tr("Change many"),
                  tr("Pick the parts by rule, see how many match, then change them all at once. One Undo takes the "
                     "whole change back."),
                  parent),
      host_(host), document_(document), runner_(std::move(runner))
{
    const Theme& t = Theme::instance();
    setModal(true);

    const plynth::BuildChoices choices = plynth::buildChoicesFrom(host_.catalog(), host_.materialCatalog());
    std::vector<std::string> assetIds;
    for (const plynth::AssetChoice& asset : choices.assets)
        assetIds.push_back(asset.id);
    std::vector<std::string> materialIds;
    for (const plynth::MaterialChoice& material : choices.materials)
        materialIds.push_back(material.id);

    auto* pick = new InspectorSection(tr("Pick"), this);
    auto addCombo = [&](const QString& name, const QString& tip, QLabel** nameOut) {
        auto* combo = new QComboBox(this);
        combo->setStyle(t.controlStyle());
        combo->setToolTip(tip);
        pick->addRow(name, combo);
        if (QLabel* label = rowLabel(pick, combo); label != nullptr) {
            label->setToolTip(tip);
            if (nameOut != nullptr)
                *nameOut = label;
        }
        return combo;
    };

    kind_ = addCombo(tr("Change"), tr("What kind of part to select and change"), nullptr);
    kind_->addItem(tr("Walls"), static_cast<int>(plynth::SelectKind::Wall));
    kind_->addItem(tr("Doors, windows and openings"), static_cast<int>(plynth::SelectKind::Opening));
    kind_->addItem(tr("Furniture items"), static_cast<int>(plynth::SelectKind::Item));
    kind_->addItem(tr("Rooms"), static_cast<int>(plynth::SelectKind::Room));

    floor_ = addCombo(tr("Floor"), tr("Only parts of this floor"), nullptr);
    floor_->addItem(tr("Any floor"), QString());
    for (const plynth::Floor& floor : document_.project().plan.floors)
        floor_->addItem(fromCore(plynth::floorDisplayName(document_.project().plan, floor)), fromCore(floor.id));

    room_ = addCombo(tr("Room"), tr("Walls and openings on a wall of this room, items standing in it, or that room"), nullptr);

    side_ = addCombo(tr("House side"),
                     tr("Walls and openings whose outside face points this way. It uses the project's north (Lighting). "
                        "Walls between two rooms and loose walls have no side."),
                     &sideName_);
    side_->addItem(tr("Any side"), QString());
    for (const char* name : {"north", "north_east", "east", "south_east", "south", "south_west", "west", "north_west"}) {
        const std::string id(name);
        QString text = fromCore(id);
        text.replace(QLatin1Char('_'), QLatin1Char(' '));
        text[0] = text[0].toUpper();
        side_->addItem(text, fromCore(id));
    }

    type_ = addCombo(tr("Type"), tr("Openings: door, window or plain. Rooms: the room type."), &typeName_);
    asset_ = addCombo(tr("Asset"), tr("Items: the asset id. Openings: the id of the frame asset."), &assetName_);
    asset_->setEditable(true);
    asset_->addItem(QString());
    for (const std::string& id : assetIds)
        asset_->addItem(fromCore(id));
    asset_->setCurrentIndex(0);
    asset_->lineEdit()->setPlaceholderText(tr("Any asset"));
    asset_->setCompleter(new QCompleter(asset_->model(), asset_));
    content()->addWidget(pick);

    count_ = parts::text(QString(), TextRole::Heading, this);
    count_->setToolTip(tr("How many parts the rules above pick. Nothing changes until you press Apply"));
    content()->addWidget(count_);

    auto* changeSection = new InspectorSection(tr("Tick what to change"), this);
    changes_ = new QStackedWidget(this);
    QVBoxLayout* page = nullptr;

    makePage(&page);
    wallThickness_ = addChangeRow(page, tr("Thickness"), makeSpin(0.02, 2.0, 0.2, tr("The new thickness of every picked wall, in metres")),
                                  tr("Set the thickness of every picked wall"));
    wallHeight_ = addChangeRow(page, tr("Height"), makeSpin(0.1, 20.0, 2.6, tr("The new height of every picked wall, in metres")),
                               tr("Set the height of every picked wall"));
    wallClearHeight_ = addChangeRow(page, tr("Reset height"),
                                    parts::hint(tr("back to the floor's ceiling height"), TextRole::Body, this),
                                    tr("Take the picked walls back to the ceiling height of their floor"));
    wallInside_ = addChangeRow(page, tr("Inside material"), makeIdCombo(materialIds, tr("The material of the wall face that looks into a room. Empty clears it")),
                               tr("Set the material of the inside face of every picked wall"));
    wallOutside_ = addChangeRow(page, tr("Outside material"), makeIdCombo(materialIds, tr("The material of the wall face that looks outside. Empty clears it")),
                                tr("Set the material of the outside face of every picked wall"));
    wallTexture_ = addTextureRows(page, true);
    connect(wallHeight_.use, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            wallClearHeight_.use->setChecked(false);
    });
    connect(wallClearHeight_.use, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            wallHeight_.use->setChecked(false);
    });

    makePage(&page);
    auto* openingType = new QComboBox(this);
    openingType->setStyle(t.controlStyle());
    openingType->setToolTip(tr("The new type of every picked opening"));
    openingType->addItem(tr("Door"), QStringLiteral("door"));
    openingType->addItem(tr("Window"), QStringLiteral("window"));
    openingType->addItem(tr("Plain opening"), QStringLiteral("plain"));
    openingType_ = addChangeRow(page, tr("Type"), openingType, tr("Set the type of every picked opening"));
    auto* shape = new QComboBox(this);
    shape->setStyle(t.controlStyle());
    shape->setToolTip(tr("The new shape of every picked opening. A shape that cannot take an opening's size refuses the whole change"));
    for (const plynth::OpeningShape* entry : plynth::allOpeningShapes())
        shape->addItem(fromCore(entry->name()), fromCore(entry->id()));
    openingShape_ = addChangeRow(page, tr("Shape"), shape, tr("Set the shape of every picked opening"));
    openingWidth_ = addChangeRow(page, tr("Width"), makeSpin(0.1, 20.0, 0.9, tr("The new width, in metres")),
                                 tr("Set the width of every picked opening"));
    openingHeight_ = addChangeRow(page, tr("Height"), makeSpin(0.1, 20.0, 2.1, tr("The new height, in metres")),
                                  tr("Set the height of every picked opening"));
    openingSill_ = addChangeRow(page, tr("Sill"), makeSpin(0.0, 10.0, 0.0, tr("The new height of the lower edge above the floor, in metres")),
                                tr("Set the sill height of every picked opening"));
    openingAsset_ = addChangeRow(page, tr("Frame asset"), makeIdCombo(assetIds, tr("The asset id of the door or window. Empty clears it")),
                                 tr("Set the frame asset of every picked opening"));

    makePage(&page);
    itemAsset_ = addChangeRow(page, tr("Asset"), makeIdCombo(assetIds, tr("The asset every picked item becomes. Each keeps its place")),
                              tr("Swap the asset of every picked item"));

    makePage(&page);
    auto* roomType = new QComboBox(this);
    roomType->setStyle(t.controlStyle());
    roomType->setToolTip(tr("The new type of every picked room"));
    for (const plynth::RoomType& type : plynth::roomTypes())
        roomType->addItem(fromCore(type.name), fromCore(type.id));
    roomType->addItem(tr("No type"), QString());
    roomType_ = addChangeRow(page, tr("Type"), roomType, tr("Set the type of every picked room"));
    roomFloor_ = addChangeRow(page, tr("Floor material"), makeIdCombo(materialIds, tr("The floor material. Empty clears it")),
                              tr("Set the floor material of every picked room"));
    roomWalls_ = addChangeRow(page, tr("Wall faces"), makeIdCombo(materialIds, tr("The material of the wall faces inside the room. Empty clears it")),
                              tr("Set the wall face material of every picked room"));
    roomCeiling_ = addChangeRow(page, tr("Ceiling material"), makeIdCombo(materialIds, tr("The ceiling material. Empty clears it")),
                                tr("Set the ceiling material of every picked room"));
    roomTexture_ = addTextureRows(page, false);
    changeSection->addWide(changes_);
    content()->addWidget(changeSection);
    content()->addStretch(1);

    // The line for what the last Apply did is always there, so nothing moves when it shows.
    result_ = parts::text(QString(), TextRole::Body, this);
    result_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight);
    result_->setToolTip(tr("What the last Apply did"));
    content()->addWidget(result_);

    setCancel(tr("Close"))->setToolTip(tr("Close this window (Esc)"));
    apply_ = setMainAction(tr("Apply"));
    apply_->setToolTip(tr("Change every part that matches, as one undo step. If one part is refused, none changes (Enter)"));
    disconnect(apply_, &QPushButton::clicked, this, &QDialog::accept);

    connect(kind_, &QComboBox::currentIndexChanged, this, &ChangeManyDialog::kindChanged);
    connect(floor_, &QComboBox::currentIndexChanged, this, [this]() {
        fillRooms();
        refreshMatches();
    });
    for (QComboBox* combo : {room_, side_, type_})
        connect(combo, &QComboBox::currentIndexChanged, this, [this]() { refreshMatches(); });
    connect(asset_, &QComboBox::currentTextChanged, this, [this]() { refreshMatches(); });
    for (const ChangeRow* changeRow :
         {&wallThickness_, &wallHeight_, &wallClearHeight_, &wallInside_, &wallOutside_, &openingType_, &openingShape_,
          &openingWidth_, &openingHeight_, &openingSill_, &openingAsset_, &itemAsset_, &roomType_, &roomFloor_,
          &roomWalls_, &roomCeiling_})
        connect(changeRow->use, &QCheckBox::toggled, this, [this]() { refreshMatches(); });
    connect(apply_, &QPushButton::clicked, this, &ChangeManyDialog::apply);

    fillRooms();
    kindChanged();
    parts::fitHeight(this);
    kind_->setFocus();
}

// Shows what the last Apply did, in the danger colour when it was refused.
void ChangeManyDialog::say(const QString& text, bool refused)
{
    Theme::setTone(result_, refused ? Tone::Danger : Tone::Neutral);
    result_->setText(text);
}

// Adds an empty page to the change stack and returns its layout.
QWidget* ChangeManyDialog::makePage(QVBoxLayout** layoutOut)
{
    auto* page = new QWidget(changes_);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::instance().rowHeight() - Theme::instance().controlHeight());
    layout->addStretch(1);
    changes_->addWidget(page);
    *layoutOut = layout;
    return page;
}

// Makes a row: a check box with the name, and the editor that is on only while the box is ticked. With a page it
// goes at the end of that page; without one the caller places the row's line itself.
ChangeManyDialog::ChangeRow ChangeManyDialog::addChangeRow(QVBoxLayout* page, const QString& name, QWidget* editor,
                                                          const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* line = new QWidget(this);
    auto* row = new QHBoxLayout(line);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.gap());
    auto* use = new QCheckBox(name, line);
    use->setStyle(t.controlStyle());
    use->setToolTip(tip);
    use->setFixedWidth(t.labelColumn() + t.rowHeight());
    line->setMinimumHeight(t.controlHeight());
    editor->setParent(line);
    editor->setEnabled(false);
    row->addWidget(use);
    row->addWidget(editor, 1);
    if (page != nullptr)
        page->insertWidget(page->count() - 1, line);
    connect(use, &QCheckBox::toggled, editor, &QWidget::setEnabled);
    // The editor was made first, so Tab is told to reach the box before it.
    QWidget::setTabOrder(use, editor);
    return {use, editor, line};
}

// Adds the texture placement rows to the wall or room page, in a section that starts folded: offset, rotation,
// tile size, reset and the one surface they change.
ChangeManyDialog::TextureRows ChangeManyDialog::addTextureRows(QVBoxLayout* page, bool wall)
{
    const Theme& t = Theme::instance();
    TextureRows rows;
    auto* section = new InspectorSection(tr("Texture placement"), this);
    page->insertWidget(page->count() - 1, section);
    auto* pair = new QWidget(this);
    auto* pairLayout = new QHBoxLayout(pair);
    pairLayout->setContentsMargins(0, 0, 0, 0);
    pairLayout->setSpacing(t.gapTight());
    rows.offsetU = makeSpin(-plynth::kMaxSurfaceUvOffset, plynth::kMaxSurfaceUvOffset, 0.0, tr("Metres to move the texture along the surface"));
    rows.offsetV = makeSpin(-plynth::kMaxSurfaceUvOffset, plynth::kMaxSurfaceUvOffset, 0.0,
                            tr("Metres to move the texture up the surface, or across a floor"));
    pairLayout->addWidget(rows.offsetU, 1);
    pairLayout->addWidget(rows.offsetV, 1);
    rows.offset = addChangeRow(nullptr, tr("Offset"), pair, tr("Move the texture on the surfaces of every picked part"));
    QWidget::setTabOrder(rows.offset.use, rows.offsetU);
    QWidget::setTabOrder(rows.offsetU, rows.offsetV);
    QDoubleSpinBox* turn = makeSpin(-plynth::kMaxSurfaceUvRotation, plynth::kMaxSurfaceUvRotation, 0.0,
                                    tr("Degrees to turn the texture counter clockwise"));
    turn->setSuffix(tr(" deg"));
    rows.rotation = addChangeRow(nullptr, tr("Rotation"), turn, tr("Turn the texture on the surfaces of every picked part"));
    QDoubleSpinBox* tile = makeSpin(0.0, plynth::kMaxSurfaceTileSize, 0.0,
                                    tr("Metres per texture repeat. Material's uses the tile size of the material"));
    tile->setSpecialValueText(tr("Material's"));
    rows.tileSize = addChangeRow(nullptr, tr("Tile size"), tile, tr("Set the texture tile size on the surfaces of every picked part"));
    rows.reset = addChangeRow(nullptr, tr("Reset"), parts::hint(tr("take the texture placement off"), TextRole::Body, this),
                              tr("Take the texture placement off the surfaces of every picked part"));
    auto* surface = new QComboBox(this);
    surface->setStyle(t.controlStyle());
    if (wall) {
        surface->addItem(tr("Left side"), QStringLiteral("left"));
        surface->addItem(tr("Right side"), QStringLiteral("right"));
        surface->setToolTip(tr("Left and right as seen walking along each wall from its start point to its end point"));
    } else {
        surface->addItem(tr("Floor"), QStringLiteral("floor"));
        surface->addItem(tr("Ceiling"), QStringLiteral("ceiling"));
        surface->setToolTip(tr("The floor or the ceiling of each picked room"));
    }
    rows.surface = addChangeRow(nullptr, tr("Only one surface"), surface,
                                tr("Change the texture of one surface of each picked part instead of both"));
    for (const ChangeRow& row : {rows.offset, rows.rotation, rows.tileSize, rows.reset, rows.surface})
        section->addWide(row.line);
    section->setAdvanced(true);
    const ChangeRow reset = rows.reset;
    const std::array<ChangeRow, 3> values{rows.offset, rows.rotation, rows.tileSize};
    connect(reset.use, &QCheckBox::toggled, this, [values](bool on) {
        if (on)
            for (const ChangeRow& row : values)
                row.use->setChecked(false);
    });
    for (const ChangeRow& row : values) {
        connect(row.use, &QCheckBox::toggled, this, [reset](bool on) {
            if (on)
                reset.use->setChecked(false);
        });
    }
    for (const ChangeRow& row : {rows.offset, rows.rotation, rows.tileSize, rows.reset, rows.surface})
        connect(row.use, &QCheckBox::toggled, this, [this]() { refreshMatches(); });
    return rows;
}

// Adds the ticked texture placement rows to a change.
void ChangeManyDialog::readTextureRows(const TextureRows& rows, plynth::PartChange& change) const
{
    if (rows.offset.use->isChecked())
        change.uvOffset = std::array<double, 2>{rows.offsetU->value(), rows.offsetV->value()};
    if (rows.rotation.use->isChecked())
        change.uvRotation = static_cast<QDoubleSpinBox*>(rows.rotation.editor)->value();
    if (rows.tileSize.use->isChecked()) {
        const double value = static_cast<QDoubleSpinBox*>(rows.tileSize.editor)->value();
        change.uvTileSize = value < plynth::kMinSurfaceTileSize ? 0.0 : value;
    }
    change.uvReset = rows.reset.use->isChecked();
    if (rows.surface.use->isChecked())
        change.uvSurface = static_cast<QComboBox*>(rows.surface.editor)->currentData().toString().toStdString();
}

// A metre spin box with a range.
QDoubleSpinBox* ChangeManyDialog::makeSpin(double min, double max, double value, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(this);
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.01);
    spin->setValue(value);
    spin->setSuffix(tr(" m"));
    spin->setFont(t.font(TextRole::Mono));
    spin->setStyle(t.controlStyle());
    spin->setKeyboardTracking(false);
    spin->setToolTip(tip);
    return spin;
}

// An editable list of ids that also takes typed text. Its first entry is empty, which clears the value.
QComboBox* ChangeManyDialog::makeIdCombo(const std::vector<std::string>& ids, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* combo = new QComboBox(this);
    combo->setEditable(true);
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    combo->addItem(QString());
    for (const std::string& id : ids)
        combo->addItem(fromCore(id));
    combo->setCurrentIndex(0);
    combo->setCompleter(new QCompleter(combo->model(), combo));
    return combo;
}

// Lists the rooms of the chosen floor, or of every floor, keeping the choice when it is still there.
void ChangeManyDialog::fillRooms()
{
    const QSignalBlocker blocker(room_);
    const QString keep = room_->currentData().toString();
    room_->clear();
    room_->addItem(tr("Any room"), QString());
    const QString floorId = floor_->currentData().toString();
    for (const plynth::Floor& floor : document_.project().plan.floors) {
        if (!floorId.isEmpty() && fromCore(floor.id) != floorId)
            continue;
        for (const plynth::Room& room : floor.rooms) {
            QString name = fromCore(plynth::roomDisplayName(floor, room));
            if (floorId.isEmpty())
                name = tr("%1, %2").arg(name, fromCore(plynth::floorDisplayName(document_.project().plan, floor)));
            room_->addItem(name, fromCore(room.id));
            room_->setItemData(room_->count() - 1, tr("The id is %1").arg(fromCore(room.id)), Qt::ToolTipRole);
        }
    }
    const int index = room_->findData(keep);
    room_->setCurrentIndex(index < 0 ? 0 : index);
}

// The kind of part chosen.
plynth::SelectKind ChangeManyDialog::kind() const
{
    return static_cast<plynth::SelectKind>(kind_->currentData().toInt());
}

// The filter the rows describe.
plynth::PartFilter ChangeManyDialog::filter() const
{
    plynth::PartFilter result;
    result.kind = kind();
    if (const QString floor = floor_->currentData().toString(); !floor.isEmpty())
        result.floor = floor.toStdString();
    if (const QString room = room_->currentData().toString(); !room.isEmpty())
        result.room = room.toStdString();
    const bool usesSide = result.kind == plynth::SelectKind::Wall || result.kind == plynth::SelectKind::Opening;
    if (const QString side = side_->currentData().toString(); usesSide && !side.isEmpty())
        result.side = plynth::compassFromName(side.toStdString());
    const bool usesType = result.kind == plynth::SelectKind::Opening || result.kind == plynth::SelectKind::Room;
    if (const QString type = type_->currentData().toString(); usesType && !type.isEmpty())
        result.type = type.toStdString();
    const bool usesAsset = result.kind == plynth::SelectKind::Item || result.kind == plynth::SelectKind::Opening;
    if (const QString asset = asset_->currentText().trimmed(); usesAsset && !asset.isEmpty())
        result.asset = asset.toStdString();
    return result;
}

// The change the ticked rows of the shown page describe.
plynth::PartChange ChangeManyDialog::change() const
{
    plynth::PartChange result;
    const auto spin = [](const ChangeRow& row) { return static_cast<QDoubleSpinBox*>(row.editor)->value(); };
    const auto text = [](const ChangeRow& row) { return static_cast<QComboBox*>(row.editor)->currentText().trimmed().toStdString(); };
    const auto data = [](const ChangeRow& row) { return static_cast<QComboBox*>(row.editor)->currentData().toString().toStdString(); };
    switch (kind()) {
    case plynth::SelectKind::Wall:
        if (wallThickness_.use->isChecked())
            result.thickness = spin(wallThickness_);
        if (wallHeight_.use->isChecked())
            result.height = spin(wallHeight_);
        result.clearHeight = wallClearHeight_.use->isChecked();
        if (wallInside_.use->isChecked())
            result.materialInside = text(wallInside_);
        if (wallOutside_.use->isChecked())
            result.materialOutside = text(wallOutside_);
        readTextureRows(wallTexture_, result);
        break;
    case plynth::SelectKind::Opening:
        if (openingType_.use->isChecked())
            result.type = data(openingType_);
        if (openingShape_.use->isChecked())
            result.shape = data(openingShape_);
        if (openingWidth_.use->isChecked())
            result.width = spin(openingWidth_);
        if (openingHeight_.use->isChecked())
            result.height = spin(openingHeight_);
        if (openingSill_.use->isChecked())
            result.sill = spin(openingSill_);
        if (openingAsset_.use->isChecked())
            result.asset = text(openingAsset_);
        break;
    case plynth::SelectKind::Item:
        if (itemAsset_.use->isChecked())
            result.asset = text(itemAsset_);
        break;
    case plynth::SelectKind::Room:
        if (roomType_.use->isChecked())
            result.type = data(roomType_);
        if (roomFloor_.use->isChecked())
            result.floorMaterial = text(roomFloor_);
        if (roomWalls_.use->isChecked())
            result.wallMaterial = text(roomWalls_);
        if (roomCeiling_.use->isChecked())
            result.ceilingMaterial = text(roomCeiling_);
        readTextureRows(roomTexture_, result);
        break;
    }
    return result;
}

// Shows the filters and the change page that belong to the chosen kind and counts the matches again.
void ChangeManyDialog::kindChanged()
{
    const plynth::SelectKind chosen = kind();
    const bool usesSide = chosen == plynth::SelectKind::Wall || chosen == plynth::SelectKind::Opening;
    const bool usesType = chosen == plynth::SelectKind::Opening || chosen == plynth::SelectKind::Room;
    const bool usesAsset = chosen == plynth::SelectKind::Item || chosen == plynth::SelectKind::Opening;
    side_->setEnabled(usesSide);
    type_->setEnabled(usesType);
    asset_->setEnabled(usesAsset);
    if (sideName_ != nullptr)
        sideName_->setEnabled(usesSide);
    if (typeName_ != nullptr)
        typeName_->setEnabled(usesType);
    if (assetName_ != nullptr)
        assetName_->setEnabled(usesAsset);
    {
        const QSignalBlocker blocker(type_);
        type_->clear();
        type_->addItem(tr("Any type"), QString());
        if (chosen == plynth::SelectKind::Opening) {
            type_->addItem(tr("Door"), QStringLiteral("door"));
            type_->addItem(tr("Window"), QStringLiteral("window"));
            type_->addItem(tr("Plain opening"), QStringLiteral("plain"));
        } else if (chosen == plynth::SelectKind::Room) {
            for (const plynth::RoomType& type : plynth::roomTypes())
                type_->addItem(fromCore(type.name), fromCore(type.id));
        }
    }
    const int page = chosen == plynth::SelectKind::Wall      ? kWallPage
                     : chosen == plynth::SelectKind::Opening ? kOpeningPage
                     : chosen == plynth::SelectKind::Item    ? kItemPage
                                                           : kRoomPage;
    changes_->setCurrentIndex(page);
    say(QString());
    refreshMatches();
}

// Counts the parts the filter picks and turns Apply on when something would change.
void ChangeManyDialog::refreshMatches()
{
    matches_ = plynth::selectParts(document_.project(), filter());
    if (!matches_.status.ok()) {
        count_->setText(fromCore(matches_.status.message));
        matches_.parts.clear();
    } else {
        count_->setText(countPhrase(kind(), static_cast<int>(matches_.parts.size())));
    }
    apply_->setEnabled(!matches_.parts.empty() && !plynth::changeIsEmpty(change()) && !document_.isReadOnly());
}

// Changes every matching part through the runner. An item asset needs the size the library measured.
void ChangeManyDialog::apply()
{
    if (!apply_->isEnabled())
        return;
    plynth::PartChange wanted = change();
    if (kind() == plynth::SelectKind::Item && wanted.asset.has_value() && !wanted.asset->empty()) {
        plynth::AssetCatalog* catalog = host_.catalog();
        if (catalog == nullptr) {
            say(LibraryHost::noLibraryReason(), true);
            return;
        }
        const plynth::ItemAsset asset = plynth::itemAssetFor(*catalog, *wanted.asset);
        if (!asset.status.ok()) {
            say(fromCore(asset.status.message), true);
            return;
        }
        wanted.assetSize = asset.size;
    }
    const int count = static_cast<int>(matches_.parts.size());
    const plynth::Status status =
        runner_(std::make_unique<plynth::BulkChangeCommand>(kind(), matches_.parts, std::move(wanted)));
    say(status.ok() ? tr("Changed %n part(s). Undo (Ctrl+Z) takes them all back.", nullptr, count) : fromCore(status.message),
        !status.ok());
    refreshMatches();
}

// For checks only: chooses what to change.
void ChangeManyDialog::setKindIndex(int index)
{
    kind_->setCurrentIndex(index);
}

// For checks only: the text of the match count.
QString ChangeManyDialog::countText() const
{
    return count_->text();
}

}
