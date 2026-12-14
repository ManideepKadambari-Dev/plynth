#include "FinishGroups.h"

#include "catalog/LibraryHost.h"
#include "inspector/Sections.h"
#include "theme/Theme.h"
#include "window/BackgroundTask.h"
#include "tools/ToolController.h"

#include <plynth/core/ArchDetails.h>
#include <plynth/core/BuildCheck.h>
#include <plynth/core/Document.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/commands/DetailCommands.h>
#include <plynth/core/commands/FinishCommands.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

constexpr int kPreviewLines = 12;

// The word a preview line uses for what a seed changed.
QString targetWord(plynth::VariationTarget target)
{
    switch (target) {
    case plynth::VariationTarget::Item:
        return QObject::tr("furniture");
    case plynth::VariationTarget::RoomFloor:
        return QObject::tr("floor");
    case plynth::VariationTarget::RoomWall:
        return QObject::tr("room walls");
    case plynth::VariationTarget::WallInside:
        return QObject::tr("inside wall");
    case plynth::VariationTarget::Outside:
        return QObject::tr("outside");
    }
    return QString();
}

// A muted name for the left column.
QLabel* makeName(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    return name;
}

// A metre spin box in JetBrains Mono that sends its value only when an edit is finished or a step is taken.
QDoubleSpinBox* makeSpin(QWidget* parent, double min, double max, double step, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(parent);
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(QObject::tr(" m"));
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    return spin;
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

// Adds the Trim title, one block of rows for each kind and the railing height.
TrimGroup::TrimGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    InspectorSection* section = nullptr;
    grid = openSection(grid, tr("Trim"), true, &section);
    title_ = section;
    addKind(grid, plynth::TrimKind::Skirting, tr("Skirting"), tr("Skirting boards along the bottom of the walls of every room"));
    addKind(grid, plynth::TrimKind::Cornice, tr("Cornice"), tr("Cornices where the walls of a room meet the ceiling"));
    addKind(grid, plynth::TrimKind::Casing, tr("Casing"), tr("Casings round both faces of every door"));
    addKind(grid, plynth::TrimKind::Sill, tr("Sill"), tr("Sills under both faces of every window with a straight bottom"));
    addKind(grid, plynth::TrimKind::Railing, tr("Railing"), tr("Railings on the open sides of stairs and guards round stair holes"));

    const QString tip = tr("Height of the top of a stair railing above the steps");
    QLabel* name = makeName(grid, tr("Railing height"), tip);
    railingHeight_ = makeSpin(grid->parentWidget(), plynth::kMinRailingHeight, plynth::kMaxRailingHeight, 0.05, tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(railingHeight_, row, 1);
    editors_.push_back(railingHeight_);
    connect(railingHeight_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_)
            return;
        plynth::TrimSettings trim = document_.project().settings.trim;
        trim.railingHeight = value;
        if (!controller_.run(std::make_unique<plynth::SetTrimCommand>(trim)).ok())
            refresh();
    });
    refresh();
}

// Adds the rows of one kind: its switch with the profile beside it, then its height and depth.
void TrimGroup::addKind(QGridLayout* grid, plynth::TrimKind kind, const QString& name, const QString& tip)
{
    const Theme& t = Theme::instance();
    const QString id = fromCore(plynth::trimKindName(kind));
    KindRow row;
    row.kind = kind;
    row.on = new QCheckBox(name, grid->parentWidget());
    t.setText(row.on, TextRole::Small);
    row.on->setToolTip(tip + tr(". Untick to leave it out of the build."));
    row.profile = new QComboBox(grid->parentWidget());
    t.setText(row.profile, TextRole::Body);
    row.profile->setStyle(t.controlStyle());
    row.profile->setToolTip(tr("The cross section of the %1. Profiles in the library's shapes folder are listed too.")
                                .arg(name.toLower()));
    int at = grid->rowCount();
    grid->addWidget(row.on, at, 0, Qt::AlignVCenter);
    grid->addWidget(row.profile, at, 1);

    const bool casing = kind == plynth::TrimKind::Casing;
    row.height = makeSpin(grid->parentWidget(), plynth::kMinTrimSize, plynth::kMaxTrimSize, 0.005,
                          casing ? tr("Width of the casing across the wall face") : tr("Size of the profile up the wall"));
    row.depth = makeSpin(grid->parentWidget(), plynth::kMinTrimSize, plynth::kMaxTrimSize, 0.005,
                         tr("How far it stands out from the wall"));
    auto* sizes = new QWidget(grid->parentWidget());
    auto* line = new QHBoxLayout(sizes);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.unit() * 2);
    line->addWidget(row.height, 1);
    line->addWidget(row.depth, 1);
    at = grid->rowCount();
    grid->addWidget(makeName(grid, casing ? tr("Width, depth") : tr("Height, depth"),
                             tr("The size of the profile: across, then out from the wall")),
                    at, 0, Qt::AlignVCenter);
    grid->addWidget(sizes, at, 1);

    for (QWidget* widget : {static_cast<QWidget*>(row.on), static_cast<QWidget*>(row.profile),
                            static_cast<QWidget*>(row.height), static_cast<QWidget*>(row.depth)})
        editors_.push_back(widget);
    rows_.push_back(row);
    const size_t index = rows_.size() - 1;
    connect(row.on, &QCheckBox::clicked, this, [this, index]() { edit(rows_[index]); });
    connect(row.profile, &QComboBox::activated, this, [this, index]() { edit(rows_[index]); });
    connect(row.height, &QDoubleSpinBox::valueChanged, this, [this, index]() { edit(rows_[index]); });
    connect(row.depth, &QDoubleSpinBox::valueChanged, this, [this, index]() { edit(rows_[index]); });
}

// Runs SetTrimCommand with one kind as its rows show it. The rows go back to the project on a refusal.
void TrimGroup::edit(const KindRow& row)
{
    if (refreshing_)
        return;
    plynth::TrimSettings trim = document_.project().settings.trim;
    plynth::TrimStyle& style = plynth::trimStyle(trim, row.kind);
    style.enabled = row.on->isChecked();
    style.profile = row.profile->currentData().toString().toStdString();
    style.height = row.height->value();
    style.depth = row.depth->value();
    if (trim == document_.project().settings.trim)
        return;
    if (!controller_.run(std::make_unique<plynth::SetTrimCommand>(trim)).ok())
        refresh();
}

// Fills every row from the project. A profile the registry does not know stays listed so the row shows it.
void TrimGroup::refresh()
{
    refreshing_ = true;
    const plynth::TrimSettings& trim = document_.project().settings.trim;
    const bool editable = !document_.isReadOnly();
    const std::vector<const plynth::TrimProfile*> profiles = plynth::allTrimProfiles();
    for (const KindRow& row : rows_) {
        const plynth::TrimStyle& style = plynth::trimStyle(trim, row.kind);
        {
            const QSignalBlocker blocker(row.profile);
            row.profile->clear();
            for (const plynth::TrimProfile* profile : profiles)
                row.profile->addItem(fromCore(profile->name()), fromCore(profile->id()));
            const QString current = QString::fromStdString(style.profile);
            int index = row.profile->findData(current);
            if (index < 0) {
                row.profile->addItem(tr("%1 (not found)").arg(current), current);
                index = row.profile->count() - 1;
            }
            row.profile->setCurrentIndex(index);
        }
        {
            const QSignalBlocker blocker(row.on);
            row.on->setChecked(style.enabled);
        }
        setSpin(row.height, style.height);
        setSpin(row.depth, style.depth);
        row.on->setEnabled(editable);
        row.profile->setEnabled(editable && style.enabled);
        row.height->setEnabled(editable && style.enabled);
        row.depth->setEnabled(editable && style.enabled);
    }
    setSpin(railingHeight_, trim.railingHeight);
    railingHeight_->setEnabled(editable && trim.railing.enabled);
    refreshing_ = false;
}

namespace {

// The value of a room type rule box: 0 the built-in rule, 1 on, 2 off.
std::optional<bool> ruleOf(const QComboBox* box)
{
    const int value = box->currentData().toInt();
    if (value == 1)
        return true;
    if (value == 2)
        return false;
    return std::nullopt;
}

// Fills a room type rule box, naming what the built-in rule gives, and selects the plan's own value.
void fillRule(QComboBox* box, bool builtIn, const std::optional<bool>& own)
{
    const QSignalBlocker blocker(box);
    box->clear();
    box->addItem(builtIn ? QObject::tr("Built-in (on)") : QObject::tr("Built-in (off)"), 0);
    box->addItem(QObject::tr("On"), 1);
    box->addItem(QObject::tr("Off"), 2);
    box->setCurrentIndex(own ? (*own ? 1 : 2) : 0);
}

// Two widgets side by side in one cell.
QWidget* pairOf(QWidget* parent, QWidget* left, QWidget* right)
{
    auto* both = new QWidget(parent);
    auto* line = new QHBoxLayout(both);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(Theme::instance().unit() * 2);
    line->addWidget(left, 1);
    line->addWidget(right, 1);
    return both;
}

// A combo box in the theme's look.
QComboBox* makeCombo(QWidget* parent, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* box = new QComboBox(parent);
    t.setText(box, TextRole::Body);
    box->setStyle(t.controlStyle());
    box->setToolTip(tip);
    return box;
}

}

// Adds the Details title, the coping and slab edge rows and the room type rows.
DetailsGroup::DetailsGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    grid_ = openSection(grid, tr("Details"), true);
    QWidget* host = grid_->parentWidget();

    coping_ = new QCheckBox(tr("Copings"), host);
    t.setText(coping_, TextRole::Small);
    coping_->setToolTip(tr("A coping on top of every flat roof parapet, reaching past both faces so rain drips clear"));
    copingThickness_ = makeSpin(host, plynth::kMinCopingThickness, plynth::kMaxCopingThickness, 0.005,
                                tr("Thickness of the coping"));
    copingOverhang_ = makeSpin(host, plynth::kMinCopingOverhang, plynth::kMaxCopingOverhang, 0.005,
                               tr("How far the coping reaches past each face of the parapet"));
    int row = grid_->rowCount();
    grid_->addWidget(coping_, row, 0, Qt::AlignVCenter);
    grid_->addWidget(pairOf(host, copingThickness_, copingOverhang_), row, 1);

    slabEdge_ = new QCheckBox(tr("Slab edges"), host);
    t.setText(slabEdge_, TextRole::Small);
    slabEdge_->setToolTip(tr("A band over the slab edge at every floor line above the ground"));
    slabEdgeProfile_ = makeCombo(host, tr("The cross section of the slab edge band"));
    row = grid_->rowCount();
    grid_->addWidget(slabEdge_, row, 0, Qt::AlignVCenter);
    grid_->addWidget(slabEdgeProfile_, row, 1);
    slabEdgeHeight_ = makeSpin(host, plynth::kMinSlabEdgeHeight, plynth::kMaxSlabEdgeHeight, 0.01, tr("Height of the band"));
    slabEdgeDepth_ = makeSpin(host, plynth::kMinSlabEdgeDepth, plynth::kMaxSlabEdgeDepth, 0.005,
                              tr("How far the band stands out from the wall"));
    row = grid_->rowCount();
    grid_->addWidget(makeName(grid_, tr("Height, depth"), tr("The size of the slab edge band")), row, 0, Qt::AlignVCenter);
    grid_->addWidget(pairOf(host, slabEdgeHeight_, slabEdgeDepth_), row, 1);

    roomType_ = makeCombo(host, tr("The room type whose skirting and cornices are shown below"));
    row = grid_->rowCount();
    grid_->addWidget(makeName(grid_, tr("Room type"), tr("Skirting and cornices per room type")), row, 0, Qt::AlignVCenter);
    grid_->addWidget(roomType_, row, 1);
    roomSkirting_ = makeCombo(host, tr("Skirting in rooms of this type"));
    roomCornice_ = makeCombo(host, tr("Cornices in rooms of this type"));
    row = grid_->rowCount();
    grid_->addWidget(makeName(grid_, tr("Skirting, cornice"),
                              tr("Bathrooms, washrooms, toilets, laundries, utility rooms, storage and garages have "
                                 "none unless set here")),
                     row, 0, Qt::AlignVCenter);
    grid_->addWidget(pairOf(host, roomSkirting_, roomCornice_), row, 1);

    connect(coping_, &QCheckBox::clicked, this, [this]() { editDetails(); });
    connect(slabEdge_, &QCheckBox::clicked, this, [this]() { editDetails(); });
    connect(slabEdgeProfile_, &QComboBox::activated, this, [this]() { editDetails(); });
    for (QDoubleSpinBox* spin : {copingThickness_, copingOverhang_, slabEdgeHeight_, slabEdgeDepth_})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this]() { editDetails(); });
    connect(roomType_, &QComboBox::activated, this, [this]() { refresh(); });
    connect(roomSkirting_, &QComboBox::activated, this, [this]() { editRoomType(); });
    connect(roomCornice_, &QComboBox::activated, this, [this]() { editRoomType(); });
    refresh();
}

// Runs SetPlanDetailsCommand with the coping and slab edge rows. The rows go back to the plan on a refusal.
void DetailsGroup::editDetails()
{
    if (refreshing_)
        return;
    plynth::PlanDetails details = document_.plan().details;
    details.coping.enabled = coping_->isChecked();
    details.coping.thickness = copingThickness_->value();
    details.coping.overhang = copingOverhang_->value();
    details.slabEdge.enabled = slabEdge_->isChecked();
    const QString profile = slabEdgeProfile_->currentData().toString();
    if (!profile.isEmpty())
        details.slabEdge.profile = profile.toStdString();
    details.slabEdge.height = slabEdgeHeight_->value();
    details.slabEdge.depth = slabEdgeDepth_->value();
    if (details == document_.plan().details)
        return;
    if (!controller_.run(std::make_unique<plynth::SetPlanDetailsCommand>(details)).ok())
        refresh();
}

// Runs SetRoomTypeTrimCommand for the room type shown.
void DetailsGroup::editRoomType()
{
    if (refreshing_)
        return;
    const std::string type = roomType_->currentData().toString().toStdString();
    if (type.empty())
        return;
    controller_.run(std::make_unique<plynth::SetRoomTypeTrimCommand>(type, ruleOf(roomSkirting_), ruleOf(roomCornice_)));
    refresh();
}

// Fills every row from the plan. The room type shown stays when it is still listed.
void DetailsGroup::refresh()
{
    refreshing_ = true;
    const plynth::PlanDetails& details = document_.plan().details;
    const bool editable = !document_.isReadOnly();
    {
        const QSignalBlocker blocker(coping_);
        coping_->setChecked(details.coping.enabled);
    }
    setSpin(copingThickness_, details.coping.thickness);
    setSpin(copingOverhang_, details.coping.overhang);
    {
        const QSignalBlocker blocker(slabEdge_);
        slabEdge_->setChecked(details.slabEdge.enabled);
    }
    {
        const QSignalBlocker blocker(slabEdgeProfile_);
        slabEdgeProfile_->clear();
        for (const plynth::TrimProfile* profile : plynth::allTrimProfiles())
            slabEdgeProfile_->addItem(fromCore(profile->name()), fromCore(profile->id()));
        const QString current = QString::fromStdString(details.slabEdge.profile);
        int index = slabEdgeProfile_->findData(current);
        if (index < 0) {
            slabEdgeProfile_->addItem(tr("%1 (not found)").arg(current), current);
            index = slabEdgeProfile_->count() - 1;
        }
        slabEdgeProfile_->setCurrentIndex(index);
    }
    setSpin(slabEdgeHeight_, details.slabEdge.height);
    setSpin(slabEdgeDepth_, details.slabEdge.depth);
    {
        const QSignalBlocker blocker(roomType_);
        const QString shown = roomType_->currentData().toString();
        roomType_->clear();
        for (const plynth::RoomType& type : plynth::roomTypes())
            roomType_->addItem(fromCore(type.name), fromCore(type.id));
        for (const plynth::RoomTypeTrim& own : details.roomTypes) {
            if (roomType_->findData(fromCore(own.roomType)) < 0)
                roomType_->addItem(fromCore(own.roomType), fromCore(own.roomType));
        }
        const int index = roomType_->findData(shown);
        roomType_->setCurrentIndex(index >= 0 ? index : 0);
    }
    const std::string type = roomType_->currentData().toString().toStdString();
    const plynth::RoomTypeTrim* own = plynth::findRoomTypeTrim(details, type);
    const std::optional<std::string> typeId = type.empty() ? std::optional<std::string>() : std::optional<std::string>(type);
    fillRule(roomSkirting_, plynth::builtInRoomTrim(typeId, plynth::TrimKind::Skirting), own ? own->skirting : std::nullopt);
    fillRule(roomCornice_, plynth::builtInRoomTrim(typeId, plynth::TrimKind::Cornice), own ? own->cornice : std::nullopt);

    coping_->setEnabled(editable);
    copingThickness_->setEnabled(editable && details.coping.enabled);
    copingOverhang_->setEnabled(editable && details.coping.enabled);
    slabEdge_->setEnabled(editable);
    slabEdgeProfile_->setEnabled(editable && details.slabEdge.enabled);
    slabEdgeHeight_->setEnabled(editable && details.slabEdge.enabled);
    slabEdgeDepth_->setEnabled(editable && details.slabEdge.enabled);
    roomType_->setEnabled(roomType_->count() > 0);
    roomSkirting_->setEnabled(editable && !type.empty());
    roomCornice_->setEnabled(editable && !type.empty());
    refreshing_ = false;
}

// Adds the Variation title, the seed with Randomize beside it, the two switches and a note.
VariationGroup::VariationGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid,
                               QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    InspectorSection* section = nullptr;
    grid = openSection(grid, tr("Variation"), true, &section);
    title_ = section;

    const QString seedTip = tr("The seed of this build's variation. The same seed always gives the same building. "
                               "0 builds the plan exactly as marked.");
    seed_ = new QSpinBox(grid->parentWidget());
    seed_->setRange(0, INT_MAX);
    t.setText(seed_, TextRole::Mono);
    seed_->setKeyboardTracking(false);
    seed_->setStyle(t.controlStyle());
    seed_->setToolTip(seedTip);
    randomize_ = new QPushButton(tr("Randomize"), grid->parentWidget());
    randomize_->setToolTip(tr("Pick a new random seed"));
    auto* seedRow = new QWidget(grid->parentWidget());
    auto* line = new QHBoxLayout(seedRow);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(t.unit() * 2);
    line->addWidget(seed_, 1);
    line->addWidget(randomize_);
    const int at = grid->rowCount();
    grid->addWidget(makeName(grid, tr("Seed"), seedTip), at, 0, Qt::AlignVCenter);
    grid->addWidget(seedRow, at, 1);

    furniture_ = new QCheckBox(tr("Vary furniture"), grid->parentWidget());
    t.setText(furniture_, TextRole::Body);
    furniture_->setToolTip(tr("Let the seed swap furniture for other measured assets of the same category and a similar size"));
    grid->addWidget(furniture_, grid->rowCount(), 1);
    materials_ = new QCheckBox(tr("Vary materials"), grid->parentWidget());
    t.setText(materials_, TextRole::Body);
    materials_->setToolTip(tr("Let the seed pick other floor, inside wall and outside materials of the same group"));
    grid->addWidget(materials_, grid->rowCount(), 1);

    note_ = new QLabel(grid->parentWidget());
    t.setText(note_, TextRole::Small);
    note_->setWordWrap(true);
    t.setRole(note_, Role::Hint);
    grid->addWidget(note_, grid->rowCount(), 0, 1, 2);

    const QString previewTip = tr("List what this seed picks without building: the furniture and materials it swaps, "
                                  "the catalog doors and windows and the props of each room");
    previewButton_ = new QPushButton(tr("Preview"), grid->parentWidget());
    previewButton_->setToolTip(previewTip);
    const int previewRow = grid->rowCount();
    grid->addWidget(makeName(grid, tr("This seed"), previewTip), previewRow, 0, Qt::AlignVCenter);
    grid->addWidget(previewButton_, previewRow, 1, Qt::AlignLeft);
    previewText_ = new QLabel(grid->parentWidget());
    previewText_->setTextFormat(Qt::PlainText);
    t.setText(previewText_, TextRole::Mono);
    previewText_->setWordWrap(true);
    previewText_->setToolTip(tr("What the seed picks, as \"plynth variation preview\" lists it. Nothing is built."));
    previewText_->hide();
    grid->addWidget(previewText_, grid->rowCount(), 0, 1, 2);
    connect(previewButton_, &QPushButton::clicked, this, &VariationGroup::preview);

    editors_ = {seed_, randomize_, furniture_, materials_};
    connect(seed_, &QSpinBox::valueChanged, this, [this](int value) {
        plynth::VariationSettings settings = document_.project().settings.variation;
        settings.seed = static_cast<std::uint32_t>(value);
        edit(settings);
    });
    connect(randomize_, &QPushButton::clicked, this, [this]() {
        plynth::VariationSettings settings = document_.project().settings.variation;
        settings.seed = static_cast<std::uint32_t>(QRandomGenerator::global()->bounded(1, INT_MAX));
        edit(settings);
    });
    connect(furniture_, &QCheckBox::clicked, this, [this](bool on) {
        plynth::VariationSettings settings = document_.project().settings.variation;
        settings.furniture = on;
        edit(settings);
    });
    connect(materials_, &QCheckBox::clicked, this, [this](bool on) {
        plynth::VariationSettings settings = document_.project().settings.variation;
        settings.materials = on;
        edit(settings);
    });
    refresh();
}

// Runs SetVariationCommand when the settings changed. The controls go back to the project on a refusal.
void VariationGroup::edit(plynth::VariationSettings settings)
{
    if (refreshing_ || settings == document_.project().settings.variation)
        return;
    if (!controller_.run(std::make_unique<plynth::SetVariationCommand>(settings)).ok())
        refresh();
}

// Fills the controls from the project.
void VariationGroup::refresh()
{
    refreshing_ = true;
    const plynth::VariationSettings& variation = document_.project().settings.variation;
    {
        const QSignalBlocker blocker(seed_);
        seed_->setValue(static_cast<int>(std::min<std::uint32_t>(variation.seed, INT_MAX)));
    }
    {
        const QSignalBlocker blocker(furniture_);
        furniture_->setChecked(variation.furniture);
    }
    {
        const QSignalBlocker blocker(materials_);
        materials_->setChecked(variation.materials);
    }
    note_->setText(variation.seed == 0 ? tr("Seed 0 builds the plan exactly as marked.")
                                       : tr("The build varies the plan with this seed. Set it to 0 for the plan as marked."));
    if (previewed_ && *previewed_ != document_.project()) {
        const Theme& t = Theme::instance();
        previewed_.reset();
        t.setText(previewText_, TextRole::Small);
        previewText_->setText(tr("The project changed since this preview. Press Preview again."));
    }
    refreshing_ = false;
}

// Runs core's previewVariation for the project's seed with the open library on a worker, so a large project does
// not stop the window (issue 179). The list comes when it is done.
void VariationGroup::preview()
{
    if (task_ != nullptr && task_->running())
        return;
    LibraryHost* host = controller_.library();
    std::optional<plynth::LibraryPaths> library;
    if (host != nullptr && host->hasLibrary())
        library = host->paths();
    const plynth::Project project = document_.project();
    auto result = std::make_shared<plynth::VariationPreview>();
    // A preview writes nothing, so a close does not wait for it.
    delete task_;
    task_ = new BackgroundTask(nullptr, tr("Preview the seed"), this);
    connect(task_, &BackgroundTask::finished, this, [this, result, project](const QVariant&, bool) {
        previewButton_->setEnabled(true);
        showPreview(*result, project);
    });
    previewButton_->setEnabled(false);
    const Theme& t = Theme::instance();
    t.setText(previewText_, TextRole::Small);
    previewText_->setText(tr("Working out what the seed picks"));
    previewText_->show();
    task_->start([result, project, library](std::stop_token, const std::function<void(const QString&, int)>&) {
        *result = plynth::previewVariation(project, std::nullopt, library);
        return QVariant(true);
    });
}

// Says whether a preview is being worked out.
bool VariationGroup::previewBusy() const
{
    return task_ != nullptr && task_->running();
}

// Lists what the seed picked, a few lines of each kind at most. project is the one the preview was made from.
void VariationGroup::showPreview(const plynth::VariationPreview& result, const plynth::Project& project)
{
    const Theme& t = Theme::instance();
    const plynth::ResolvedBuild& resolved = result.resolved;

    QStringList lines;
    for (const plynth::VariationChange& change : resolved.changes) {
        if (change.target == plynth::VariationTarget::Outside)
            lines << tr("Outside: %1 to %2").arg(fromCore(change.from), fromCore(change.to));
        else
            lines << tr("%1 %2: %3 to %4").arg(fromCore(change.object), targetWord(change.target), fromCore(change.from),
                                               fromCore(change.to));
    }
    for (const plynth::PickedFrame& frame : resolved.frames)
        lines << tr("%1 frame: %2").arg(fromCore(frame.opening), fromCore(frame.asset));

    QStringList shown;
    const std::uint32_t seed = resolved.project.settings.variation.seed;
    if (lines.isEmpty())
        shown << tr("Seed %1 changes nothing.").arg(seed);
    else
        shown << tr("Seed %1: %2 changes, %3 catalog doors and windows.")
                     .arg(seed)
                     .arg(resolved.changes.size())
                     .arg(resolved.frames.size());
    for (qsizetype i = 0; i < lines.size() && i < kPreviewLines; ++i)
        shown << lines[i];
    if (lines.size() > kPreviewLines)
        shown << tr("and %1 more").arg(lines.size() - kPreviewLines);
    if (!result.library)
        shown << tr("No library is open, so nothing is picked from the catalog.");
    t.setText(previewText_, TextRole::Mono);
    previewText_->setText(shown.join(QLatin1Char('\n')));
    previewText_->show();
    previewed_ = project;
    // The project may have changed while the preview ran.
    refresh();
}

}
