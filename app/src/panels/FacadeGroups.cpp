#include "FacadeGroups.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "furniture/AssetPreview.h"
#include "inspector/Sections.h"
#include "materials/MaterialPicker.h"
#include "materials/MaterialRow.h"
#include "panels/HideRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"
#include "wallview/WallViewData.h"

#include <plynth/core/Document.h>
#include <plynth/core/Facade.h>
#include <plynth/core/JaliPatterns.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/commands/FacadeCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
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

// A value in JetBrains Mono for the right column.
QLabel* addValueRow(QGridLayout* grid, const QString& label, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    t.setText(value, TextRole::Mono);
    value->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(makeName(grid, label, tip), row, 0, Qt::AlignTop);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// The material's name from the library, or its id when the library lacks it.
QString materialName(const ToolController& controller, const std::string& id)
{
    if (const LibraryHost* host = controller.library())
        if (const plynth::MaterialCatalog* catalog = host->materialCatalog())
            if (const std::optional<plynth::MaterialRecord> record = catalog->material(id))
                return fromCore(record->name);
    return fromCore(id);
}

// "right side" or "left side", for the zone buttons.
QString sideText(plynth::WallSide side)
{
    return side == plynth::WallSide::Right ? QObject::tr("right side") : QObject::tr("left side");
}

}

// Adds the Cladding title, the list of zones and the two Add buttons.
CladdingList::CladdingList(plynth::Document& document, Selection& selection, ToolController& controller,
                           QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), selection_(selection), controller_(controller)
{
    const Theme& t = Theme::instance();
    grid = openSection(grid, tr("Cladding"), true);
    box_ = new QWidget(grid->parentWidget());
    list_ = new QVBoxLayout(box_);
    list_->setContentsMargins(0, 0, 0, 0);
    list_->setSpacing(t.unit());
    empty_ = new QLabel(tr("No cladding on this wall"), box_);
    t.setText(empty_, TextRole::Small);
    t.setRole(empty_, Role::Hint);
    empty_->setToolTip(tr("Cladding covers part of a wall face with its own material, such as wood battens or stone panels"));
    list_->addWidget(empty_);
    grid->addWidget(box_, grid->rowCount(), 0, 1, 2);

    const QString tip = tr("Add a cladding zone over the widest free stretch of one face of this wall. The wall view "
                           "then lets you drag it and its edges.");
    auto* buttons = new QWidget(grid->parentWidget());
    auto* row = new QHBoxLayout(buttons);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.unit() * 2);
    auto* right = new QPushButton(tr("Right side"), buttons);
    right->setToolTip(tip + tr(" This one adds it to the right side, looking from the wall's first point to its second."));
    auto* left = new QPushButton(tr("Left side"), buttons);
    left->setToolTip(tip + tr(" This one adds it to the left side, looking from the wall's first point to its second."));
    row->addWidget(right);
    row->addWidget(left);
    const int at = grid->rowCount();
    grid->addWidget(makeName(grid, tr("Add on"), tip), at, 0, Qt::AlignVCenter);
    grid->addWidget(buttons, at, 1);
    editors_ = {right, left};
    connect(right, &QPushButton::clicked, this, [this]() { add(plynth::WallSide::Right); });
    connect(left, &QPushButton::clicked, this, [this]() { add(plynth::WallSide::Left); });
}

// Rebuilds the zone buttons for a wall. A click selects the zone, which opens its page.
void CladdingList::refresh(const plynth::Wall& wall)
{
    const Theme& t = Theme::instance();
    wall_ = wall.id;
    while (list_->count() > 1) {
        QLayoutItem* item = list_->takeAt(1);
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    empty_->setVisible(wall.cladding.empty());
    for (const plynth::CladdingZone& zone : wall.cladding) {
        auto* button = new QPushButton(box_);
        t.setText(button, TextRole::Body);
        button->setText(tr("%1, %2, %3 to %4 m")
                            .arg(materialName(controller_, zone.material), sideText(zone.side))
                            .arg(zone.start, 0, 'f', 2)
                            .arg(zone.end, 0, 'f', 2));
        t.setRole(button, Role::Link);
        button->setToolTip(tr("Select cladding zone %1 to change its place, size and material").arg(fromCore(zone.id)));
        const QString id = fromCore(zone.id);
        connect(button, &QPushButton::clicked, this, [this, id]() { selection_.set(SelectionKind::Cladding, id); });
        list_->addWidget(button);
    }
}

// Adds a zone over the widest free stretch of one face and selects it.
void CladdingList::add(plynth::WallSide side)
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Wall* wall = floor ? plynth::findWall(*floor, wall_) : nullptr;
    if (wall == nullptr || document_.isReadOnly())
        return;
    const LibraryHost* host = controller_.library();
    const std::optional<std::string> material =
        startingCladdingMaterial(document_.project(), *wall, host != nullptr ? host->materialCatalog() : nullptr);
    if (!material.has_value()) {
        controller_.showMessage(tr("Cladding needs a material. Open the setup check to choose a library with materials."));
        return;
    }
    const std::optional<plynth::CladdingZone> zone = freeCladdingZone(*floor, *wall, side, *material);
    if (!zone.has_value()) {
        controller_.showMessage(tr("This face has no free stretch left for another cladding zone."));
        return;
    }
    auto command = std::make_unique<plynth::AddCladdingCommand>(wall->id, *zone);
    const plynth::AddCladdingCommand* raw = command.get();
    if (controller_.run(std::move(command)).ok())
        selection_.set(SelectionKind::Cladding, fromCore(raw->newCladdingId()));
}

// Adds a metre spin box row whose edits share one undo step for each visit.
QDoubleSpinBox* CladdingPage::addSpin(QGridLayout* grid, const QString& label, double min, double max, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.05);
    spin->setSuffix(tr(" m"));
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(makeName(grid, label, tip), row, 0, Qt::AlignVCenter);
    grid->addWidget(spin, row, 1);
    spin->installEventFilter(this);
    if (auto* line = spin->findChild<QLineEdit*>())
        line->installEventFilter(this);
    editors_.push_back(spin);
    spins_.push_back(spin);
    return spin;
}

// Builds the rows of the cladding page.
CladdingPage::CladdingPage(plynth::Document& document, Selection& selection, ToolController& controller,
                           QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), selection_(selection), controller_(controller)
{
    const Theme& t = Theme::instance();
    id_ = addValueRow(grid, tr("Cladding"), tr("The id of this cladding zone"));
    hideValueRow(grid, id_);
    wall_ = addValueRow(grid, tr("Wall"), tr("The wall that holds this cladding zone"));

    const QString sideTip = tr("The face of the wall the cladding covers, looking from the wall's first point to its second");
    side_ = new QComboBox(grid->parentWidget());
    t.setText(side_, TextRole::Body);
    side_->setStyle(t.controlStyle());
    side_->setToolTip(sideTip);
    side_->addItem(tr("Right side"), static_cast<int>(plynth::WallSide::Right));
    side_->addItem(tr("Left side"), static_cast<int>(plynth::WallSide::Left));
    const int sideRow = grid->rowCount();
    grid->addWidget(makeName(grid, tr("Face"), sideTip), sideRow, 0, Qt::AlignVCenter);
    grid->addWidget(side_, sideRow, 1);
    editors_.push_back(side_);

    start_ = addSpin(grid, tr("Start"), 0.0, 1000.0, tr("Where the cladding starts, along the wall from its first point"));
    end_ = addSpin(grid, tr("End"), 0.0, 1000.0, tr("Where the cladding ends, along the wall from its first point"));
    bottom_ = addSpin(grid, tr("Bottom"), 0.0, 100.0, tr("Height of the bottom edge of the cladding above the floor"));
    top_ = addSpin(grid, tr("Top"), 0.0, 100.0, tr("Height of the top edge of the cladding above the floor"));
    depth_ = addSpin(grid, tr("Depth"), 0.001, 1.0, tr("How far the cladding stands out from the wall face"));
    depth_->setSingleStep(0.005);

    const QString materialTip = tr("The material of the cladding, such as wood battens, dark metal or stone panels. "
                                   "The wall face under it keeps its own material.");
    material_ = new MaterialRow(grid->parentWidget());
    material_->setToolTip(materialTip);
    const int materialRow = grid->rowCount();
    grid->addWidget(makeName(grid, tr("Material"), materialTip), materialRow, 0, Qt::AlignVCenter);
    grid->addWidget(material_, materialRow, 1);
    editors_.push_back(material_);

    problem_ = new QLabel(grid->parentWidget());
    problem_->setTextFormat(Qt::PlainText);
    t.setText(problem_, TextRole::Small);
    problem_->setWordWrap(true);
    t.setTone(problem_, Tone::Warning);
    problem_->setToolTip(tr("What the build does with this cladding zone"));
    problem_->setVisible(false);
    grid->addWidget(problem_, grid->rowCount(), 0, 1, 2);

    connect(side_, &QComboBox::activated, this, [this]() { edit(0); });
    connect(start_, &QDoubleSpinBox::valueChanged, this, [this]() { edit(1); });
    connect(end_, &QDoubleSpinBox::valueChanged, this, [this]() { edit(2); });
    connect(bottom_, &QDoubleSpinBox::valueChanged, this, [this]() { edit(3); });
    connect(top_, &QDoubleSpinBox::valueChanged, this, [this]() { edit(4); });
    connect(depth_, &QDoubleSpinBox::valueChanged, this, [this]() { edit(5); });
    connect(material_, &QAbstractButton::clicked, this, &CladdingPage::openPicker);
    focusKey_ = controller_.nextMergeKey();
}

// Gives the boxes a new merge key each time one gets focus, so one visit is one undo step.
bool CladdingPage::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        for (QDoubleSpinBox* spin : spins_)
            if (watched == spin || watched->parent() == spin)
                focusKey_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The selected zone on the shown floor, or null.
const plynth::CladdingZone* CladdingPage::zone() const
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Cladding)
        return nullptr;
    return plynth::findCladding(*floor, selection_.id().toStdString());
}

// Fills the page from the selected zone: its values, its material and whether the build cuts it.
bool CladdingPage::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Wall* wall = nullptr;
    const plynth::CladdingZone* current =
        floor != nullptr && selection_.kind() == SelectionKind::Cladding
            ? plynth::findCladding(*floor, selection_.id().toStdString(), &wall)
            : nullptr;
    if (current == nullptr || wall == nullptr)
        return false;
    refreshing_ = true;
    const plynth::WallCurve curve = plynth::wallCurve(*floor, *wall);
    const double length = curve.valid ? curve.length : 1000.0;
    const double height = plynth::wallHeight(*floor, *wall);
    id_->setText(fromCore(current->id));
    wall_->setText(fromCore(wall->id));
    side_->setCurrentIndex(std::max(0, side_->findData(static_cast<int>(current->side))));
    const auto set = [](QDoubleSpinBox* spin, double max, double value) {
        const QSignalBlocker blocker(spin);
        spin->setMaximum(std::max(max, value));
        if (std::abs(spin->value() - value) >= 1e-9)
            spin->setValue(value);
    };
    set(start_, length, current->start);
    set(end_, length, current->end);
    set(bottom_, height, current->bottom);
    set(top_, height, current->top);
    set(depth_, 1.0, current->depth);

    QPixmap swatch;
    QString warning;
    QString name = fromCore(current->material);
    const LibraryHost* host = controller_.library();
    const plynth::MaterialCatalog* catalog = host != nullptr ? host->materialCatalog() : nullptr;
    const std::optional<plynth::MaterialRecord> record = catalog ? catalog->material(current->material) : std::nullopt;
    if (!record) {
        warning = tr("not in the library");
    } else {
        name = fromCore(record->name);
        if (record->state == plynth::MaterialState::Broken)
            warning = tr("broken");
        else if (record->thumbnail == plynth::ThumbnailState::Ok)
            swatch = AssetPreview::loadPixmap(QString::fromStdWString(record->thumbFile.wstring()),
                                              Theme::instance().materialSwatch(), material_->devicePixelRatioF());
    }
    material_->setContent(swatch, name, tr("set on this zone"), warning);

    const plynth::CladdingFaces faces = plynth::claddingFaces(*floor, *wall, *current, 0.0);
    QString problem;
    if (faces.faces.empty())
        problem = tr("This zone lies wholly off the wall face, so the build leaves it out.");
    else if (faces.cut)
        problem = tr("This zone reaches past the ends or the top of the wall. The build cuts it to fit.");
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    refreshing_ = false;
    return true;
}

// Runs SetCladdingCommand with one field from its box: 0 face, 1 start, 2 end, 3 bottom, 4 top, 5 depth.
void CladdingPage::edit(int field)
{
    if (refreshing_)
        return;
    const plynth::CladdingZone* current = zone();
    if (current == nullptr)
        return;
    plynth::CladdingZone values = *current;
    switch (field) {
    case 0: values.side = static_cast<plynth::WallSide>(side_->currentData().toInt()); break;
    case 1: values.start = start_->value(); break;
    case 2: values.end = end_->value(); break;
    case 3: values.bottom = bottom_->value(); break;
    case 4: values.top = top_->value(); break;
    default: values.depth = depth_->value(); break;
    }
    if (values == *current)
        return;
    const int key = field == 0 ? 0 : focusKey_;
    if (!controller_.run(std::make_unique<plynth::SetCladdingCommand>(current->id, values, key)).ok())
        refresh();
}

// Opens the material picker beside the page. A choice runs SetCladdingCommand; the first row keeps the material,
// since a zone always has one.
void CladdingPage::openPicker()
{
    LibraryHost* host = controller_.library();
    const plynth::CladdingZone* current = zone();
    if (host == nullptr || current == nullptr)
        return;
    if (host->materialCatalog() == nullptr) {
        controller_.showMessage(LibraryHost::noLibraryReason());
        return;
    }
    QWidget* top = material_->window();
    if (picker_ == nullptr) {
        picker_ = new MaterialPicker(*host, top);
        connect(picker_, &MaterialPicker::materialChosen, this, [this](const QString& id) {
            LibraryHost* library = controller_.library();
            const plynth::CladdingZone* chosenFor = zone();
            if (library == nullptr || library->materialCatalog() == nullptr || chosenFor == nullptr)
                return;
            const plynth::MaterialForUse use = plynth::materialForUse(*library->materialCatalog(), id.toStdString());
            if (!use.status.ok()) {
                controller_.showMessage(fromCore(use.status.message));
                return;
            }
            plynth::CladdingZone values = *chosenFor;
            values.material = id.toStdString();
            controller_.run(std::make_unique<plynth::SetCladdingCommand>(chosenFor->id, values));
        });
    }
    QWidget* panel = material_->parentWidget();
    const QPoint anchor(panel->mapTo(top, QPoint(0, 0)).x(), material_->mapTo(top, QPoint(0, 0)).y());
    picker_->openAt(anchor, tr("Keep this material"), fromCore(current->material));
}

// Adds the Fill row and the Corner glass switch.
OpeningFillGroup::OpeningFillGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent)
    : QObject(parent), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    const QString tip = tr("What Plynth builds in this opening when no catalog door or window is fitted. Catalog "
                           "asset keeps the Asset row below. Sliding door, Fixed window and Glass wall are built "
                           "by Plynth in a slim frame.");
    fillLabel_ = makeName(grid, tr("Fill"), tip);
    fill_ = new QComboBox(grid->parentWidget());
    t.setText(fill_, TextRole::Body);
    fill_->setStyle(t.controlStyle());
    fill_->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(fillLabel_, row, 0, Qt::AlignVCenter);
    grid->addWidget(fill_, row, 1);
    editors_.push_back(fill_);

    corner_ = new QCheckBox(tr("Corner glass"), grid->parentWidget());
    t.setText(corner_, TextRole::Body);
    corner_->setStyle(t.controlStyle());
    corner_->setEnabled(false);
    corner_->setToolTip(tr("On when this glass wall meets another glass wall at a corner with the same sill and "
                           "height: the two panes join with no corner post. It follows the plan, so move or resize "
                           "the openings to change it."));
    grid->addWidget(corner_, grid->rowCount(), 1);

    cornerWindow_ = new QCheckBox(tr("Corner window"), grid->parentWidget());
    t.setText(cornerWindow_, TextRole::Body);
    cornerWindow_->setStyle(t.controlStyle());
    cornerWindow_->setToolTip(tr("Joins this window with the window on the other wall at the corner, so the two meet "
                                 "across it. Move this window to the corner end of its wall and give the other one "
                                 "the same sill and height."));
    grid->addWidget(cornerWindow_, grid->rowCount(), 1);
    editors_.push_back(cornerWindow_);

    const QString postTip = tr("The width of the post at the corner of a corner window. Glass to glass leaves no post.");
    cornerPostLabel_ = makeName(grid, tr("Corner post"), postTip);
    cornerPost_ = new QDoubleSpinBox(grid->parentWidget());
    cornerPost_->setDecimals(3);
    cornerPost_->setRange(0.0, plynth::kMaxCornerPost);
    cornerPost_->setSingleStep(0.01);
    cornerPost_->setSuffix(tr(" m"));
    cornerPost_->setSpecialValueText(tr("Glass to glass"));
    t.setText(cornerPost_, TextRole::Mono);
    cornerPost_->setKeyboardTracking(false);
    cornerPost_->setStyle(t.controlStyle());
    cornerPost_->setToolTip(postTip);
    const int postRow = grid->rowCount();
    grid->addWidget(cornerPostLabel_, postRow, 0, Qt::AlignVCenter);
    grid->addWidget(cornerPost_, postRow, 1);
    editors_.push_back(cornerPost_);

    connect(cornerWindow_, &QCheckBox::clicked, this, [this](bool on) {
        if (refreshing_)
            return;
        const plynth::Opening* opening = selectedOpening();
        if (opening == nullptr)
            return;
        const plynth::Id id = opening->id;
        const std::optional<double> post = opening->cornerPost;
        const plynth::Floor* floor = controller_.floor();
        if (!controller_.run(std::make_unique<plynth::SetOpeningCornerCommand>(id, on, post)).ok() && floor != nullptr)
            if (const plynth::Opening* again = selectedOpening())
                refresh(*floor, *again);
    });
    connect(cornerPost_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_)
            return;
        const plynth::Opening* opening = selectedOpening();
        if (opening == nullptr || !opening->corner)
            return;
        std::optional<double> post;
        if (value > 0.0)
            post = std::max(value, plynth::kMinCornerPost);
        const plynth::Id id = opening->id;
        const plynth::Floor* floor = controller_.floor();
        if (!controller_.run(std::make_unique<plynth::SetOpeningCornerCommand>(id, true, post)).ok() && floor != nullptr)
            if (const plynth::Opening* again = selectedOpening())
                refresh(*floor, *again);
    });

    addJaliRows(grid);

    connect(fill_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_ || selection_.kind() != SelectionKind::Opening)
            return;
        const QString id = fill_->itemData(index).toString();
        std::optional<std::string> fill;
        if (!id.isEmpty())
            fill = id.toStdString();
        const plynth::Opening* opening = selectedOpening();
        if (fill == std::optional<std::string>("jali") && opening != nullptr) {
            // The jali values go with the fill, so the pattern row and the asset swap of the screen are there at once.
            controller_.run(std::make_unique<plynth::SetOpeningJaliCommand>(opening->id, opening->jali.value_or(plynth::JaliFill{})));
            return;
        }
        controller_.run(std::make_unique<plynth::SetOpeningFillCommand>(selection_.id().toStdString(), fill));
    });
}

// Adds the jali rows under the corner rows: pattern, picture, thickness and depth.
void OpeningFillGroup::addJaliRows(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    const auto spin = [&](double low, double high, double step) {
        auto* box = new QDoubleSpinBox(grid->parentWidget());
        box->setDecimals(3);
        box->setRange(low, high);
        box->setSingleStep(step);
        box->setSuffix(tr(" m"));
        t.setText(box, TextRole::Mono);
        box->setKeyboardTracking(false);
        box->setStyle(t.controlStyle());
        return box;
    };
    const QString patternTip = tr("The pattern cut through the screen. Image uses a picture of your own: white parts "
                                  "are cut out, dark and clear parts stay solid.");
    jaliPatternLabel_ = makeName(grid, tr("Pattern"), patternTip);
    jaliPattern_ = new QComboBox(grid->parentWidget());
    t.setText(jaliPattern_, TextRole::Body);
    jaliPattern_->setStyle(t.controlStyle());
    jaliPattern_->setToolTip(patternTip);
    for (const plynth::JaliPattern* pattern : plynth::allJaliPatterns())
        jaliPattern_->addItem(fromCore(pattern->name()), fromCore(pattern->id()));
    jaliPattern_->addItem(tr("Image"), fromCore(plynth::kJaliImagePattern));
    int row = grid->rowCount();
    grid->addWidget(jaliPatternLabel_, row, 0, Qt::AlignVCenter);
    grid->addWidget(jaliPattern_, row, 1);
    editors_.push_back(jaliPattern_);

    jaliImage_ = new QPushButton(tr("Choose picture..."), grid->parentWidget());
    t.setText(jaliImage_, TextRole::Body);
    jaliImage_->setStyle(t.controlStyle());
    jaliImage_->setToolTip(tr("A picture inside the project folder, used as the mask of the pattern."));
    grid->addWidget(jaliImage_, grid->rowCount(), 1);
    editors_.push_back(jaliImage_);

    const QString thicknessTip = tr("How thick the screen panel is.");
    jaliThicknessLabel_ = makeName(grid, tr("Screen thickness"), thicknessTip);
    jaliThickness_ = spin(0.005, 0.5, 0.01);
    jaliThickness_->setToolTip(thicknessTip);
    row = grid->rowCount();
    grid->addWidget(jaliThicknessLabel_, row, 0, Qt::AlignVCenter);
    grid->addWidget(jaliThickness_, row, 1);
    editors_.push_back(jaliThickness_);

    const QString depthTip = tr("How far the pattern is cut through. Less than the thickness leaves a solid back.");
    jaliDepthLabel_ = makeName(grid, tr("Cut depth"), depthTip);
    jaliDepth_ = spin(0.002, 0.5, 0.01);
    jaliDepth_->setToolTip(depthTip);
    row = grid->rowCount();
    grid->addWidget(jaliDepthLabel_, row, 0, Qt::AlignVCenter);
    grid->addWidget(jaliDepth_, row, 1);
    editors_.push_back(jaliDepth_);

    connect(jaliPattern_, &QComboBox::activated, this, [this](int index) {
        const std::string id = jaliPattern_->itemData(index).toString().toStdString();
        runJali([&](plynth::JaliFill& jali) {
            jali.pattern = id;
            if (id != plynth::kJaliImagePattern)
                jali.image.reset();
        });
    });
    connect(jaliImage_, &QPushButton::clicked, this, [this]() {
        const QDir folder(fromCore(controller_.document().folder().generic_string()));
        const QString file = QFileDialog::getOpenFileName(jaliImage_, tr("Choose the picture"), folder.absolutePath(),
                                                          tr("Pictures (*.png *.jpg *.jpeg *.bmp *.tga)"));
        if (file.isEmpty())
            return;
        const QString relative = folder.relativeFilePath(file);
        if (relative.startsWith(QStringLiteral("..")) || QDir::isAbsolutePath(relative)) {
            controller_.showMessage(tr("The picture must be inside the project folder."));
            return;
        }
        runJali([&](plynth::JaliFill& jali) {
            jali.pattern = std::string(plynth::kJaliImagePattern);
            jali.image = relative.toStdString();
        });
    });
    connect(jaliThickness_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        runJali([&](plynth::JaliFill& jali) {
            jali.thickness = value;
            jali.depth = std::min(jali.depth, value);
        });
    });
    connect(jaliDepth_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        runJali([&](plynth::JaliFill& jali) { jali.depth = std::min(value, jali.thickness); });
    });
}

// Changes the jali values of the selected opening with one command, and shows the opening again when it is refused.
void OpeningFillGroup::runJali(const std::function<void(plynth::JaliFill&)>& change)
{
    if (refreshing_)
        return;
    const plynth::Opening* opening = selectedOpening();
    if (opening == nullptr)
        return;
    const plynth::Id id = opening->id;
    plynth::JaliFill values = opening->jali.value_or(plynth::JaliFill{});
    change(values);
    const plynth::Floor* floor = controller_.floor();
    if (!controller_.run(std::make_unique<plynth::SetOpeningJaliCommand>(id, values)).ok() && floor != nullptr)
        if (const plynth::Opening* again = selectedOpening())
            refresh(*floor, *again);
}

// The opening the selection names on the shown floor, or null.
const plynth::Opening* OpeningFillGroup::selectedOpening() const
{
    if (selection_.kind() != SelectionKind::Opening)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor != nullptr ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
}

// Lists the fills that fit the opening's type, marks its own, and shows its corner glass.
void OpeningFillGroup::refresh(const plynth::Floor& floor, const plynth::Opening& opening)
{
    refreshing_ = true;
    fill_->clear();
    fill_->addItem(tr("Catalog asset"), QString());
    bool listed = !opening.fill.has_value();
    int fitting = 0;
    for (const plynth::OpeningFill* entry : plynth::allOpeningFills()) {
        if (!entry->fits(opening.type))
            continue;
        ++fitting;
        const QString id = fromCore(entry->id());
        fill_->addItem(fromCore(entry->name()), id);
        listed = listed || (opening.fill.has_value() && *opening.fill == entry->id());
    }
    // A fill that is not registered or does not fit stays listed, so the opening keeps showing what it holds.
    if (!listed)
        fill_->addItem(tr("%1 (not available)").arg(fromCore(*opening.fill)), fromCore(*opening.fill));
    fill_->setCurrentIndex(std::max(0, fill_->findData(opening.fill ? fromCore(*opening.fill) : QString())));
    const bool shown = fitting > 0 || opening.fill.has_value();
    fill_->setVisible(shown);
    fillLabel_->setVisible(shown);

    const std::optional<std::string> built = plynth::openingFill(opening);
    const plynth::OpeningFill* entry = built ? plynth::findOpeningFill(*built) : nullptr;
    const bool canCorner = entry != nullptr && entry->cornerGlass();
    std::optional<plynth::OpeningCorner> corner = plynth::openingCorner(floor, opening, plynth::HingeEnd::Start);
    if (!corner)
        corner = plynth::openingCorner(floor, opening, plynth::HingeEnd::End);
    corner_->setVisible(canCorner);
    corner_->setChecked(corner.has_value());
    corner_->setText(corner ? tr("Corner glass with %1").arg(fromCore(corner->opening)) : tr("Corner glass"));

    const bool plainWindow = opening.type == plynth::OpeningType::Window && opening.shape == "rectangle";
    cornerWindow_->setVisible(plainWindow);
    cornerWindow_->setChecked(opening.corner);
    cornerPostLabel_->setVisible(plainWindow && opening.corner);
    cornerPost_->setVisible(plainWindow && opening.corner);
    const double post = opening.cornerPost.value_or(0.0);
    if (std::abs(cornerPost_->value() - post) > 1e-9)
        cornerPost_->setValue(post);

    const bool jaliOn = opening.fill == std::optional<std::string>("jali");
    const plynth::JaliFill jali = opening.jali.value_or(plynth::JaliFill{});
    for (QWidget* w : {static_cast<QWidget*>(jaliPatternLabel_), static_cast<QWidget*>(jaliPattern_),
                       static_cast<QWidget*>(jaliThicknessLabel_), static_cast<QWidget*>(jaliThickness_),
                       static_cast<QWidget*>(jaliDepthLabel_), static_cast<QWidget*>(jaliDepth_)})
        w->setVisible(jaliOn);
    jaliImage_->setVisible(jaliOn && jali.pattern == plynth::kJaliImagePattern);
    jaliImage_->setText(jali.image ? fromCore(*jali.image) : tr("Choose picture..."));
    jaliPattern_->setCurrentIndex(std::max(0, jaliPattern_->findData(fromCore(jali.pattern))));
    jaliThickness_->setValue(jali.thickness);
    jaliDepth_->setMaximum(jali.thickness);
    jaliDepth_->setValue(jali.depth);
    refreshing_ = false;
}

}
