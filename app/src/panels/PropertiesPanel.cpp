#include "PropertiesPanel.h"

#include "canvas/OverlayBuilder.h"
#include "canvas/PlanCanvas.h"
#include "catalog/LibraryHost.h"
#include "detection/DetectionSession.h"
#include "furniture/AssetPreview.h"
#include "furniture/FurniturePicker.h"
#include "materials/MaterialPicker.h"
#include "materials/MaterialRow.h"
#include "panels/CanopyGroup.h"
#include "panels/SymbolGroup.h"
#include "panels/FacadeGroups.h"
#include "panels/FinishGroups.h"
#include "panels/OpeningAssetPicker.h"
#include "canvas/OverlayBuilder.h"
#include "tools/LightStripTool.h"
#include "panels/ItemLookGroup.h"
#include "panels/LightingGroup.h"
#include "panels/LightLookGroup.h"
#include "panels/LightPlanGroup.h"
#include "panels/LookGroup.h"
#include "panels/RailingGroup.h"
#include "panels/MultiSelectionGroup.h"
#include "panels/OpeningFitGroup.h"
#include "panels/FurnishGroup.h"
#include "panels/FlatsGroup.h"
#include "panels/AwningGroup.h"
#include "panels/BayWindowGroup.h"
#include "panels/PergolaGroup.h"
#include "panels/ShellGroup.h"
#include "panels/SlatScreenGroup.h"
#include "panels/ColumnGroup.h"
#include "panels/SurfaceUvGroup.h"
#include "panels/FacadeTrimGroup.h"
#include "panels/StairCoreGroup.h"
#include "panels/BelowGroundGroup.h"
#include "panels/RuinGroup.h"
#include "panels/StairAssetGroup.h"
#include "panels/PartAssetGroup.h"
#include "panels/SiteGroup.h"
#include "panels/CurtainWallGroup.h"
#include "panels/DecalGroup.h"
#include "panels/FloorVoidGroup.h"
#include "panels/RoofShapeGroup.h"
#include "panels/WallFinishGroup.h"
#include "panels/InteriorGroup.h"
#include "panels/InteriorStyleGroup.h"
#include "document/Selection.h"
#include "inspector/Sections.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PaneFit.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "tools/StairTool.h"
#include "tools/ToolController.h"
#include "widgets/EmptyState.h"

#include <plynth/core/DisplayNames.h>
#include <plynth/core/PlanObjects.h>
#include <plynth/core/PlanView.h>
#include <plynth/core/Decks.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildProblem.h>
#include <plynth/core/Document.h>
#include <plynth/core/Dormers.h>
#include <plynth/core/Facade.h>
#include <plynth/core/Generators.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Items.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/LightStrips.h>
#include <plynth/core/ArchDetails.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/Openings.h>
#include <plynth/core/catalog/ItemAssets.h>
#include <plynth/core/catalog/CatalogChecks.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/commands/DeckCommands.h>
#include <plynth/core/commands/DormerCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/FinishCommands.h>
#include <plynth/core/commands/GeneratorCommands.h>
#include <plynth/core/Railings.h>
#include <plynth/core/commands/ShapeCommands.h>
#include <plynth/core/commands/GroundCommands.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/Items.h>
#include <plynth/core/commands/LightCommands.h>
#include <plynth/core/commands/LightStripCommands.h>
#include <plynth/core/commands/MaterialCommands.h>
#include <plynth/core/commands/ShapeCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/PointCommands.h>
#include <plynth/core/commands/RoofCommands.h>
#include <plynth/core/commands/CanopyCommands.h>
#include <plynth/core/commands/RoofEaveCommands.h>
#include <plynth/core/commands/RoomCommands.h>
#include <plynth/core/commands/StackCommands.h>
#include <plynth/core/commands/StairCommands.h>
#include <plynth/core/commands/SettingsCommands.h>
#include <plynth/core/Columns.h>
#include <plynth/core/commands/WallCommands.h>
#include <plynth/core/detection/Detector.h>

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QApplication>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace plynth::app {

namespace {

// Hides a label row whose value the inspector header already shows, such as the id of the selected part. The
// value keeps its text, so nothing that reads it changes.
void hideHeaderRow(QGridLayout* grid, QWidget* value)
{
    const int index = grid->indexOf(value);
    if (index < 0)
        return;
    int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
    grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
    if (QLayoutItem* name = grid->itemAtPosition(row, 0); name != nullptr && name->widget() != nullptr)
        name->widget()->hide();
    value->hide();
}

// An asset's name for the inspector: the library's name, or words made from its id. Never the bare id.
QString assetNiceName(const plynth::AssetCatalog* catalog, const std::string& id)
{
    std::string name = plynth::assetDisplayName(catalog, id);
    if (name == id)
        name = plynth::wordsFromId(id);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

// A point as its place on the plan in metres.
QString pointText(const plynth::Floor& floor, const plynth::Id& id)
{
    if (const plynth::Point* point = plynth::findPoint(floor, id))
        return QObject::tr("%1, %2 m").arg(point->x, 0, 'f', 2).arg(point->y, 0, 'f', 2);
    return QObject::tr("A point");
}

// A wall as its length in metres.
QString wallText(const plynth::Floor& floor, const plynth::Id& id)
{
    for (const plynth::Wall& wall : floor.walls)
        if (wall.id == id)
            return QObject::tr("%1 m long").arg(plynth::wallLength(floor, wall), 0, 'f', 2);
    return QObject::tr("A wall");
}

// The roof settings the plain roof rows give, with the covering, eave lift and rafters of the settings shown kept,
// since the roof shape group edits those.
plynth::RoofSettings keepRoofShape(plynth::RoofSettings values, const plynth::RoofSettings& shown)
{
    values.eaveLift = shown.eaveLift;
    values.eaveCurve = shown.eaveCurve;
    values.covering = shown.covering;
    values.rafters = shown.rafters;
    return values;
}

// A stack that is as big as the page it shows, not as the biggest page, so a short page leaves nothing to scroll.
class CurrentPageStack : public QStackedWidget {
public:
    using QStackedWidget::QStackedWidget;

    QSize sizeHint() const override
    {
        const QWidget* page = currentWidget();
        return page != nullptr ? page->sizeHint() : QStackedWidget::sizeHint();
    }
    QSize minimumSizeHint() const override
    {
        const QWidget* page = currentWidget();
        return page != nullptr ? page->minimumSizeHint() : QStackedWidget::minimumSizeHint();
    }
    bool hasHeightForWidth() const override
    {
        const QWidget* page = currentWidget();
        return page != nullptr && page->hasHeightForWidth();
    }
    int heightForWidth(int width) const override
    {
        const QWidget* page = currentWidget();
        return page != nullptr ? page->heightForWidth(width) : -1;
    }
};

constexpr int kNothingPage = 0;
constexpr int kPointPage = 1;
constexpr int kWallPage = 2;
constexpr int kRoomPage = 3;
constexpr int kDetectPage = 4;
constexpr int kOpeningPage = 5;
constexpr int kOpeningToolPage = 6;
constexpr int kItemPage = 7;
constexpr int kStairPage = 8;
constexpr int kRoofPage = 9;
constexpr int kLightPage = 10;
constexpr int kCanopyPage = 11;
constexpr int kLightStripPage = 12;
constexpr int kDeckPage = 13;
constexpr int kRailingPage = 14;
constexpr int kDormerPage = 15;
constexpr int kSitePage = 16;
constexpr int kCladdingPage = 17;
constexpr int kSlatScreenPage = 18;
constexpr int kColumnPage = 19;
constexpr int kAwningPage = 20;
constexpr int kBandPage = 21;
constexpr int kPergolaPage = 22;
constexpr int kBayWindowPage = 23;
constexpr int kFloorVoidPage = 24;
constexpr int kFixtureSetPage = 25;
constexpr int kShellPage = 26;

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// Builds the title, the pages for each kind of selection, the project and floor pages and the Delete button.
PropertiesPanel::PropertiesPanel(plynth::Document& document, Selection& selection, ToolController& controller,
                                 QWidget* parent)
    : QWidget(parent), document_(document), selection_(selection), controller_(controller)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(t.panelPadding(), t.gap(), t.panelPadding(), t.gap());
    column->setSpacing(t.gap());

    header_ = new QWidget(this);
    auto* headRow = new QHBoxLayout(header_);
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->setSpacing(t.gapTight());
    title_ = new ElideLabel(header_);
    t.setText(title_, TextRole::Heading);
    headRow->addWidget(title_, 0, Qt::AlignBaseline);
    titleId_ = new ElideLabel(header_);
    t.setText(titleId_, TextRole::Label);
    Theme::setRole(titleId_, Role::Hint);
    titleId_->setToolTip(tr("The name of what is selected. Hover the heading for its id."));
    headRow->addWidget(titleId_, 1, Qt::AlignBaseline);
    column->addWidget(header_);

    pages_ = new CurrentPageStack(this);
    buildNothingPage();
    buildPointPage();
    buildWallPage();
    buildRoomPage();
    buildDetectPage();
    buildOpeningPage();
    buildOpeningToolPage();
    buildItemPage();
    buildStairPage();
    buildRoofPage();
    buildLightPage();
    buildCanopyPage();
    buildLightStripPage();
    buildDeckPage();
    buildRailingPage();
    buildDormerPage();
    buildSitePage();
    buildCladdingPage();
    buildSlatScreenPage();
    buildColumnPage();
    buildAwningPage();
    buildBandPage();
    buildPergolaPage();
    buildBayWindowPage();
    buildFloorVoidPage();
    buildFixtureSetPage();
    buildShellPage();
    // Built last so the pages above keep their numbers.
    buildFloorPage();
    buildEmptyPage();
    buildMultiPage();
    buildWallToolPage();
    buildFurnitureToolPage();
    // Only the shown page scrolls. The Delete button stays below it, always in view. The page shows the
    // inspector's own fill through it.
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // The pages take the inspector's width. Otherwise the widest page sets the width of every page and the
    // fields run past the edge of a narrow inspector.
    pages_->setSizePolicy(QSizePolicy::Ignored, pages_->sizePolicy().verticalPolicy());
    scroll_->setWidget(pages_);
    scroll_->setAutoFillBackground(false);
    scroll_->viewport()->setAutoFillBackground(false);
    pages_->setAutoFillBackground(false);
    column->addWidget(scroll_, 1);

    deleteRow_ = new QWidget(this);
    auto* deleteLayout = new QHBoxLayout(deleteRow_);
    deleteLayout->setContentsMargins(0, 0, 0, 0);
    deleteButton_ = new QPushButton(tr("Delete"), deleteRow_);
    Theme::setRole(deleteButton_, Role::Danger);
    deleteButton_->setToolTip(tr("Delete the selected item and what depends on it (Delete). Undo brings it back."));
    connect(deleteButton_, &QPushButton::clicked, this, &PropertiesPanel::deleteRequested);
    deleteLayout->addWidget(deleteButton_);
    deleteLayout->addStretch(1);
    column->addWidget(deleteRow_);
    editors_.push_back(deleteButton_);

    focusKey_ = controller_.nextMergeKey();
    for (QWidget* editor : editors_)
        if (qobject_cast<QComboBox*>(editor) != nullptr)
            editor->installEventFilter(this);
    // The wheel scrolls the page unless the box has focus, so passing over a box never edits the plan.
    for (QWidget* box : findChildren<QWidget*>())
        if (qobject_cast<QAbstractSpinBox*>(box) != nullptr || qobject_cast<QComboBox*>(box) != nullptr ||
            qobject_cast<QSlider*>(box) != nullptr) {
            box->setFocusPolicy(Qt::StrongFocus);
            box->installEventFilter(this);
        }
    connect(&selection_, &Selection::changed, this, &PropertiesPanel::refresh);
    connect(&controller_, &ToolController::activeChanged, this, &PropertiesPanel::refresh);
    connect(&controller_.detection(), &DetectionSession::changed, this, &PropertiesPanel::refresh);
    connect(&controller_, &ToolController::openingSettingsChanged, this, &PropertiesPanel::refresh);
    connect(&controller_, &ToolController::furnitureMountChanged, this, &PropertiesPanel::refresh);
    if (controller_.library() != nullptr) {
        connect(controller_.library(), &LibraryHost::materialsChanged, this, &PropertiesPanel::refresh);
        connect(controller_.library(), &LibraryHost::libraryChanged, this, &PropertiesPanel::refresh);
        connect(controller_.library(), &LibraryHost::generatorsChanged, this, &PropertiesPanel::refresh);
    }
    refresh();
}

// A page on the inspector's label grid: a muted label in the label column, the value on the right.
QWidget* PropertiesPanel::makePage(QGridLayout** grid)
{
    const Theme& t = Theme::instance();
    auto* page = new QWidget(pages_);
    *grid = new QGridLayout(page);
    (*grid)->setContentsMargins(0, 0, 0, 0);
    (*grid)->setHorizontalSpacing(t.gap());
    (*grid)->setVerticalSpacing(t.rowHeight() - t.controlHeight());
    (*grid)->setColumnMinimumWidth(0, t.labelColumn());
    (*grid)->setColumnStretch(1, 1);
    (*grid)->setAlignment(Qt::AlignTop);
    pages_->addWidget(page);
    return page;
}

// Adds a row with a text value, in JetBrains Mono unless mono is false. With elide, a long value such as a file
// name is cut in the middle instead of wrapped.
QLabel* PropertiesPanel::addLabelRow(QGridLayout* grid, const QString& label, bool mono, bool elide)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    QLabel* value = elide ? new ElideLabel(grid->parentWidget()) : new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    t.setText(value, mono ? TextRole::Mono : TextRole::Body);
    value->setTextInteractionFlags(Qt::NoTextInteraction);
    value->setWordWrap(!elide);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignTop);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// Adds a row with a metre spin box in JetBrains Mono.
QDoubleSpinBox* PropertiesPanel::addSpinRow(QGridLayout* grid, const QString& label, double min, double max,
                                            double step, const QString& tip, QLabel** labelOut)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(tr(" m"));
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(Theme::instance().controlStyle());
    spin->setToolTip(tip);
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(spin, row, 1);
    editors_.push_back(spin);
    if (labelOut != nullptr)
        *labelOut = name;
    return spin;
}

// Adds a spin row whose edits merge into one undo step for each visit to the box.
QDoubleSpinBox* PropertiesPanel::addKeyedSpinRow(QGridLayout* grid, const QString& label, double min, double max,
                                                 double step, const QString& tip)
{
    QDoubleSpinBox* spin = addSpinRow(grid, label, min, max, step, tip);
    spin->installEventFilter(this);
    if (auto* edit = spin->findChild<QLineEdit*>())
        edit->installEventFilter(this);
    keyedSpins_.push_back(spin);
    return spin;
}

// Adds a muted one line note that spans the page. Hidden until it has text.
QLabel* PropertiesPanel::addNote(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    auto* note = new QLabel(grid->parentWidget());
    note->setTextFormat(Qt::PlainText);
    t.setText(note, TextRole::Small);
    note->setWordWrap(true);
    t.setRole(note, Role::Hint);
    note->setVisible(false);
    grid->addWidget(note, grid->rowCount(), 0, 1, 2);
    return note;
}

// The Project page: scale, grid, sun, look, the building's groups, the roof default and the
// default materials.
void PropertiesPanel::buildNothingPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    grid = addSection(grid, tr("General"));
    scaleValue_ = addLabelRow(grid, tr("Scale"));
    scaleValue_->setToolTip(tr("Pixels of the plan image per metre. Set it with the Scale tool (S)."));
    scaleHint_ = new QLabel(grid->parentWidget());
    grid->addWidget(scaleHint_, grid->rowCount(), 1);
    Theme::instance().setText(scaleHint_, TextRole::Small);

    gridSpin_ = addSpinRow(grid, tr("Grid size"), 0.01, 100.0, 0.05,
                           tr("Distance between grid lines. Walls snap to the grid."));
    connect(gridSpin_, &QDoubleSpinBox::valueChanged, this, [this]() { gridEdited_ = !refreshing_ || gridEdited_; });
    connect(gridSpin_, &QDoubleSpinBox::editingFinished, this, [this]() {
        if (refreshing_ || !gridEdited_)
            return;
        gridEdited_ = false;
        controller_.run(std::make_unique<plynth::SetGridSizeCommand>(gridSpin_->value()));
    });

    wallCentreSpin_ = addKeyedSpinRow(grid, tr("Wall item centre"), 0.05, 100.0, 0.05,
                                      tr("Height of the middle of a newly mounted wall item, such as a TV. It is saved with the project."));
    connect(wallCentreSpin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_)
            return;
        plynth::DefaultSizes sizes = document_.project().settings.defaults;
        sizes.wallItemCentre = value;
        if (!controller_.run(std::make_unique<plynth::SetDefaultSizesCommand>(sizes)).ok())
            refresh();
    });

    lightingGroup_ = new LightingGroup(document_, controller_, grid, this);
    for (QWidget* editor : lightingGroup_->editors())
        editors_.push_back(editor);

    buildingLightPlan_ = new LightPlanGroup(controller_, selection_, grid, LightPlanGroup::Target::Building, this);
    for (QWidget* editor : buildingLightPlan_->editors())
        editors_.push_back(editor);

    lookGroup_ = new LookGroup(document_, controller_, grid, this);
    for (QWidget* editor : lookGroup_->editors())
        editors_.push_back(editor);

    // The Flats group itself goes on the Floor page; the room and door pages add their rows to it.
    flatsGroup_ = new FlatsGroup(document_, controller_, this);

    foundationGroup_ = new FoundationGroup(document_, controller_, grid, materialHooks(), this);
    for (QWidget* editor : foundationGroup_->editors())
        editors_.push_back(editor);

    stairCoreGroup_ = new StairCoreGroup(document_, controller_, grid, this);
    for (QWidget* editor : stairCoreGroup_->editors())
        editors_.push_back(editor);

    ruinGroup_ = new RuinGroup(document_, controller_, grid, this);
    for (QWidget* editor : ruinGroup_->editors())
        editors_.push_back(editor);

    buildingInteriorStyle_ = new InteriorStyleGroup(controller_, selection_, grid, InteriorStyleGroup::Target::Building, this);
    for (QWidget* editor : buildingInteriorStyle_->editors())
        editors_.push_back(editor);

    grid = addSection(grid, tr("Roof default"), true);
    buildRoofEditor(grid, roofDefault_, false);
    unusedRoofBox_ = new QWidget(grid->parentWidget());
    auto* unusedLayout = new QVBoxLayout(unusedRoofBox_);
    unusedLayout->setContentsMargins(0, 0, 0, 0);
    unusedLayout->setSpacing(Theme::instance().unit() * 2);
    grid->addWidget(unusedRoofBox_, grid->rowCount(), 0, 1, 2);
    roofShapeDefault_ = new RoofShapeGroup(
        grid, [this]() { return std::optional<plynth::RoofSettings>(document_.plan().roof); },
        [this](const std::function<void(plynth::RoofSettings&)>& change) {
            plynth::RoofSettings settings = document_.plan().roof;
            change(settings);
            if (settings == document_.plan().roof)
                return true;
            return controller_.run(std::make_unique<plynth::SetRoofDefaultCommand>(settings)).ok();
        },
        materialHooks(), this);
    for (QWidget* editor : roofShapeDefault_->editors())
        editors_.push_back(editor);
    defaultRafterAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                              []() { return plynth::Id(plynth::kRoofDefaultPartId); }, this);

    trimGroup_ = new TrimGroup(document_, controller_, grid, this);
    detailsGroup_ = new DetailsGroup(document_, controller_, grid, this);
    detailAssets_ = new PartAssetGroup(document_, controller_, detailsGroup_->grid(), materialHooks(),
                                       []() { return plynth::Id(plynth::kDetailsPartId); }, this);
    variationGroup_ = new VariationGroup(document_, controller_, grid, this);
    for (QWidget* editor : variationGroup_->editors())
        editors_.push_back(editor);

    grid = addSection(grid, tr("Default materials"), true);
    struct DefaultRow {
        plynth::Surface surface;
        const char* label;
        const char* tip;
    };
    const DefaultRow defaults[] = {
        {plynth::Surface::WallInside, "Walls inside", "The material of wall faces that look into a room, when neither the wall nor the room names one"},
        {plynth::Surface::WallOutside, "Walls outside", "The material of wall faces that look into no room, when the wall names none"},
        {plynth::Surface::WallTop, "Wall tops", "The material of the tops and bottoms of walls"},
        {plynth::Surface::Floor, "Floors", "The material of floors, when the room names none"},
        {plynth::Surface::Ceiling, "Ceilings", "The material of ceilings, when the room names none"},
        {plynth::Surface::Door, "Doors", "The material of door leaves"},
        {plynth::Surface::Frame, "Frames", "The material of door and window frames"},
        {plynth::Surface::Glass, "Glass", "The material of window panes"},
        {plynth::Surface::Handle, "Handles", "The material of door handles"},
        {plynth::Surface::Roof, "Roofs", "The material of the covering of pitched roofs, when the roof section names none"},
        {plynth::Surface::FlatRoof, "Flat roofs", "The material of the covering of flat roofs, when the roof section names none"},
        {plynth::Surface::Stair, "Stairs", "The material of steps and landings, when the stair names none"},
        {plynth::Surface::Trim, "Trim", "The material of skirting boards, cornices, door casings and window sills"},
        {plynth::Surface::Railing, "Railings", "The material of stair railings and the guards round stair holes"},
        {plynth::Surface::Deck, "Decks", "The material of deck, porch and terrace floors and their skirts, when the deck names none"},
        {plynth::Surface::Foundation, "Foundation", "The material of the foundation band round the outer walls"},
        {plynth::Surface::Ground, "Ground", "The material of the ground plane and of lawns"},
        {plynth::Surface::Paving, "Paving", "The material of paths, driveways and paving"},
        {plynth::Surface::Fence, "Fences", "The material of fences and gates"},
        {plynth::Surface::BoundaryWall, "Boundary walls", "The material of site boundary walls and their copings"},
    };
    for (const DefaultRow& row : defaults) {
        plynth::MaterialTarget target;
        target.kind = plynth::MaterialTarget::Kind::Default;
        target.surface = row.surface;
        const std::string_view surface = plynth::surfaceName(row.surface);
        addMaterialRow(grid, tr(row.label), tr(row.tip),
                       target);
    }
}

// The Floor page: the shown floor's flats and light wells after the rows of its own section.
void PropertiesPanel::buildFloorPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    floorPage_ = pages_->count() - 1;
    buildFloorSection(grid);

    const std::size_t before = flatsGroup_->editors().size();
    flatsGroup_->buildFloorSection(grid);
    for (std::size_t i = before; i < flatsGroup_->editors().size(); ++i)
        editors_.push_back(flatsGroup_->editors()[i]);

    belowGroundGroup_ = new BelowGroundGroup(document_, controller_, grid, this);
    for (QWidget* editor : belowGroundGroup_->editors())
        editors_.push_back(editor);
    lightWellAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                          [this]() { return belowGroundGroup_->currentWellId(); }, this);
    connect(belowGroundGroup_, &BelowGroundGroup::picked, lightWellAssets_, &PartAssetGroup::refresh);
}

// The page of the Selection view when nothing is selected: what goes here and a way to the project settings.
void PropertiesPanel::buildEmptyPage()
{
    auto* empty = new EmptyState("select", tr("Select something on the plan to see and change it here."), pages_);
    QPushButton* project = empty->setAction(tr("Project settings"));
    project->setToolTip(tr("Show the settings of the whole project"));
    connect(project, &QPushButton::clicked, this, [this]() { setView(View::Project); });
    pages_->addWidget(empty);
    emptyPage_ = pages_->count() - 1;
}

// The page of the Selection view while several objects are selected: the count, the shared values and Delete.
void PropertiesPanel::buildMultiPage()
{
    multi_ = new MultiSelectionGroup(controller_, selection_, pages_);
    connect(multi_, &MultiSelectionGroup::deleteRequested, this, &PropertiesPanel::deleteRequested);
    for (QWidget* editor : multi_->editors())
        editors_.push_back(editor);
    pages_->addWidget(multi_);
    multiPage_ = pages_->count() - 1;
}

// The page of the Selection view while the Furniture tool is in use and nothing is selected: what a click places.
void PropertiesPanel::buildFurnitureToolPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    QWidget* page = makePage(&grid);
    furnitureToolPage_ = pages_->count() - 1;
    furnitureMode_ = addComboRow(grid, tr("Place on"), tr("Where a click puts the item you pick"));
    furnitureMode_->addItem(tr("Floor"), static_cast<int>(plynth::ItemMountKind::None));
    furnitureMode_->addItem(tr("Wall"), static_cast<int>(plynth::ItemMountKind::Wall));
    furnitureMode_->addItem(tr("Ceiling"), static_cast<int>(plynth::ItemMountKind::Ceiling));
    auto* note = new QLabel(tr("Floor: stands where you click. Wall: hangs flat on the wall face nearest the click. "
                               "Ceiling: hangs from the ceiling of the room under the click. Alt picks the wall for one "
                               "click, Alt and Shift the ceiling."),
                            page);
    t.setText(note, TextRole::Small);
    note->setWordWrap(true);
    t.setRole(note, Role::Hint);
    grid->addWidget(note, grid->rowCount(), 0, 1, 2);
    connect(furnitureMode_, &QComboBox::activated, this, [this](int index) {
        if (!refreshing_)
            controller_.setFurnitureMount(static_cast<plynth::ItemMountKind>(furnitureMode_->itemData(index).toInt()));
    });
}

// The page of the Selection view while the Wall tool is in use and nothing is selected: the thickness of new walls.
void PropertiesPanel::buildWallToolPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    wallToolPage_ = pages_->count() - 1;
    newWallSpin_ = addSpinRow(grid, tr("Thickness"), 0.01, 10.0, 0.01, tr("Thickness of the walls the Wall tool draws"),
                              &newWallLabel_);
    newWallSpin_->setValue(controller_.newWallThickness());
    connect(newWallSpin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (!refreshing_)
            controller_.setNewWallThickness(value);
    });
}

// The rows of the shown floor: name, level, ceiling, slab, plan image, where the image sits and the counts.
void PropertiesPanel::buildFloorSection(QGridLayout* grid)
{
    const Theme& t = Theme::instance();

    auto* nameLabel = new QLabel(tr("Name"), grid->parentWidget());
    t.setText(nameLabel, TextRole::Label);
    t.setRole(nameLabel, Role::Hint);
    floorName_ = new QLineEdit(grid->parentWidget());
    t.setText(floorName_, TextRole::Body);
    floorName_->setStyle(t.controlStyle());
    floorName_->setToolTip(tr("The name of this floor, shown on its tab"));
    nameLabel->setToolTip(floorName_->toolTip());
    const int nameRow = grid->rowCount();
    grid->addWidget(nameLabel, nameRow, 0, Qt::AlignVCenter);
    grid->addWidget(floorName_, nameRow, 1);
    editors_.push_back(floorName_);
    connect(floorName_, &QLineEdit::editingFinished, this, [this]() {
        const plynth::Floor* floor = controller_.floor();
        if (refreshing_ || floor == nullptr)
            return;
        const std::string name = floorName_->text().trimmed().toStdString();
        if (name == floor->name)
            return;
        if (name.empty() || !controller_.run(std::make_unique<plynth::SetFloorNameCommand>(floor->id, name)).ok())
            refresh();
    });

    floorLevel_ = addLabelRow(grid, tr("Level"));
    floorLevel_->setToolTip(tr("Height of this floor's level above the ground floor's level. Below zero, the floor is below ground"));
    groundFloor_ = new QCheckBox(tr("Ground floor"), grid->parentWidget());
    t.setText(groundFloor_, TextRole::Body);
    groundFloor_->setStyle(t.controlStyle());
    groundFloor_->setToolTip(tr("When on, this floor is at ground level and the floors under it are below ground. Turn it off to put the lowest floor at ground level again"));
    grid->addWidget(groundFloor_, grid->rowCount(), 1);
    connect(groundFloor_, &QCheckBox::clicked, this, [this](bool on) {
        const plynth::Floor* floor = controller_.floor();
        if (refreshing_ || floor == nullptr)
            return;
        const std::optional<plynth::Id> ground = on ? std::optional<plynth::Id>(floor->id) : std::nullopt;
        if (!controller_.run(std::make_unique<plynth::SetGroundFloorCommand>(ground)).ok())
            refresh();
    });
    floorProblems_ = addLabelRow(grid, tr("Check"), false);
    t.setTone(floorProblems_, Tone::Warning);
    floorProblems_->setToolTip(tr("What the build will warn about on this floor"));
    floorProblemRows_ = {floorProblems_, grid->itemAtPosition(grid->rowCount() - 1, 0)->widget()};

    ceilingSpin_ = addKeyedSpinRow(grid, tr("Ceiling height"), 0.5, 100.0, 0.05,
                                   tr("Height of the ceiling of this floor. Walls without their own height use it."));
    connect(ceilingSpin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        const plynth::Floor* floor = controller_.floor();
        if (refreshing_ || floor == nullptr)
            return;
        if (!controller_.run(std::make_unique<plynth::SetCeilingHeightCommand>(floor->id, value, focusKey_)).ok())
            refresh();
    });

    slabSpin_ = addKeyedSpinRow(grid, tr("Slab thickness"), plynth::kMinSlabThickness, plynth::kMaxSlabThickness, 0.01,
                                tr("Thickness of the slab between this floor and the next one up, or under the roof. It adds to the height between the two floor levels."));
    connect(slabSpin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        const plynth::Floor* floor = controller_.floor();
        if (refreshing_ || floor == nullptr)
            return;
        if (!controller_.run(std::make_unique<plynth::SetSlabThicknessCommand>(floor->id, value, focusKey_)).ok())
            refresh();
    });

    stepsAtDoors_ = new QCheckBox(tr("Steps at doors"), grid->parentWidget());
    t.setText(stepsAtDoors_, TextRole::Body);
    stepsAtDoors_->setToolTip(tr("Build steps at a door between two rooms that stand at different levels. Off leaves the drop."));
    grid->addWidget(stepsAtDoors_, grid->rowCount(), 1);
    editors_.push_back(stepsAtDoors_);
    connect(stepsAtDoors_, &QCheckBox::clicked, this, [this](bool on) {
        const plynth::Floor* floor = controller_.floor();
        if (refreshing_ || floor == nullptr)
            return;
        if (!controller_.run(std::make_unique<plynth::SetFloorStepsAtDoorsCommand>(floor->id, on)).ok())
            refresh();
    });

    grid = addSection(grid, tr("Plan image"));
    floorImage_ = addLabelRow(grid, tr("File"), true, true);
    floorImage_->setToolTip(tr("The plan image of this floor"));
    auto* choose = new QPushButton(tr("Choose image..."), grid->parentWidget());
    choose->setToolTip(tr("Pick another plan image for this floor (Ctrl+Shift+O)"));
    grid->addWidget(choose, grid->rowCount(), 1);
    editors_.push_back(choose);
    connect(choose, &QPushButton::clicked, this, &PropertiesPanel::planImageRequested);

    const QString offsetTip = tr("Where the plan image of this floor sits on the plan. Line it up with the floor below, by hand here or with View > Align plan image");
    offsetX_ = addKeyedSpinRow(grid, tr("Image offset X"), -100000.0, 100000.0, 0.01, offsetTip);
    offsetY_ = addKeyedSpinRow(grid, tr("Image offset Y"), -100000.0, 100000.0, 0.01, offsetTip);
    moveMarks_ = new QCheckBox(tr("Move marks with the image"), grid->parentWidget());
    t.setText(moveMarks_, TextRole::Body);
    moveMarks_->setStyle(t.controlStyle());
    moveMarks_->setChecked(true);
    moveMarks_->setToolTip(tr("When on, the walls, rooms, openings, items and stairs of this floor move with the image. When off, only the image moves."));
    grid->addWidget(moveMarks_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(moveMarks_);
    connect(offsetX_, &QDoubleSpinBox::valueChanged, this, [this]() { editImageOffset(true); });
    connect(offsetY_, &QDoubleSpinBox::valueChanged, this, [this]() { editImageOffset(false); });

    grid = addSection(grid, tr("Counts"), true);
    pointCount_ = addLabelRow(grid, tr("Points"));
    wallCount_ = addLabelRow(grid, tr("Walls"));
    roomCount_ = addLabelRow(grid, tr("Rooms"));
}

// Moves the image of the shown floor to the offset in the two boxes.
void PropertiesPanel::editImageOffset(bool xChanged)
{
    Q_UNUSED(xChanged);
    const plynth::Floor* floor = controller_.floor();
    if (refreshing_ || floor == nullptr)
        return;
    const plynth::ImageOffset offset{offsetX_->value(), offsetY_->value()};
    if (!controller_.run(std::make_unique<plynth::SetFloorImageOffsetCommand>(floor->id, offset, moveMarks_->isChecked(),
                                                                              focusKey_)).ok())
        refresh();
}

// The page for a selected stair: type, width, turn, the numbers worked out for it, its problems and its material.
void PropertiesPanel::buildStairPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    makePage(&grid);
    stairId_ = addLabelRow(grid, tr("Stair"));
    hideHeaderRow(grid, stairId_);
    stairFloors_ = addLabelRow(grid, tr("Goes"));
    stairFloors_->setToolTip(tr("The floor the stair starts on and the floor it reaches"));
    stairAssetGroup_ = new StairAssetGroup(document_, controller_, selection_, grid, materialHooks(), this);
    stairOutside_ = new QCheckBox(tr("Outside steps"), grid->parentWidget());
    t.setText(stairOutside_, TextRole::Body);
    stairOutside_->setStyle(t.controlStyle());
    stairOutside_->setToolTip(tr("Steps from the ground up to a deck, porch or door sill. They climb the height below "
                                 "instead of to the floor above, need no floor above and cut no hole."));
    grid->addWidget(stairOutside_, grid->rowCount(), 1);
    editors_.push_back(stairOutside_);
    stairStepRise_ = addSpinRow(grid, tr("Height"), 0.1, 6.0, 0.05,
                                tr("How high the outside steps climb from the floor's level. Match the top of the deck "
                                   "or the sill of the door they lead to."),
                                &stairStepRiseLabel_);
    stairType_ = addComboRow(grid, tr("Type"), tr("The shape of the stair, such as straight, L, U or spiral, or a ramp"));
    for (const plynth::StairType* type : plynth::allStairTypes())
        stairType_->addItem(fromCore(std::string(type->name())), fromCore(std::string(type->id())));
    stairWidth_ = addSpinRow(grid, tr("Width"), plynth::kMinStairWidth, plynth::kMaxStairWidth, 0.05,
                             tr("Width of the stair across the steps"));
    stairTurn_ = addComboRow(grid, tr("Turn"), tr("Which way an L or U stair turns, or a spiral winds, seen while climbing"),
                             &stairTurnLabel_);
    stairTurn_->addItem(tr("Left"), QStringLiteral("left"));
    stairTurn_->addItem(tr("Right"), QStringLiteral("right"));

    stairRise_ = addLabelRow(grid, tr("Rise"));
    stairRise_->setToolTip(tr("The height the stair climbs, from the floor to the floor above"));
    // The name label of the row just added, so a row can be hidden whole.
    const auto lastName = [grid]() { return grid->itemAtPosition(grid->rowCount() - 1, 0)->widget(); };
    stairRisers_ = addLabelRow(grid, tr("Risers"));
    stairRisers_->setToolTip(tr("How many steps up, counting the last one onto the upper floor"));
    stepRows_ = {stairRisers_, lastName()};
    stairRiser_ = addLabelRow(grid, tr("Riser height"));
    stairRiser_->setToolTip(tr("The height of one step"));
    stepRows_.insert(stepRows_.end(), {stairRiser_, lastName()});
    stairGoing_ = addLabelRow(grid, tr("Going"));
    stairGoing_->setToolTip(tr("The depth of one tread"));
    stepRows_.insert(stepRows_.end(), {stairGoing_, lastName()});
    stairLength_ = addLabelRow(grid, tr("Length"));
    stairLength_->setToolTip(tr("The length of the walk line from the bottom step to the upper floor"));
    stairCheeks_ = new QCheckBox(tr("Side cheeks"), grid->parentWidget());
    t.setText(stairCheeks_, TextRole::Body);
    stairCheeks_->setStyle(t.controlStyle());
    stairCheeks_->setToolTip(tr("A solid wall along both sides of the flight, from the ground to just above the step "
                                "noses. Only a straight stair gets them."));
    grid->addWidget(stairCheeks_, grid->rowCount(), 1);
    editors_.push_back(stairCheeks_);
    stairRailing_ = new QCheckBox(tr("Railing"), grid->parentWidget());
    t.setText(stairRailing_, TextRole::Body);
    stairRailing_->setStyle(t.controlStyle());
    stairRailing_->setToolTip(tr("Build the railings of this stair. Turn it off for low steps that need none."));
    grid->addWidget(stairRailing_, grid->rowCount(), 1);
    editors_.push_back(stairRailing_);
    stairDown_ = new QCheckBox(tr("Goes down"), grid->parentWidget());
    t.setText(stairDown_, TextRole::Body);
    stairDown_->setStyle(t.controlStyle());
    stairDown_->setToolTip(tr("The stair stands on the floor below this one and climbs to this floor, for a stair down to a "
                              "basement. It cannot be outside steps or reach several floors."));
    grid->addWidget(stairDown_, grid->rowCount(), 1);
    editors_.push_back(stairDown_);
    stairReach_ = addComboRow(grid, tr("Reaches"),
                              tr("The floor this stair finally reaches. Above the next floor, a lined up flight of the same stair "
                                 "stands on every floor in between, with a hole through each slab."),
                              &stairReachLabel_);
    stairLandingStart_ = addSpinRow(grid, tr("Start landing"), 0.0, plynth::kMaxStairLanding, 0.1,
                                    tr("Depth of a flat landing before the first step, at the floor's level. None builds no landing."),
                                    &stairLandingStartLabel_);
    stairLandingStart_->setSpecialValueText(tr("none"));
    stairLandingEnd_ = addSpinRow(grid, tr("End landing"), 0.0, plynth::kMaxStairLanding, 0.1,
                                  tr("Depth of a flat landing after the last step, at the level reached, inside the hole of the "
                                     "floor above. None builds no landing."),
                                  &stairLandingEndLabel_);
    stairLandingEnd_->setSpecialValueText(tr("none"));
    stairSlope_ = addLabelRow(grid, tr("Slope"));
    stairSlope_->setToolTip(tr("How steep the ramp is: its rise over its length, at most %1 %")
                                .arg(plynth::kMaxRampSlope * 100.0, 0, 'f', 0));
    rampRows_ = {stairSlope_, lastName()};
    for (QWidget* row : rampRows_)
        row->setToolTip(stairSlope_->toolTip());
    stairProblems_ = new QLabel(grid->parentWidget());
    stairProblems_->setTextFormat(Qt::PlainText);
    t.setText(stairProblems_, TextRole::Small);
    stairProblems_->setWordWrap(true);
    t.setTone(stairProblems_, Tone::Warning);
    stairProblems_->setToolTip(tr("What is wrong with this stair now"));
    grid->addWidget(stairProblems_, grid->rowCount(), 0, 1, 2);

    grid = addSection(grid, tr("Materials"));
    plynth::MaterialTarget steps;
    steps.kind = plynth::MaterialTarget::Kind::Stair;
    addMaterialRow(grid, tr("Steps"), tr("The material of the steps and landings of this stair. Without one, the project default for stairs shows"),
                   steps);

    connect(stairType_, &QComboBox::activated, this, [this](int index) {
        const std::string type = stairType_->itemData(index).toString().toStdString();
        editStair([type](plynth::Stair& stair) { stair.type = type; });
    });
    connect(stairTurn_, &QComboBox::activated, this, [this](int index) {
        const bool left = stairTurn_->itemData(index).toString() == QStringLiteral("left");
        editStair([left](plynth::Stair& stair) { stair.turn = left ? plynth::StairTurn::Left : plynth::StairTurn::Right; });
    });
    connect(stairWidth_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editStair([value](plynth::Stair& stair) { stair.width = value; });
    });
    connect(stairOutside_, &QCheckBox::clicked, this, [this](bool on) {
        editStair([this, on](plynth::Stair& stair) {
            if (on) {
                const plynth::Floor* floor = controller_.floor();
                const double turn = stair.rotation * std::numbers::pi / 180.0;
                const plynth::Vec2 from{stair.x, stair.y};
                const plynth::Vec2 toward{stair.x - std::sin(turn), stair.y + std::cos(turn)};
                const double height = floor ? plynth::outsideStepHeight(*floor, from, toward) : 0.0;
                stair.rise = std::max(height, plynth::kMinStepRise);
            } else {
                stair.rise.reset();
            }
        });
    });
    connect(stairStepRise_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editStair([value](plynth::Stair& stair) {
            if (stair.rise)
                stair.rise = value;
        });
    });
    connect(stairReach_, &QComboBox::activated, this, [this](int index) {
        const std::string floor = stairReach_->itemData(index).toString().toStdString();
        editStair([floor](plynth::Stair& stair) {
            if (floor.empty())
                stair.toFloor.reset();
            else
                stair.toFloor = floor;
        });
    });
    const auto landingEdit = [this](QDoubleSpinBox* spin, std::optional<double> plynth::Stair::*field) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, spin, field](double value) {
            const double depth = value <= 0.0 ? 0.0 : std::max(value, plynth::kMinStairLanding);
            editStair([depth, field](plynth::Stair& stair) {
                if (depth <= 0.0)
                    (stair.*field).reset();
                else
                    stair.*field = depth;
            });
            if (value > 0.0 && value < plynth::kMinStairLanding)
                setSpin(spin, plynth::kMinStairLanding);
        });
    };
    landingEdit(stairLandingStart_, &plynth::Stair::landingStart);
    landingEdit(stairLandingEnd_, &plynth::Stair::landingEnd);
    connect(stairCheeks_, &QCheckBox::clicked, this, [this](bool on) {
        editStair([on](plynth::Stair& stair) { stair.cheeks = on; });
    });
    connect(stairRailing_, &QCheckBox::clicked, this, [this](bool on) {
        editStair([on](plynth::Stair& stair) { stair.railing = on; });
    });
    connect(stairDown_, &QCheckBox::clicked, this, [this](bool on) {
        editStair([on](plynth::Stair& stair) { stair.down = on; });
    });
}

// Runs SetStairCommand with the selected stair after a change. The boxes go back to the real values on a refusal.
void PropertiesPanel::editStair(const std::function<void(plynth::Stair&)>& change)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Stair)
        return;
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    const std::string id = selection_.id().toStdString();
    for (const plynth::Stair& stair : floor->stairs) {
        if (stair.id != id)
            continue;
        plynth::Stair values = stair;
        change(values);
        if (values == stair)
            return;
        if (!controller_.run(std::make_unique<plynth::SetStairCommand>(id, values)).ok())
            refresh();
        return;
    }
}

// Fills the page for a selected stair.
void PropertiesPanel::refreshStair()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    const std::string id = selection_.id().toStdString();
    const plynth::Stair* stair = nullptr;
    for (const plynth::Stair& candidate : floor->stairs)
        if (candidate.id == id)
            stair = &candidate;
    if (stair == nullptr)
        return;
    stairId_->setText(fromCore(stair->id));
    const plynth::StairLayout layout = plynth::stairLayout(document_.plan(), *floor, *stair);
    const plynth::Floor* upper = nullptr;
    for (std::size_t i = 0; i + 1 < document_.plan().floors.size(); ++i)
        if (document_.plan().floors[i].id == floor->id)
            upper = &document_.plan().floors[i + 1];
    const auto floorName = [this](const plynth::Floor& f) { return fromCore(plynth::floorDisplayName(document_.plan(), f)); };
    const plynth::Floor* lower = plynth::floorBelow(document_.plan(), floor->id);
    if (stair->down)
        stairFloors_->setText(lower != nullptr ? tr("%1 down to %2").arg(floorName(*floor), floorName(*lower))
                                               : tr("%1, no floor below").arg(floorName(*floor)));
    else if (stair->rise)
        stairFloors_->setText(tr("%1, outside steps").arg(floorName(*floor)));
    else
        stairFloors_->setText(upper != nullptr ? tr("%1 to %2").arg(floorName(*floor), floorName(*upper))
                                               : tr("%1, no floor above").arg(floorName(*floor)));
    {
        const QSignalBlocker outside(stairOutside_);
        const QSignalBlocker cheeks(stairCheeks_);
        const QSignalBlocker railing(stairRailing_);
        const QSignalBlocker down(stairDown_);
        stairOutside_->setChecked(stair->rise.has_value());
        stairCheeks_->setChecked(stair->cheeks);
        stairRailing_->setChecked(stair->railing);
        stairDown_->setChecked(stair->down);
    }
    stairDown_->setVisible(!stair->rise.has_value());
    stairStepRise_->setVisible(stair->rise.has_value());
    stairStepRiseLabel_->setVisible(stair->rise.has_value());
    if (stair->rise)
        setSpin(stairStepRise_, *stair->rise);
    const int typeIndex = stairType_->findData(fromCore(stair->type));
    if (typeIndex < 0) {
        stairType_->addItem(fromCore(stair->type), fromCore(stair->type));
        stairType_->setCurrentIndex(stairType_->count() - 1);
    } else {
        stairType_->setCurrentIndex(typeIndex);
    }
    setSpin(stairWidth_, stair->width);
    const plynth::StairType* type = plynth::findStairType(stair->type);
    const bool usesTurn = type != nullptr && type->usesTurn();
    stairTurn_->setVisible(usesTurn);
    stairTurnLabel_->setVisible(usesTurn);
    stairTurn_->setCurrentIndex(stair->turn == plynth::StairTurn::Left ? 0 : 1);

    {
        const QSignalBlocker reach(stairReach_);
        stairReach_->clear();
        stairReach_->addItem(tr("Next floor"), QString());
        const std::optional<std::size_t> from = plynth::floorIndex(document_.plan(), floor->id);
        if (from) {
            for (std::size_t i = *from + 2; i < document_.plan().floors.size(); ++i) {
                const plynth::Floor& f = document_.plan().floors[i];
                stairReach_->addItem(floorName(f), fromCore(f.id));
            }
        }
        if (stair->toFloor) {
            int at = stairReach_->findData(fromCore(*stair->toFloor));
            if (at < 0) {
                stairReach_->addItem(tr("%1 (not available)").arg(fromCore(*stair->toFloor)), fromCore(*stair->toFloor));
                at = stairReach_->count() - 1;
            }
            stairReach_->setCurrentIndex(at);
        } else {
            stairReach_->setCurrentIndex(0);
        }
    }
    const bool landings = !stair->rise && !stair->asset && stair->type != plynth::kSpiralStairId &&
                          stair->type != plynth::kRampStairId;
    for (QWidget* w : {static_cast<QWidget*>(stairReach_), static_cast<QWidget*>(stairReachLabel_)})
        w->setVisible(!stair->rise && !stair->down);
    for (QWidget* w : {static_cast<QWidget*>(stairLandingStart_), static_cast<QWidget*>(stairLandingStartLabel_),
                       static_cast<QWidget*>(stairLandingEnd_), static_cast<QWidget*>(stairLandingEndLabel_)})
        w->setVisible(landings);
    setSpin(stairLandingStart_, stair->landingStart.value_or(0.0));
    setSpin(stairLandingEnd_, stair->landingEnd.value_or(0.0));
    stairAssetGroup_->refresh();
    // An asset stair brings its own steps, cheeks and railings, so the rows about them are hidden.
    const bool assetStair = stair->asset.has_value();
    stairCheeks_->setVisible(!assetStair);
    stairRailing_->setVisible(!assetStair);
    // A ramp has no steps to count, so its rows show the slope instead.
    const bool ramp = layout.status.ok() && plynth::isRampLayout(layout);
    for (QWidget* row : stepRows_)
        row->setVisible(!ramp && !assetStair);
    for (QWidget* row : rampRows_)
        row->setVisible(ramp);
    stairLength_->setToolTip(ramp ? tr("The length of the ramp from its foot to the upper floor")
                                  : tr("The length of the walk line from the bottom step to the upper floor"));
    QStringList problems;
    if (layout.status.ok()) {
        stairRise_->setText(tr("%1 m").arg(layout.rise, 0, 'f', 3));
        stairRisers_->setText(QString::number(layout.riserCount));
        stairRiser_->setText(tr("%1 m").arg(layout.riser, 0, 'f', 3));
        stairGoing_->setText(tr("%1 m").arg(layout.going, 0, 'f', 3));
        stairLength_->setText(tr("%1 m").arg(layout.length, 0, 'f', 2));
        stairSlope_->setText(rampSlopeText(layout));
    } else {
        for (QLabel* label : {stairRise_, stairRisers_, stairRiser_, stairGoing_, stairLength_, stairSlope_})
            label->setText(tr("none"));
        problems << fromCore(layout.status.message);
    }
    for (const plynth::StairProblem& problem : plynth::stairProblems(document_.plan(), *floor))
        if (problem.stair == stair->id)
            problems << fromCore(problem.message);
    stairProblems_->setText(problems.join(QLatin1Char('\n')));
    stairProblems_->setVisible(!problems.isEmpty());
    refreshMaterialRows(kStairPage);
}

// The page for a selected deck: the Deck group with its outline, top, thickness and skirt, its materials and its
// problems.
void PropertiesPanel::buildDeckPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    makePage(&grid);
    grid = addSection(grid, tr("Deck"));
    deckId_ = addLabelRow(grid, tr("Id"));
    deckId_->setToolTip(tr("The id of this deck, porch or terrace"));
    hideHeaderRow(grid, deckId_);
    deckCorners_ = addLabelRow(grid, tr("Corners"));
    deckCorners_->setToolTip(tr("How many corners the outline has. Select the deck and drag a corner on the plan to "
                                "move it, or drag the deck to move all of it."));
    deckArea_ = addLabelRow(grid, tr("Area"));
    deckArea_->setToolTip(tr("The area of the outline as drawn. Where it overlaps the walls it is cut back to their "
                             "outer faces."));
    deckTop_ = addKeyedSpinRow(grid, tr("Top"), 0.0, 10.0, 0.05,
                               tr("Height of the walking surface above the floor's level"));
    deckThickness_ = addKeyedSpinRow(grid, tr("Thickness"), 0.05, 1.0, 0.01,
                                     tr("How deep the deck is under its walking surface"));
    deckSkirt_ = new QCheckBox(tr("Skirt down to the ground"), grid->parentWidget());
    t.setText(deckSkirt_, TextRole::Body);
    deckSkirt_->setStyle(t.controlStyle());
    deckSkirt_->setToolTip(tr("Close the sides from the deck down to the ground, a little inside its edge"));
    grid->addWidget(deckSkirt_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(deckSkirt_);

    grid = addSection(grid, tr("Materials"));
    plynth::MaterialTarget deckFloor;
    deckFloor.kind = plynth::MaterialTarget::Kind::Deck;
    addMaterialRow(grid, tr("Floor"),
                   tr("The material of the walking surface and sides. Without one, the project default for decks shows"),
                   deckFloor);
    plynth::MaterialTarget deckSkirt;
    deckSkirt.kind = plynth::MaterialTarget::Kind::DeckSkirt;
    deckSkirtRow_ = addMaterialRow(grid, tr("Skirt"),
                                   tr("The material of the skirt. Without one, the project default for decks shows"), deckSkirt);

    deckProblems_ = new QLabel(grid->parentWidget());
    deckProblems_->setTextFormat(Qt::PlainText);
    t.setText(deckProblems_, TextRole::Small);
    deckProblems_->setWordWrap(true);
    t.setTone(deckProblems_, Tone::Warning);
    deckProblems_->setToolTip(tr("What is wrong with this deck now"));
    grid->addWidget(deckProblems_, grid->rowCount(), 0, 1, 2);

    connect(deckTop_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editDeck([value](plynth::Deck& deck) { deck.top = value; });
    });
    connect(deckThickness_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editDeck([value](plynth::Deck& deck) { deck.thickness = value; });
    });
    connect(deckSkirt_, &QCheckBox::clicked, this, [this](bool on) {
        editDeck([on](plynth::Deck& deck) { deck.skirt = on; });
    });
}

// Runs SetDeckCommand with the selected deck after a change. One visit to a box is one undo step. The boxes go
// back to the real values on a refusal.
void PropertiesPanel::editDeck(const std::function<void(plynth::Deck&)>& change)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Deck)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Deck* deck = floor ? plynth::findDeck(*floor, selection_.id().toStdString()) : nullptr;
    if (deck == nullptr)
        return;
    plynth::Deck values = *deck;
    change(values);
    if (values == *deck)
        return;
    if (!controller_.run(std::make_unique<plynth::SetDeckCommand>(deck->id, values, focusKey_)).ok())
        refresh();
}

// Fills the page for a selected deck.
void PropertiesPanel::refreshDeck()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Deck* deck = floor ? plynth::findDeck(*floor, selection_.id().toStdString()) : nullptr;
    if (deck == nullptr)
        return;
    deckId_->setText(fromCore(deck->id));
    deckCorners_->setText(QString::number(deck->outline.size()));
    std::vector<plynth::Vec2> outline;
    for (const plynth::PlanXY& p : deck->outline)
        outline.push_back(plynth::Vec2{p.x, p.y});
    deckArea_->setText(QStringLiteral("%1 m²").arg(std::abs(plynth::signedArea(outline)), 0, 'f', 2));
    setSpin(deckTop_, deck->top);
    setSpin(deckThickness_, deck->thickness);
    {
        const QSignalBlocker blocker(deckSkirt_);
        deckSkirt_->setChecked(deck->skirt);
    }
    refreshMaterialRows(kDeckPage);
    deckSkirtRow_->setEnabled(deck->skirt && !document_.isReadOnly());

    QStringList problems;
    const plynth::Status valid = plynth::checkDeck(*deck);
    if (!valid.ok())
        problems << fromCore(valid.message);
    for (const plynth::DeckProblem& problem : plynth::deckProblems(document_.plan(), *floor))
        if (problem.deck == deck->id)
            problems << fromCore(problem.message);
    deckProblems_->setText(problems.join(QLatin1Char('\n')));
    deckProblems_->setVisible(!problems.isEmpty());
}

// Adds the rows of one roof settings group: type, then the fields the type uses (shown by fillRoofEditor).
void PropertiesPanel::buildRoofEditor(QGridLayout* grid, RoofEditor& editor, bool section)
{
    const Theme& t = Theme::instance();
    const QString who = section ? tr("this roof section") : tr("every roof section that has no settings of its own");
    editor.type = addComboRow(grid, tr("Type"), tr("The shape of the roof of %1").arg(who));
    for (const plynth::RoofType* type : plynth::allRoofTypes())
        editor.type->addItem(fromCore(std::string(type->name())), fromCore(std::string(type->id())));
    editor.pitch = addSpinRow(grid, tr("Pitch"), plynth::kMinPitchedRoofPitch, plynth::kMaxRoofPitch, 1.0,
                              tr("How steep the roof slopes, in degrees from level"), &editor.pitchLabel);
    editor.pitch->setDecimals(1);
    editor.pitch->setSuffix(QStringLiteral("°"));
    editor.autoDirection = new QCheckBox(tr("Automatic direction"), grid->parentWidget());
    t.setText(editor.autoDirection, TextRole::Body);
    editor.autoDirection->setStyle(t.controlStyle());
    editor.autoDirection->setToolTip(tr("When on, the ridge runs along the longer side of the section. Turn it off to set the direction."));
    grid->addWidget(editor.autoDirection, grid->rowCount(), 1);
    editors_.push_back(editor.autoDirection);
    editor.direction = addSpinRow(grid, tr("Direction"), 0.0, 359.9, 5.0,
                                  tr("The way the ridge runs, or the way a shed roof falls, in degrees clockwise on the plan from the right"),
                                  &editor.directionLabel);
    editor.direction->setDecimals(1);
    editor.direction->setSuffix(QStringLiteral("°"));
    editor.overhang = addSpinRow(grid, tr("Overhang"), 0.0, plynth::kMaxRoofOverhang, 0.05,
                                 tr("How far the roof reaches past the outer walls. A flat roof with a parapet has none."),
                                 &editor.overhangLabel);
    editor.parapet = addSpinRow(grid, tr("Parapet"), 0.0, plynth::kMaxParapet, 0.05,
                                tr("Height of the low wall around a flat roof. Zero for none."),
                                &editor.parapetLabel);
    editor.secondPitch = addSpinRow(grid, tr("Second pitch"), 0.0, plynth::kMaxRoofPitch, 1.0,
                                    tr("How steep the roof's other slope is, in degrees from level. Which slope that is depends on the type."),
                                    &editor.secondPitchLabel);
    editor.secondPitch->setDecimals(1);
    editor.secondPitch->setSuffix(QStringLiteral("°"));
    editor.breakRatio = addSpinRow(grid, tr("Break"), plynth::kMinRoofBreakRatio, plynth::kMaxRoofBreakRatio, 0.05,
                                   tr("Where the roof changes slope, as a share of the way from the eaves to the top"),
                                   &editor.breakRatioLabel);
    editor.breakRatio->setDecimals(2);
    editor.breakRatio->setSuffix(QString());
    editor.ridgeOffset = addSpinRow(grid, tr("Ridge offset"), -plynth::kMaxRoofRidgeOffset, plynth::kMaxRoofRidgeOffset, 0.05,
                                    tr("How far the ridge or valley moves across the section, as a share of its width. Above zero moves it to the left of the direction."),
                                    &editor.ridgeOffsetLabel);
    editor.ridgeOffset->setDecimals(2);
    editor.ridgeOffset->setSuffix(QString());
    editor.rise = addSpinRow(grid, tr("Rise"), plynth::kMinRoofRise, plynth::kMaxRoofRise, 0.1,
                             tr("How high the curve or the raised part of the roof stands, in metres"),
                             &editor.riseLabel);
    editor.rise->setDecimals(2);
    editor.section = section;

    RoofEditor* self = &editor;
    const auto edited = [this, self]() { editRoofEditor(*self); };
    connect(editor.type, &QComboBox::activated, this, [this, self](int) { chooseRoofType(*self); });
    for (QDoubleSpinBox* spin : {editor.pitch, editor.direction, editor.overhang, editor.parapet, editor.secondPitch,
                                 editor.breakRatio, editor.ridgeOffset, editor.rise})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [edited](double) { edited(); });
    connect(editor.autoDirection, &QCheckBox::clicked, this, [edited](bool) { edited(); });
}

// Runs the roof command for what a group shows: the default, or the selected section.
void PropertiesPanel::editRoofEditor(const RoofEditor& editor)
{
    if (refreshing_)
        return;
    if (!editor.section) {
        editRoofDefault();
        return;
    }
    const plynth::RoofSettings values = readRoofEditor(editor);
    editRoofSection([values](plynth::RoofSettings& settings, std::optional<std::string>&) {
        settings = keepRoofShape(values, settings);
    });
}

// Applies the type picked in a group. A saltbox or butterfly roof with no ridge offset would be a plain gable
// or a flat valley in the middle, so a new one starts with the ridge moved a quarter of the width.
void PropertiesPanel::chooseRoofType(RoofEditor& editor)
{
    constexpr double kStartRidgeOffset = 0.25;
    const QString id = editor.type->currentData().toString();
    const bool offsetType = id == QLatin1String("saltbox") || id == QLatin1String("butterfly");
    if (offsetType && std::abs(editor.ridgeOffset->value()) < 1e-9)
        setSpin(editor.ridgeOffset, kStartRidgeOffset);
    editRoofEditor(editor);
}

// The settings the boxes of a group show. A direction is empty while Auto is on.
plynth::RoofSettings PropertiesPanel::readRoofEditor(const RoofEditor& editor) const
{
    plynth::RoofSettings settings;
    settings.type = editor.type->currentData().toString().toStdString();
    settings.pitch = editor.pitch->value();
    settings.overhang = editor.overhang->value();
    settings.parapet = editor.parapet->value();
    if (!editor.autoDirection->isChecked())
        settings.direction = editor.direction->value();
    settings.secondPitch = editor.secondPitch->value();
    settings.breakRatio = editor.breakRatio->value();
    settings.ridgeOffset = editor.ridgeOffset->value();
    settings.rise = editor.rise->value();
    return settings;
}

// Shows settings in a group and hides the fields the type does not use.
void PropertiesPanel::fillRoofEditor(const RoofEditor& editor, const plynth::RoofSettings& settings)
{
    int index = editor.type->findData(fromCore(settings.type));
    if (index < 0) {
        editor.type->addItem(fromCore(settings.type), fromCore(settings.type));
        index = editor.type->count() - 1;
    }
    editor.type->setCurrentIndex(index);
    setSpin(editor.pitch, settings.pitch);
    setSpin(editor.overhang, settings.overhang);
    setSpin(editor.parapet, settings.parapet);
    setSpin(editor.direction, settings.direction.value_or(editor.direction->value()));
    setSpin(editor.secondPitch, settings.secondPitch);
    setSpin(editor.breakRatio, settings.breakRatio);
    setSpin(editor.ridgeOffset, settings.ridgeOffset);
    setSpin(editor.rise, settings.rise);
    const bool before = editor.autoDirection->blockSignals(true);
    editor.autoDirection->setChecked(!settings.direction.has_value());
    editor.autoDirection->blockSignals(before);
    const plynth::RoofType* type = plynth::findRoofType(settings.type);
    const bool pitch = type != nullptr && type->usesPitch();
    const bool direction = type != nullptr && type->usesDirection();
    const bool parapet = type != nullptr && type->usesParapet();
    const bool overhang = type != nullptr && type->usesOverhang() && !(parapet && settings.parapet > 0.0);
    editor.pitch->setVisible(pitch);
    editor.pitchLabel->setVisible(pitch);
    editor.autoDirection->setVisible(direction);
    editor.direction->setVisible(direction && settings.direction.has_value());
    editor.directionLabel->setVisible(direction && settings.direction.has_value());
    editor.overhang->setVisible(overhang);
    editor.overhangLabel->setVisible(overhang);
    editor.parapet->setVisible(parapet);
    editor.parapetLabel->setVisible(parapet);
    const bool secondPitch = type != nullptr && type->usesSecondPitch();
    const bool breakRatio = type != nullptr && type->usesBreakRatio();
    const bool ridgeOffset = type != nullptr && type->usesRidgeOffset();
    const bool rise = type != nullptr && type->usesRise();
    editor.secondPitch->setVisible(secondPitch);
    editor.secondPitchLabel->setVisible(secondPitch);
    editor.breakRatio->setVisible(breakRatio);
    editor.breakRatioLabel->setVisible(breakRatio);
    editor.ridgeOffset->setVisible(ridgeOffset);
    editor.ridgeOffsetLabel->setVisible(ridgeOffset);
    editor.rise->setVisible(rise);
    editor.riseLabel->setVisible(rise);
}

// Runs SetRoofDefaultCommand with what the Roof default group shows. The boxes go back on a refusal.
void PropertiesPanel::editRoofDefault()
{
    if (refreshing_)
        return;
    const plynth::RoofSettings values = keepRoofShape(readRoofEditor(roofDefault_), document_.plan().roof);
    if (values == document_.plan().roof)
        return;
    if (!controller_.run(std::make_unique<plynth::SetRoofDefaultCommand>(values)).ok())
        refresh();
}

// The selected roof section, from its "<floor>:<index>" id. Empty when it is no longer there.
std::optional<plynth::RoofArea> PropertiesPanel::selectedRoof() const
{
    if (selection_.kind() != SelectionKind::RoofSection)
        return std::nullopt;
    const QString id = selection_.id();
    const qsizetype colon = id.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0)
        return std::nullopt;
    bool ok = false;
    const int index = id.mid(colon + 1).toInt(&ok);
    if (!ok || index < 0)
        return std::nullopt;
    const std::vector<plynth::RoofArea> areas = plynth::roofAreasOf(document_.plan(), id.left(colon).toStdString());
    if (static_cast<std::size_t>(index) >= areas.size())
        return std::nullopt;
    return areas[static_cast<std::size_t>(index)];
}

// Changes the selected roof section. A section that follows the default gets an entry at its label point. False
// when the change is refused.
bool PropertiesPanel::editRoofSection(const std::function<void(plynth::RoofSettings&, std::optional<std::string>&)>& change)
{
    if (refreshing_)
        return true;
    const std::optional<plynth::RoofArea> area = selectedRoof();
    if (!area)
        return false;
    plynth::RoofSettings settings = area->settings;
    std::optional<std::string> material = area->material;
    change(settings, material);
    if (settings == area->settings && material == area->material)
        return true;
    std::unique_ptr<plynth::Command> command;
    if (area->section.empty())
        command = std::make_unique<plynth::AddRoofSectionCommand>(area->floor, area->labelPoint.x, area->labelPoint.y,
                                                                 settings, material);
    else
        command = std::make_unique<plynth::SetRoofSectionCommand>(area->section, settings, material);
    if (controller_.run(std::move(command)).ok())
        return true;
    refresh();
    return false;
}

// The page for a selected roof section: its floor and area, the settings its type uses, the covering and
// the button that gives it back to the default.
void PropertiesPanel::buildRoofPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    roofFloor_ = addLabelRow(grid, tr("Floor"));
    roofFloor_->setToolTip(tr("The floor this roof section sits on"));
    roofArea_ = addLabelRow(grid, tr("Area"));
    roofArea_->setToolTip(tr("The plan area this roof section covers"));
    roofEntry_ = addLabelRow(grid, tr("Settings"));
    roofEntry_->setToolTip(tr("Whether this section has settings of its own or follows the roof default"));
    buildRoofEditor(grid, roofSection_, true);
    const Theme& t = Theme::instance();
    roofFallback_ = new QLabel(grid->parentWidget());
    roofFallback_->setTextFormat(Qt::PlainText);
    t.setText(roofFallback_, TextRole::Small);
    roofFallback_->setWordWrap(true);
    t.setTone(roofFallback_, Tone::Warning);
    roofFallback_->setToolTip(tr("Why the build cannot use the chosen type on this section, and the type it builds instead"));
    grid->addWidget(roofFallback_, grid->rowCount(), 0, 1, 2);
    roofShapeSection_ = new RoofShapeGroup(
        grid,
        [this]() -> std::optional<plynth::RoofSettings> {
            const std::optional<plynth::RoofArea> area = selectedRoof();
            if (!area)
                return std::nullopt;
            return area->settings;
        },
        [this](const std::function<void(plynth::RoofSettings&)>& change) {
            return editRoofSection([&change](plynth::RoofSettings& settings, std::optional<std::string>&) { change(settings); });
        },
        materialHooks(), this);
    for (QWidget* editor : roofShapeSection_->editors())
        editors_.push_back(editor);
    // A section without settings of its own shows the default's rafters, so their asset is the default's.
    rafterAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(), [this]() -> plynth::Id {
        const std::optional<plynth::RoofArea> area = selectedRoof();
        if (!area)
            return {};
        return area->section.empty() ? plynth::Id(plynth::kRoofDefaultPartId) : area->section;
    }, this);

    grid = addSection(grid, tr("Materials"));
    plynth::MaterialTarget covering;
    covering.kind = plynth::MaterialTarget::Kind::Roof;
    addMaterialRow(grid, tr("Covering"),
                   tr("The material of the covering of this roof section. Without one, the project default for this kind of roof shows"),
                   covering);

    roofUseDefault_ = new QPushButton(tr("Use the default"), grid->parentWidget());
    roofUseDefault_->setToolTip(tr("Remove the settings of this section so it follows the roof default again"));
    grid->addWidget(roofUseDefault_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(roofUseDefault_);
    connect(roofUseDefault_, &QPushButton::clicked, this, [this]() {
        const std::optional<plynth::RoofArea> area = selectedRoof();
        if (refreshing_ || !area || area->section.empty())
            return;
        controller_.run(std::make_unique<plynth::RemoveRoofSectionCommand>(area->section));
    });
}

// Fills the page for a selected roof section.
void PropertiesPanel::refreshRoof()
{
    const std::optional<plynth::RoofArea> area = selectedRoof();
    if (!area)
        return;
    const plynth::Floor* floor = plynth::findFloor(document_.plan(), area->floor);
    roofFloor_->setText(floor == nullptr ? fromCore(area->floor)
                                         : fromCore(plynth::floorDisplayName(document_.plan(), *floor)));
    roofArea_->setText(QStringLiteral("%1 m²").arg(plynth::planAreaSize(area->area), 0, 'f', 2));
    roofEntry_->setText(area->section.empty() ? tr("Roof default") : fromCore(area->section));
    fillRoofEditor(roofSection_, area->settings);
    const QString fallback = roofFallbackMessage(*area);
    roofFallback_->setText(fallback);
    roofFallback_->setVisible(!fallback.isEmpty());
    roofUseDefault_->setEnabled(!area->section.empty() && !document_.isReadOnly());
    roofShapeSection_->refresh();
    rafterAssets_->refresh();
    refreshMaterialRows(kRoofPage);
}

// What the build says when the section's type cannot roof it, with the type it builds instead. Empty when the
// chosen type is used. The build lists these problems in section order without the index, so the nth section
// whose built type differs from its chosen one has the nth such problem.
QString PropertiesPanel::roofFallbackMessage(const plynth::RoofArea& area) const
{
    const plynth::Plan& plan = document_.plan();
    std::size_t floorIndex = 0;
    while (floorIndex < plan.floors.size() && plan.floors[floorIndex].id != area.floor)
        ++floorIndex;
    if (floorIndex == plan.floors.size())
        return {};
    const plynth::FloorRoofs roofs = plynth::floorRoofs(plan, floorIndex, plynth::floorElevations(plan));
    const std::vector<plynth::RoofArea> areas = plynth::roofAreasOf(plan, area.floor);
    std::vector<const plynth::RoofProblem*> typeProblems;
    for (const plynth::RoofProblem& problem : roofs.problems)
        if (problem.code == "roof_type_fallback" || problem.code == "roof_type_unknown")
            typeProblems.push_back(&problem);
    std::size_t next = 0;
    for (const plynth::RoofBuild& roof : roofs.roofs) {
        const auto index = static_cast<std::size_t>(roof.index);
        if (index >= areas.size() || roof.type == areas[index].settings.type)
            continue;
        if (next >= typeProblems.size())
            return {};
        if (roof.index == area.index) {
            const plynth::RoofType* built = plynth::findRoofType(roof.type);
            const QString message = fromCore(typeProblems[next]->message);
            return built == nullptr ? message
                                    : tr("%1 It is built as %2 instead.").arg(message, fromCore(std::string(built->name())));
        }
        ++next;
    }
    return {};
}

// For checks only: picks a type in the Type box of the selected roof section and runs it as a click would.
bool PropertiesPanel::setRoofTypeText(const QString& typeId, QString* message)
{
    if (!selectedRoof()) {
        *message = tr("Select a roof section first.");
        return false;
    }
    const int index = plynth::findRoofType(typeId.toStdString()) != nullptr ? roofSection_.type->findData(typeId) : -1;
    if (index < 0) {
        *message = tr("There is no roof type %1.").arg(typeId);
        return false;
    }
    refresh();
    roofSection_.type->setCurrentIndex(index);
    chooseRoofType(roofSection_);
    return true;
}

// The material a target shows now. A roof target means the selected roof section, which may follow the default.
plynth::ResolvedMaterial PropertiesPanel::resolveMaterial(const plynth::MaterialTarget& target) const
{
    if (target.kind == plynth::MaterialTarget::Kind::Roof) {
        const std::optional<plynth::RoofArea> area = selectedRoof();
        return area ? plynth::roofPartMaterial(document_.project(), *area, plynth::RoofPart::Covering)
                    : plynth::ResolvedMaterial{};
    }
    return plynth::materialAt(document_.project(), target);
}

// The page for a selected point: id, position and the walls that use it.
void PropertiesPanel::buildPointPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    pointId_ = addLabelRow(grid, tr("Point"));
    hideHeaderRow(grid, pointId_);
    pointX_ = addSpinRow(grid, tr("X"), -100000.0, 100000.0, 0.05, tr("Position of the point, from the left edge of the image"));
    pointY_ = addSpinRow(grid, tr("Y"), -100000.0, 100000.0, 0.05, tr("Position of the point, from the top edge of the image"));
    pointWalls_ = addLabelRow(grid, tr("Walls"));
    cornerRadius_ = addKeyedSpinRow(grid, tr("Corner radius"), 0.0, 100.0, 0.05,
                                    tr("Rounds the corner with an arc of this radius. It applies where exactly two straight walls meet."));
    cornerNote_ = addNote(grid);
    connect(cornerRadius_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Point)
            return;
        if (!controller_.run(std::make_unique<plynth::SetCornerRadiusCommand>(selection_.id().toStdString(), value,
                                                                              focusKey_)).ok())
            refresh();
    });
    connect(pointX_, &QDoubleSpinBox::valueChanged, this, [this]() { pointXEdited_ = !refreshing_ || pointXEdited_; });
    connect(pointY_, &QDoubleSpinBox::valueChanged, this, [this]() { pointYEdited_ = !refreshing_ || pointYEdited_; });
    // Only a box the user changed counts, so tabbing through a box never rounds the real position.
    auto move = [this]() {
        const bool xEdited = pointXEdited_;
        const bool yEdited = pointYEdited_;
        pointXEdited_ = false;
        pointYEdited_ = false;
        if (refreshing_ || (!xEdited && !yEdited) || selection_.kind() != SelectionKind::Point)
            return;
        const plynth::Floor* floor = controller_.floor();
        const plynth::Point* point = floor ? plynth::findPoint(*floor, selection_.id().toStdString()) : nullptr;
        if (point == nullptr)
            return;
        controller_.run(std::make_unique<plynth::MovePointCommand>(point->id, xEdited ? pointX_->value() : point->x,
                                                                   yEdited ? pointY_->value() : point->y));
    };
    connect(pointX_, &QDoubleSpinBox::editingFinished, this, move);
    connect(pointY_, &QDoubleSpinBox::editingFinished, this, move);
}

// The page for a selected wall: id, ends, length along the curve, thickness and bend.
void PropertiesPanel::buildWallPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    wallId_ = addLabelRow(grid, tr("Wall"));
    hideHeaderRow(grid, wallId_);
    wallFrom_ = addLabelRow(grid, tr("From"));
    wallTo_ = addLabelRow(grid, tr("To"));
    wallLength_ = addLabelRow(grid, tr("Length"));
    wallLength_->setToolTip(tr("Length of the wall along its centre line, along the arc when the wall is bent"));
    wallThickness_ = addKeyedSpinRow(grid, tr("Thickness"), 0.01, 10.0, 0.01, tr("Thickness of the wall"));
    connect(wallThickness_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall)
            return;
        controller_.run(std::make_unique<plynth::SetWallThicknessCommand>(selection_.id().toStdString(), value,
                                                                          focusKey_));
    });

    wallBend_ = addKeyedSpinRow(grid, tr("Bend"), -1000.0, 1000.0, 0.05,
                                tr("How far the middle of the wall is from the straight line between its points. Positive bends to the right of the wall's direction. 0 is straight. The most is half the straight length."));
    connect(wallBend_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall)
            return;
        if (!controller_.run(std::make_unique<plynth::SetWallBulgeCommand>(selection_.id().toStdString(), value,
                                                                           focusKey_)).ok())
            refresh();
    });
    straightenButton_ = new QPushButton(tr("Straighten"), grid->parentWidget());
    straightenButton_->setToolTip(tr("Make the wall straight again"));
    grid->addWidget(straightenButton_, grid->rowCount(), 1);
    connect(straightenButton_, &QPushButton::clicked, this, [this]() {
        if (selection_.kind() == SelectionKind::Wall)
            controller_.run(std::make_unique<plynth::SetWallBulgeCommand>(selection_.id().toStdString(), 0.0));
    });
    wallLean_ = addKeyedSpinRow(grid, tr("Lean"), -plynth::kMaxWallLean, plynth::kMaxWallLean, 0.5,
                                tr("Tips the wall sideways, in degrees. Positive tips the top toward the right side of the wall's direction, negative toward the left. 0 is upright."));
    wallBatter_ = addKeyedSpinRow(grid, tr("Batter"), -plynth::kMaxWallBatter, plynth::kMaxWallBatter, 0.01,
                                  tr("Pulls the top of both faces in by this many metres, so the wall is narrower at the top. Negative flares it. The top keeps at least 0.05 m."));
    wallLean_->setKeyboardTracking(false);
    wallBatter_->setKeyboardTracking(false);
    const auto setSlope = [this]() {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall)
            return;
        if (!controller_.run(std::make_unique<plynth::SetWallLeanCommand>(selection_.id().toStdString(),
                                                                          wallLean_->value(), wallBatter_->value()))
                 .ok())
            refresh();
    };
    connect(wallLean_, &QDoubleSpinBox::valueChanged, this, setSlope);
    connect(wallBatter_, &QDoubleSpinBox::valueChanged, this, setSlope);
    wallOwnHeight_ = new QCheckBox(tr("Own height"), grid->parentWidget());
    Theme::instance().setText(wallOwnHeight_, TextRole::Body);
    wallOwnHeight_->setStyle(Theme::instance().controlStyle());
    wallOwnHeight_->setToolTip(tr("Give this wall its own height instead of the ceiling height of the floor"));
    grid->addWidget(wallOwnHeight_, grid->rowCount(), 1);
    editors_.push_back(wallOwnHeight_);
    wallHeight_ = addKeyedSpinRow(grid, tr("Height"), 0.1, 100.0, 0.05, tr("Height of this wall"));
    connect(wallOwnHeight_, &QCheckBox::toggled, this, [this](bool on) {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall)
            return;
        std::optional<double> height;
        if (on)
            height = wallHeight_->value();
        if (!controller_.run(std::make_unique<plynth::SetWallHeightCommand>(selection_.id().toStdString(), height))
                 .ok())
            refresh();
    });
    connect(wallHeight_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall || !wallOwnHeight_->isChecked())
            return;
        if (!controller_.run(std::make_unique<plynth::SetWallHeightCommand>(selection_.id().toStdString(), value,
                                                                            focusKey_)).ok())
            refresh();
    });
    wallOpenings_ = addLabelRow(grid, tr("Openings"));
    wallKind_ = addComboRow(grid, tr("Kind"),
                            tr("A solid wall is built. An open wall bounds rooms and carries the slab and roof but is not built, "
                               "for a porch or a car park held up by columns. A curtain wall is a glass grid with mullions. "
                               "A log wall is stacked logs that cross at the corners."));
    wallKind_->addItem(tr("Solid"), QStringLiteral("solid"));
    wallKind_->addItem(tr("Open"), QStringLiteral("open"));
    wallKind_->addItem(tr("Curtain"), QStringLiteral("curtain"));
    wallKind_->addItem(tr("Log"), QStringLiteral("log"));
    connect(wallKind_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall)
            return;
        const QString name = wallKind_->itemData(index).toString();
        const bool open = name == QLatin1String("open");
        plynth::WallKind kind = open ? plynth::WallKind::Open : plynth::WallKind::Solid;
        if (name == QLatin1String("curtain"))
            kind = plynth::WallKind::Curtain;
        if (name == QLatin1String("log"))
            kind = plynth::WallKind::Log;
        std::optional<double> beam;
        if (open && wallBeam_->value() >= plynth::kMinBeamDepth)
            beam = wallBeam_->value();
        // Picking the kind the wall already has keeps its curtain grid or its logs.
        std::optional<plynth::CurtainGrid> curtain;
        std::optional<plynth::LogWall> logs;
        const std::string id = selection_.id().toStdString();
        if (const plynth::Floor* floor = plynth::findFloorContaining(document_.plan(), id)) {
            if (const plynth::Wall* wall = plynth::findWall(*floor, id); wall != nullptr && wall->kind == kind) {
                if (kind == plynth::WallKind::Curtain)
                    curtain = wall->curtain;
                if (kind == plynth::WallKind::Log)
                    logs = wall->log;
            }
        }
        if (!controller_.run(std::make_unique<plynth::SetWallKindCommand>(id, kind, beam, curtain, logs)).ok())
            refresh();
    });
    wallBeam_ = addKeyedSpinRow(grid, tr("Beam"), 0.0, plynth::kMaxBeamDepth, 0.05,
                                tr("Depth of a beam along the top of an open wall. None for no beam."));
    wallBeam_->setSpecialValueText(tr("None"));
    connect(wallBeam_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Wall || wallKind_->currentData().toString() != QLatin1String("open"))
            return;
        std::optional<double> beam;
        if (value >= plynth::kMinBeamDepth)
            beam = value;
        if (!controller_.run(std::make_unique<plynth::SetWallKindCommand>(selection_.id().toStdString(), plynth::WallKind::Open, beam))
                 .ok())
            refresh();
    });

    grid = addSection(grid, tr("Materials"));
    plynth::MaterialTarget inside;
    inside.kind = plynth::MaterialTarget::Kind::Wall;
    inside.wallFace = plynth::WallFace::Inside;
    addMaterialRow(grid, tr("Inside"), tr("The material of the face of this wall that looks into a room. Without one, the room wall material or the project default shows"),
                   inside);
    plynth::MaterialTarget outside = inside;
    outside.wallFace = plynth::WallFace::Outside;
    addMaterialRow(grid, tr("Outside"), tr("The material of the face of this wall that looks outdoors. Without one, the project default shows"),
                   outside);

    claddingList_ = new CladdingList(document_, selection_, controller_, grid, this);
    editors_.insert(editors_.end(), claddingList_->editors().begin(), claddingList_->editors().end());

    wallBandsGroup_ = new FacadeTrimGroup(document_, controller_, selection_, grid, FacadeTrimGroup::Part::WallBands, this);
    editors_.insert(editors_.end(), wallBandsGroup_->editors().begin(), wallBandsGroup_->editors().end());
    frameAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                      [this]() { return wallBandsGroup_->pickedFrameId(); }, this);
    connect(wallBandsGroup_, &FacadeTrimGroup::picked, frameAssets_, &PartAssetGroup::refresh);

    curtainWallGroup_ = new CurtainWallGroup(document_, controller_, selection_, grid, this);
    editors_.insert(editors_.end(), curtainWallGroup_->editors().begin(), curtainWallGroup_->editors().end());

    wallFinishGroup_ = new WallFinishGroup(document_, controller_, selection_, grid, materialHooks(), this);
    editors_.insert(editors_.end(), wallFinishGroup_->editors().begin(), wallFinishGroup_->editors().end());

    wallUvGroup_ = new SurfaceUvGroup(document_, controller_, selection_, grid, SurfaceUvGroup::Part::Wall, this);
    editors_.insert(editors_.end(), wallUvGroup_->editors().begin(), wallUvGroup_->editors().end());

    wallDecalGroup_ = new DecalGroup(document_, controller_, selection_, grid, DecalGroup::Mode::Wall, this);
    editors_.insert(editors_.end(), wallDecalGroup_->editors().begin(), wallDecalGroup_->editors().end());
}

// The page for a selected cladding zone.
void PropertiesPanel::buildCladdingPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    claddingPage_ = new CladdingPage(document_, selection_, controller_, grid, this);
    editors_.insert(editors_.end(), claddingPage_->editors().begin(), claddingPage_->editors().end());
}

// The page for a selected room: id, type, floor area and number of walls.
void PropertiesPanel::buildRoomPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    makePage(&grid);
    roomId_ = addLabelRow(grid, tr("Room"));
    hideHeaderRow(grid, roomId_);

    auto* name = new QLabel(tr("Type"), grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    roomType_ = new QComboBox(grid->parentWidget());
    t.setText(roomType_, TextRole::Body);
    roomType_->setStyle(t.controlStyle());
    roomType_->setToolTip(tr("What kind of room this is"));
    name->setToolTip(roomType_->toolTip());
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(roomType_, row, 1);
    editors_.push_back(roomType_);
    connect(roomType_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_ || selection_.kind() != SelectionKind::Room)
            return;
        const QVariant data = roomType_->itemData(index);
        std::optional<std::string> type;
        if (data.isValid() && !data.isNull())
            type = data.toString().toStdString();
        const plynth::Floor* floor = controller_.floor();
        const std::string id = selection_.id().toStdString();
        if (floor != nullptr)
            for (const plynth::Room& room : floor->rooms)
                if (room.id == id && room.type == type)
                    return;
        controller_.run(std::make_unique<plynth::SetRoomTypeCommand>(id, type));
    });

    roomArea_ = addLabelRow(grid, tr("Area"));
    roomArea_->setToolTip(tr("Floor area inside the walls"));
    roomWalls_ = addLabelRow(grid, tr("Walls"));
    {
        const std::size_t before = flatsGroup_->editors().size();
        flatsGroup_->buildRoomRow(grid);
        for (std::size_t i = before; i < flatsGroup_->editors().size(); ++i)
            editors_.push_back(flatsGroup_->editors()[i]);
    }

    roomLevel_ = addSpinRow(grid, tr("Level"), -plynth::kMaxLevelOffset, plynth::kMaxLevelOffset, 0.05,
                            tr("How far this room's floor stands above (positive) or below (negative) the floor's level. Its walls, "
                               "ceiling and doors follow. A room on an upper floor cannot go below the floor's level."));
    connect(roomLevel_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Room)
            return;
        if (!controller_.run(std::make_unique<plynth::SetRoomLevelCommand>(selection_.id().toStdString(), value)).ok())
            refresh();
    });
    roomOwnCeiling_ = new QCheckBox(tr("Own ceiling height"), grid->parentWidget());
    t.setText(roomOwnCeiling_, TextRole::Body);
    roomOwnCeiling_->setToolTip(tr("Give this room a ceiling height of its own instead of the floor's. Above the floor's "
                                   "ceiling height, up to the ceiling of the floor above, the room is double height and the "
                                   "floor above is cut away over it. Without a floor above, a ceiling stops at the floor's "
                                   "ceiling height."));
    grid->addWidget(roomOwnCeiling_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(roomOwnCeiling_);
    roomCeiling_ = addSpinRow(grid, tr("Ceiling"), 0.5, 100.0, 0.05,
                              tr("Height from this room's floor to its ceiling"));
    connect(roomOwnCeiling_, &QCheckBox::clicked, this, [this](bool on) {
        if (refreshing_ || selection_.kind() != SelectionKind::Room)
            return;
        const plynth::Floor* floor = controller_.floor();
        const double height = on && floor != nullptr ? floor->ceilingHeight : 0.0;
        const std::optional<double> value = on ? std::optional<double>(height) : std::nullopt;
        if (!controller_.run(std::make_unique<plynth::SetRoomCeilingCommand>(selection_.id().toStdString(), value)).ok())
            refresh();
    });
    connect(roomCeiling_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (refreshing_ || selection_.kind() != SelectionKind::Room || !roomOwnCeiling_->isChecked())
            return;
        if (!controller_.run(std::make_unique<plynth::SetRoomCeilingCommand>(selection_.id().toStdString(), value)).ok())
            refresh();
    });

    roomGallery_ = new QCheckBox(tr("Gallery railing"), grid->parentWidget());
    t.setText(roomGallery_, TextRole::Body);
    roomGallery_->setToolTip(tr("For a double height room: a guard rail on the floor above, along the free edges of the "
                                "opening. It never runs along a wall."));
    grid->addWidget(roomGallery_, grid->rowCount(), 1);
    editors_.push_back(roomGallery_);
    roomGalleryStyle_ = addComboRow(grid, tr("Rail style"), tr("The railing style of the gallery railing."));
    for (const plynth::RailingStyle* style : plynth::allRailingStyles())
        roomGalleryStyle_->addItem(fromCore(std::string(style->name())), fromCore(std::string(style->id())));
    // Sets the rail from the two controls: a glass rail is the default, so it is saved as no style.
    const auto setGallery = [this]() {
        if (refreshing_ || selection_.kind() != SelectionKind::Room)
            return;
        const std::string style = roomGalleryStyle_->currentData().toString().toStdString();
        const std::optional<std::string> value = style == "glass" ? std::nullopt : std::optional<std::string>(style);
        if (!controller_.run(std::make_unique<plynth::SetRoomGalleryCommand>(selection_.id().toStdString(),
                                                                              roomGallery_->isChecked(), value)).ok())
            refresh();
    };
    connect(roomGallery_, &QCheckBox::clicked, this, [setGallery](bool) { setGallery(); });
    connect(roomGalleryStyle_, &QComboBox::activated, this, [setGallery](int) { setGallery(); });

    grid = addSection(grid, tr("Materials"));
    plynth::MaterialTarget floor;
    floor.kind = plynth::MaterialTarget::Kind::Room;
    floor.roomSurface = plynth::RoomSurface::Floor;
    addMaterialRow(grid, tr("Floor"), tr("The material of the floor of this room. Without one, the project default shows"),
                   floor);
    plynth::MaterialTarget walls = floor;
    walls.roomSurface = plynth::RoomSurface::Walls;
    addMaterialRow(grid, tr("Wall faces"), tr("The material of the wall faces that look into this room, unless a wall names its own inside material"),
                   walls);
    plynth::MaterialTarget ceiling = floor;
    ceiling.roomSurface = plynth::RoomSurface::Ceiling;
    addMaterialRow(grid, tr("Ceiling"), tr("The material of the ceiling of this room. Without one, the project default shows"),
                   ceiling);

    furnishGroup_ = new FurnishGroup(controller_, selection_, grid, this);
    for (QWidget* editor : furnishGroup_->editors())
        editors_.push_back(editor);
    connect(&controller_, &ToolController::furnishingChanged, furnishGroup_, &FurnishGroup::refresh);

    roomLightPlan_ = new LightPlanGroup(controller_, selection_, grid, LightPlanGroup::Target::Room, this);
    for (QWidget* editor : roomLightPlan_->editors())
        editors_.push_back(editor);

    roomUvGroup_ = new SurfaceUvGroup(document_, controller_, selection_, grid, SurfaceUvGroup::Part::Room, this);
    editors_.insert(editors_.end(), roomUvGroup_->editors().begin(), roomUvGroup_->editors().end());

    roomDecalGroup_ = new DecalGroup(document_, controller_, selection_, grid, DecalGroup::Mode::Room, this);
    editors_.insert(editors_.end(), roomDecalGroup_->editors().begin(), roomDecalGroup_->editors().end());

    interiorGroup_ = new InteriorGroup(document_, controller_, selection_, grid, InteriorGroup::Part::Room, materialHooks(), this);
    editors_.insert(editors_.end(), interiorGroup_->editors().begin(), interiorGroup_->editors().end());
    falseCeilingAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                             [this]() { return selectedPartId(SelectionKind::Room); }, this);
    roomInteriorStyle_ = new InteriorStyleGroup(controller_, selection_, grid, InteriorStyleGroup::Target::Room, this);
    editors_.insert(editors_.end(), roomInteriorStyle_->editors().begin(), roomInteriorStyle_->editors().end());
}

// Adds a row with a slider: its name and value on one line, the slider under them.
QSlider* PropertiesPanel::addSliderRow(QGridLayout* grid, const QString& label, int min, int max, const QString& tip,
                                       QLabel** valueOut)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    auto* value = new QLabel(grid->parentWidget());
    t.setText(value, TextRole::Mono);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setToolTip(tip);
    auto* slider = new QSlider(Qt::Horizontal, grid->parentWidget());
    slider->setRange(min, max);
    slider->setStyle(t.controlStyle());
    slider->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(value, row, 1);
    grid->addWidget(slider, row + 1, 0, 1, 2);
    editors_.push_back(slider);
    *valueOut = value;
    return slider;
}

// The page for the Detect tool: the settings, the status line, Accept and Reset settings.
void PropertiesPanel::buildDetectPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    QWidget* page = makePage(&grid);

    thinSlider_ = addSliderRow(grid, tr("Thinnest wall"), 2, 40,
                               tr("Dark lines thinner than this are not walls. Raise it to drop thin inner walls."),
                               &thinValue_);
    thickSlider_ = addSliderRow(grid, tr("Thickest wall"), 10, 100,
                                tr("Dark areas thicker than this are not walls, for example filled blocks."),
                                &thickValue_);
    sensitivitySlider_ = addSliderRow(grid, tr("Sensitivity"), 0, 100,
                                      tr("Higher counts lighter grey as ink. Lower it for a plan with grey paper."),
                                      &sensitivityValue_);
    lengthSpin_ = addSpinRow(grid, tr("Shortest wall"), 0.05, 5.0, 0.05,
                             tr("Wall pieces shorter than this are dropped."));
    lengthSpin_->setDecimals(2);
    openingSpin_ = addSpinRow(grid, tr("Widest opening"), 0.0, 5.0, 0.05,
                              tr("A gap up to this wide is closed with wall and shown as an opening. 0 closes none."));
    openingSpin_->setDecimals(2);

    const auto addCheck = [&](const QString& text, const QString& tip) {
        auto* box = new QCheckBox(text, page);
        t.setText(box, TextRole::Body);
        box->setStyle(t.controlStyle());
        box->setToolTip(tip);
        grid->addWidget(box, grid->rowCount(), 1);
        editors_.push_back(box);
        return box;
    };
    roomsCheck_ = addCheck(tr("Propose rooms"), tr("Also propose a room for every closed area"));
    openingsCheck_ = addCheck(tr("Find openings"), tr("Find doors, windows and gaps in the walls and add them on Accept"));

    detectorLabel_ = new QLabel(tr("Detector"), page);
    t.setText(detectorLabel_, TextRole::Label);
    t.setRole(detectorLabel_, Role::Hint);
    detectorCombo_ = new QComboBox(page);
    t.setText(detectorCombo_, TextRole::Body);
    detectorCombo_->setStyle(t.controlStyle());
    detectorCombo_->setToolTip(tr("The way walls are found"));
    for (const plynth::Detector* detector : plynth::allDetectors()) {
        const QString id = QString::fromUtf8(detector->id().data(), static_cast<qsizetype>(detector->id().size()));
        const QString text = QString::fromUtf8(detector->name().data(), static_cast<qsizetype>(detector->name().size()));
        detectorCombo_->addItem(text, id);
        detectorCombo_->setItemData(detectorCombo_->count() - 1,
                                    QString::fromUtf8(detector->description().data(),
                                                      static_cast<qsizetype>(detector->description().size())),
                                    Qt::ToolTipRole);
    }
    const int detectorRow = grid->rowCount();
    grid->addWidget(detectorLabel_, detectorRow, 0, Qt::AlignVCenter);
    grid->addWidget(detectorCombo_, detectorRow, 1);
    detectorLabel_->setVisible(detectorCombo_->count() > 1);
    detectorCombo_->setVisible(detectorCombo_->count() > 1);
    editors_.push_back(detectorCombo_);

    detectStatus_ = new QLabel(page);
    detectStatus_->setTextFormat(Qt::PlainText);
    t.setText(detectStatus_, TextRole::Small);
    detectStatus_->setWordWrap(true);
    detectStatus_->setToolTip(tr("What detection found, or why it could not run"));
    grid->addWidget(detectStatus_, grid->rowCount(), 0, 1, 2);

    acceptButton_ = new QPushButton(tr("Accept"), page);
    acceptButton_->setDefault(true);
    acceptButton_->setToolTip(tr("Add the new walls, openings and rooms to the plan (Enter)"));
    resetButton_ = new QPushButton(tr("Reset settings"), page);
    resetButton_->setToolTip(tr("Put every detection setting back to its default"));
    editors_.push_back(resetButton_);
    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(t.unit() * 2);
    buttons->addWidget(acceptButton_);
    buttons->addWidget(resetButton_);
    grid->addLayout(buttons, grid->rowCount(), 0, 1, 2);
    symbolGroup_ = new SymbolGroup(controller_, controller_.detection().symbols(), grid, this);

    connect(thinSlider_, &QSlider::valueChanged, this, [this]() { detectSettingsEdited(thinSlider_); });
    connect(thickSlider_, &QSlider::valueChanged, this, [this]() { detectSettingsEdited(thickSlider_); });
    connect(sensitivitySlider_, &QSlider::valueChanged, this, [this]() { detectSettingsEdited(sensitivitySlider_); });
    connect(lengthSpin_, &QDoubleSpinBox::valueChanged, this, [this]() { detectSettingsEdited(lengthSpin_); });
    connect(openingSpin_, &QDoubleSpinBox::valueChanged, this, [this]() { detectSettingsEdited(openingSpin_); });
    connect(roomsCheck_, &QCheckBox::toggled, this, [this]() { detectSettingsEdited(roomsCheck_); });
    connect(openingsCheck_, &QCheckBox::toggled, this, [this]() { detectSettingsEdited(openingsCheck_); });
    connect(detectorCombo_, &QComboBox::activated, this, [this](int index) {
        if (!refreshing_)
            controller_.detection().setDetectorId(detectorCombo_->itemData(index).toString().toStdString());
    });
    connect(acceptButton_, &QPushButton::clicked, this, [this]() { controller_.detection().accept(); });
    connect(resetButton_, &QPushButton::clicked, this, [this]() { controller_.detection().resetParams(); });
    for (QDoubleSpinBox* spin : {lengthSpin_, openingSpin_}) {
        spin->installEventFilter(this);
        if (auto* edit = spin->findChild<QLineEdit*>())
            edit->installEventFilter(this);
    }
}

// Reads the widgets into settings and gives them to the session. Keeps the thinnest wall below the thickest.
void PropertiesPanel::detectSettingsEdited(const QObject* from)
{
    if (refreshing_)
        return;
    int thin = thinSlider_->value();
    int thick = thickSlider_->value();
    if (from == thinSlider_ && thin >= thick)
        thick = std::min(thickSlider_->maximum(), thin + 1);
    else if (from == thickSlider_ && thick <= thin)
        thin = std::max(thinSlider_->minimum(), thick - 1);
    plynth::DetectionParams params = controller_.detection().params();
    params.minThickness = thin / 100.0;
    params.maxThickness = thick / 100.0;
    params.sensitivity = sensitivitySlider_->value() / 100.0;
    params.minLength = lengthSpin_->value();
    params.maxOpeningWidth = openingSpin_->value();
    params.rooms = roomsCheck_->isChecked();
    params.openings = openingsCheck_->isChecked();
    controller_.detection().setParams(params);
}

// Fills the Detect page from the session.
void PropertiesPanel::refreshDetect()
{
    const Theme& t = Theme::instance();
    const DetectionSession& session = controller_.detection();
    const plynth::DetectionParams& params = session.params();
    const auto setSlider = [](QSlider* slider, int value) {
        if (slider->value() == value)
            return;
        const bool before = slider->blockSignals(true);
        slider->setValue(value);
        slider->blockSignals(before);
    };
    const auto setCheck = [](QCheckBox* box, bool on) {
        if (box->isChecked() == on)
            return;
        const bool before = box->blockSignals(true);
        box->setChecked(on);
        box->blockSignals(before);
    };
    setSlider(thinSlider_, qRound(params.minThickness * 100.0));
    setSlider(thickSlider_, qRound(params.maxThickness * 100.0));
    setSlider(sensitivitySlider_, qRound(params.sensitivity * 100.0));
    thinValue_->setText(QStringLiteral("%1 m").arg(params.minThickness, 0, 'f', 2));
    thickValue_->setText(QStringLiteral("%1 m").arg(params.maxThickness, 0, 'f', 2));
    sensitivityValue_->setText(QStringLiteral("%1 %").arg(qRound(params.sensitivity * 100.0)));
    setSpin(lengthSpin_, params.minLength);
    setSpin(openingSpin_, params.maxOpeningWidth);
    setCheck(roomsCheck_, params.rooms);
    setCheck(openingsCheck_, params.openings);
    const int detector = detectorCombo_->findData(fromCore(session.detectorId()));
    if (detector >= 0)
        detectorCombo_->setCurrentIndex(detector);

    detectStatus_->setText(session.statusText());
    t.setTone(detectStatus_, session.statusIsRefusal() ? Tone::Warning : Tone::Neutral);
    acceptButton_->setEnabled(session.canAccept() && !document_.isReadOnly());
    symbolGroup_->refresh(document_.isReadOnly());
}

// Fills the page for a selected room.
void PropertiesPanel::refreshRoom()
{
    const plynth::Floor* floor = controller_.floor();
    const std::string id = selection_.id().toStdString();
    const plynth::Room* room = nullptr;
    if (floor != nullptr)
        for (const plynth::Room& candidate : floor->rooms)
            if (candidate.id == id)
                room = &candidate;
    if (room == nullptr)
        return;
    roomId_->setText(fromCore(room->id));

    roomType_->clear();
    if (room->type.has_value() && plynth::findRoomType(*room->type) == nullptr)
        roomType_->addItem(fromCore(*room->type), fromCore(*room->type));
    for (const plynth::RoomType& type : plynth::roomTypes())
        roomType_->addItem(QString::fromUtf8(type.name.data(), static_cast<qsizetype>(type.name.size())),
                           QString::fromUtf8(type.id.data(), static_cast<qsizetype>(type.id.size())));
    roomType_->addItem(tr("No type yet"), QVariant());
    int current = roomType_->count() - 1;
    if (room->type.has_value())
        current = roomType_->findData(fromCore(*room->type));
    roomType_->setCurrentIndex(current);

    const plynth::RoomShape shape = plynth::roomShape(*floor, *room);
    roomArea_->setText(QStringLiteral("%1 m\u00B2").arg(shape.area, 0, 'f', 2));
    roomWalls_->setText(QString::number(room->walls.size()));
    setSpin(roomLevel_, room->levelOffset);
    {
        const QSignalBlocker blocker(roomOwnCeiling_);
        roomOwnCeiling_->setChecked(room->ceilingHeight.has_value());
    }
    roomCeiling_->setEnabled(room->ceilingHeight.has_value());
    setSpin(roomCeiling_, room->ceilingHeight.value_or(floor->ceilingHeight));
    {
        const QSignalBlocker boxBlocker(roomGallery_);
        const QSignalBlocker styleBlocker(roomGalleryStyle_);
        roomGallery_->setChecked(room->galleryRailing);
        int at = roomGalleryStyle_->findData(fromCore(room->galleryRailingStyle.value_or("glass")));
        if (at < 0)
            at = roomGalleryStyle_->findData(QStringLiteral("glass"));
        roomGalleryStyle_->setCurrentIndex(std::max(at, 0));
    }
    flatsGroup_->refreshRoom(*floor, *room);
    refreshMaterialRows(kRoomPage);
    furnishGroup_->refresh();
    roomLightPlan_->refresh();
    roomInteriorStyle_->refresh();
}

// Starts a folding section on the page and gives back the grid its rows go on. An advanced section starts folded.
QGridLayout* PropertiesPanel::addSection(QGridLayout* grid, const QString& title, bool advanced)
{
    return openSection(grid, title, advanced);
}

// Adds a row with a label and a material row that opens the picker for the target.
MaterialRow* PropertiesPanel::addMaterialRow(QGridLayout* grid, const QString& label, const QString& tip,
                                             const plynth::MaterialTarget& target)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    auto* row = new MaterialRow(grid->parentWidget());
    row->setToolTip(tip);
    const int index = grid->rowCount();
    grid->addWidget(name, index, 0, Qt::AlignVCenter);
    grid->addWidget(row, index, 1);
    editors_.push_back(row);
    MaterialSlot slot;
    slot.row = row;
    slot.target = target;
    slot.page = pages_->count() - 1;
    materialSlots_.push_back(slot);
    const size_t at = materialSlots_.size() - 1;
    connect(row, &QAbstractButton::clicked, this, [this, at]() { openPicker(at, QString()); });
    return row;
}

namespace {

// The target of a slot with the selected wall or room filled in.
plynth::MaterialTarget targetFor(const plynth::MaterialTarget& base, const QString& selected)
{
    plynth::MaterialTarget target = base;
    if (target.kind != plynth::MaterialTarget::Kind::Default)
        target.object = selected.toStdString();
    return target;
}

}

// Shows what each material row of a page names now, by core's rules, with the swatch from the catalog. A
// material the library lacks shows its id and "not in the library" in amber.
void PropertiesPanel::refreshMaterialRows(int page)
{
    for (const MaterialSlot& slot : materialSlots_) {
        if (slot.page != page)
            continue;
        const plynth::MaterialTarget target = targetFor(slot.target, selection_.id());
        const plynth::ResolvedMaterial resolved = resolveMaterial(target);
        QString note;
        switch (resolved.origin) {
        case plynth::MaterialOrigin::Wall:
            note = tr("set on this wall");
            break;
        case plynth::MaterialOrigin::Room:
            note = target.kind == plynth::MaterialTarget::Kind::Room ? tr("set on this room") : tr("from the room");
            break;
        case plynth::MaterialOrigin::Default:
            note = tr("project default");
            break;
        case plynth::MaterialOrigin::None:
            note = tr("neutral look");
            break;
        case plynth::MaterialOrigin::Stair:
            note = tr("set on this stair");
            break;
        case plynth::MaterialOrigin::Roof:
            note = tr("set on this roof section");
            break;
        case plynth::MaterialOrigin::Deck:
            note = tr("set on this deck");
            break;
        }
        if (target.kind == plynth::MaterialTarget::Kind::Default)
            note.clear();
        setRowMaterial(slot.row, resolved.material, note);
    }
}

// Shows a material on a row with its swatch from the catalog, "No material" without one, and "not in the library"
// in amber for one the library lacks.
void PropertiesPanel::setRowMaterial(MaterialRow* row, const std::optional<std::string>& material, const QString& note)
{
    const Theme& t = Theme::instance();
    plynth::MaterialCatalog* catalog = controller_.library() ? controller_.library()->materialCatalog() : nullptr;
    if (!material.has_value()) {
        row->setContent(QPixmap(), tr("No material"), note, QString());
        return;
    }
    const std::optional<plynth::MaterialRecord> record = catalog ? catalog->material(*material) : std::nullopt;
    const QString name = fromCore(plynth::materialDisplayName(catalog, *material));
    if (catalog == nullptr) {
        row->setNoLibrary(name);
        return;
    }
    if (!record) {
        row->setContent(QPixmap(), name, QString(), tr("not in the library"));
        row->setToolTip(tr("The id is %1.").arg(fromCore(*material)));
        return;
    }
    QPixmap swatch;
    if (record->state != plynth::MaterialState::Broken && record->thumbnail == plynth::ThumbnailState::Ok)
        swatch = AssetPreview::loadPixmap(QString::fromStdWString(record->thumbFile.wstring()), t.materialSwatch(),
                                          devicePixelRatioF());
    const QString warning = record->state == plynth::MaterialState::Broken ? tr("broken") : QString();
    row->setContent(swatch, fromCore(record->name), note, warning);
}

// Shows a resolved material in a row, the way setRowMaterial does.
void PropertiesPanel::showMaterialOn(MaterialRow* row, const plynth::ResolvedMaterial& resolved, const QString& note)
{
    setRowMaterial(row, resolved.material, note);
}

// Shows the material a site element or the foundation band names itself, or the project default of its surface.
void PropertiesPanel::showOwnMaterial(MaterialRow* row, const std::optional<std::string>& own, plynth::Surface fallback)
{
    if (own.has_value()) {
        setRowMaterial(row, own, tr("set here"));
        return;
    }
    plynth::MaterialTarget target;
    target.kind = plynth::MaterialTarget::Kind::Default;
    target.surface = fallback;
    setRowMaterial(row, resolveMaterial(target).material, tr("project default"));
}

// Opens the picker beside a row for a material a group sets itself, and hands the choice to done.
void PropertiesPanel::pickOwnMaterial(QWidget* row, const std::optional<std::string>& current,
                                      std::function<void(const std::optional<std::string>&)> done)
{
    LibraryHost* host = controller_.library();
    if (host == nullptr)
        return;
    if (!host->materialCatalog()) {
        controller_.showMessage(LibraryHost::noLibraryReason());
        return;
    }
    pickGeneratorParam_.clear();
    pickOwn_ = std::move(done);
    const QPoint anchor(mapTo(window(), QPoint(0, 0)).x(), row->mapTo(window(), QPoint(0, 0)).y());
    ensurePicker()->openAt(anchor, tr("Use the default"), current ? fromCore(*current) : QString());
}

// The hooks the site and foundation groups use to show and pick their own materials.
MaterialHooks PropertiesPanel::materialHooks()
{
    MaterialHooks hooks;
    hooks.show = [this](MaterialRow* row, const std::optional<std::string>& own, plynth::Surface fallback) {
        showOwnMaterial(row, own, fallback);
    };
    hooks.pick = [this](QWidget* row, const std::optional<std::string>& current,
                        std::function<void(const std::optional<std::string>&)> done) {
        pickOwnMaterial(row, current, std::move(done));
    };
    return hooks;
}

// The page for a selected site element or the ground: the Site group with its rows, material and problems.
void PropertiesPanel::buildSitePage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    siteGroup_ = new SiteGroup(document_, controller_, selection_, grid, materialHooks(), this);
    for (QWidget* editor : siteGroup_->editors())
        editors_.push_back(editor);
}

// Makes the material picker the first time it is needed.
MaterialPicker* PropertiesPanel::ensurePicker()
{
    if (picker_ == nullptr) {
        picker_ = new MaterialPicker(*controller_.library(), window());
        connect(picker_, &MaterialPicker::materialChosen, this, [this](const QString& id) {
            if (pickDormer_ != 0)
                applyDormerMaterial(pickDormer_ == 2, id.toStdString());
            else if (pickOwn_)
                pickOwn_(id.toStdString());
            else if (!pickGeneratorParam_.empty())
                editGeneratorParam(pickGeneratorParam_, plynth::GeneratorValue{id.toStdString()});
            else
                applyMaterial(pickTarget_, id.toStdString());
        });
        connect(picker_, &MaterialPicker::cleared, this, [this]() {
            if (pickDormer_ != 0)
                applyDormerMaterial(pickDormer_ == 2, std::nullopt);
            else if (pickOwn_)
                pickOwn_(std::nullopt);
            else if (!pickGeneratorParam_.empty())
                editGeneratorParam(pickGeneratorParam_, plynth::GeneratorValue{std::string()});
            else
                applyMaterial(pickTarget_, std::nullopt);
        });
    }
    return picker_;
}

// Opens the picker beside a row, with the row's material marked and the first row set to clear it.
void PropertiesPanel::openPicker(size_t slotIndex, const QString& hoverMaterial)
{
    LibraryHost* host = controller_.library();
    if (host == nullptr || slotIndex >= materialSlots_.size())
        return;
    if (!host->materialCatalog()) {
        controller_.showMessage(LibraryHost::noLibraryReason());
        return;
    }
    const MaterialSlot& slot = materialSlots_[slotIndex];
    pickTarget_ = targetFor(slot.target, selection_.id());
    pickGeneratorParam_.clear();
    pickDormer_ = 0;
    pickOwn_ = nullptr;
    ensurePicker();
    const plynth::ResolvedMaterial resolved = resolveMaterial(pickTarget_);
    const bool isDefault = pickTarget_.kind == plynth::MaterialTarget::Kind::Default;
    // The picker opens beside the whole panel, so the row labels stay readable.
    const QPoint anchor(mapTo(window(), QPoint(0, 0)).x(), slot.row->mapTo(window(), QPoint(0, 0)).y());
    picker_->openAt(anchor, isDefault ? tr("No material") : tr("Use the default"),
                    resolved.material ? fromCore(*resolved.material) : QString());
    if (!hoverMaterial.isEmpty())
        picker_->hoverMaterial(hoverMaterial);
}

// Checks the material with the library, then runs the command for the target. Nothing changes on a refusal.
void PropertiesPanel::applyMaterial(const plynth::MaterialTarget& target, const std::optional<std::string>& material)
{
    LibraryHost* host = controller_.library();
    if (material.has_value()) {
        if (host == nullptr || host->materialCatalog() == nullptr) {
            controller_.showMessage(tr("There is no library with materials."));
            return;
        }
        const plynth::MaterialForUse use = plynth::materialForUse(*host->materialCatalog(), *material);
        if (!use.status.ok()) {
            controller_.showMessage(fromCore(use.status.message));
            return;
        }
    }
    std::unique_ptr<plynth::Command> command;
    switch (target.kind) {
    case plynth::MaterialTarget::Kind::Wall:
        command = std::make_unique<plynth::SetWallMaterialCommand>(target.object, target.wallFace, material);
        break;
    case plynth::MaterialTarget::Kind::Room:
        command = std::make_unique<plynth::SetRoomMaterialCommand>(target.object, target.roomSurface, material);
        break;
    case plynth::MaterialTarget::Kind::Default:
        command = std::make_unique<plynth::SetDefaultMaterialCommand>(target.surface, material);
        break;
    case plynth::MaterialTarget::Kind::Stair:
        editStair([&material](plynth::Stair& stair) { stair.material = material; });
        return;
    case plynth::MaterialTarget::Kind::Roof:
        editRoofSection([&material](plynth::RoofSettings&, std::optional<std::string>& covering) { covering = material; });
        return;
    case plynth::MaterialTarget::Kind::Deck:
    case plynth::MaterialTarget::Kind::DeckSkirt:
        command = plynth::makeMaterialCommand(document_.plan(), target, material);
        if (command == nullptr)
            return;
        break;
    }
    controller_.run(std::move(command));
}

// For checks only: selects the wall or room a target names, or nothing for a default, and opens the picker.
bool PropertiesPanel::openMaterialPicker(const QString& text, const QString& hoverMaterial, const QString& pickMaterial)
{
    const plynth::MaterialTargetParse parsed = plynth::parseMaterialTarget(document_.plan(), text.toStdString());
    if (!parsed.status.ok())
        return false;
    const plynth::MaterialTarget& target = parsed.target;
    switch (target.kind) {
    case plynth::MaterialTarget::Kind::Wall:
        selection_.set(SelectionKind::Wall, fromCore(target.object));
        break;
    case plynth::MaterialTarget::Kind::Room:
        selection_.set(SelectionKind::Room, fromCore(target.object));
        break;
    case plynth::MaterialTarget::Kind::Stair:
        selection_.set(SelectionKind::Stair, fromCore(target.object));
        break;
    case plynth::MaterialTarget::Kind::Deck:
    case plynth::MaterialTarget::Kind::DeckSkirt:
        selection_.set(SelectionKind::Deck, fromCore(target.object));
        break;
    case plynth::MaterialTarget::Kind::Roof:
        selection_.clear();
        for (const plynth::RoofSection& entry : document_.plan().roofSections) {
            if (entry.id != target.object)
                continue;
            for (const plynth::RoofArea& area : plynth::roofAreasOf(document_.plan(), entry.floor))
                if (area.section == entry.id)
                    selection_.set(SelectionKind::RoofSection,
                                   fromCore(entry.floor) + QLatin1Char(':') + QString::number(area.index));
        }
        break;
    case plynth::MaterialTarget::Kind::Default:
        selection_.clear();
        break;
    }
    setView(target.kind == plynth::MaterialTarget::Kind::Default ? View::Project : View::Selection);
    refresh();
    for (size_t i = 0; i < materialSlots_.size(); ++i) {
        const plynth::MaterialTarget& own = materialSlots_[i].target;
        const bool same = own.kind == target.kind &&
                          (target.kind == plynth::MaterialTarget::Kind::Wall   ? own.wallFace == target.wallFace
                           : target.kind == plynth::MaterialTarget::Kind::Room ? own.roomSurface == target.roomSurface
                           : target.kind == plynth::MaterialTarget::Kind::Stair || target.kind == plynth::MaterialTarget::Kind::Roof ||
                                     target.kind == plynth::MaterialTarget::Kind::Deck ||
                                     target.kind == plynth::MaterialTarget::Kind::DeckSkirt
                               ? true
                                                                               : own.surface == target.surface);
        if (same && materialSlots_[i].page == pages_->currentIndex()) {
            openPicker(i, hoverMaterial);
            if (!pickMaterial.isEmpty() && picker_ != nullptr)
                picker_->choose(pickMaterial);
            return true;
        }
    }
    return false;
}

// Gives the thickness box a new merge key each time it gets focus, so one visit is one undo step.
bool PropertiesPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Wheel) {
        auto* box = qobject_cast<QWidget*>(watched);
        const bool isBox = qobject_cast<QAbstractSpinBox*>(watched) != nullptr || qobject_cast<QComboBox*>(watched) != nullptr ||
                           qobject_cast<QSlider*>(watched) != nullptr;
        if (isBox && box != nullptr && !box->hasFocus() && !box->isAncestorOf(QApplication::focusWidget())) {
            QCoreApplication::sendEvent(scroll_->verticalScrollBar(), event);
            return true;
        }
    }
    if (event->type() == QEvent::FocusIn)
        for (QDoubleSpinBox* spin : keyedSpins_)
            if (watched == spin || watched->parent() == spin)
                focusKey_ = controller_.nextMergeKey();
    if (event->type() == QEvent::FocusIn)
        for (const GeneratorRow& row : genRows_)
            if (watched == row.editor || watched->parent() == row.editor)
                genFocusKey_ = controller_.nextMergeKey();
    if (event->type() == QEvent::ShortcutOverride) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        const bool inSpin = qobject_cast<QAbstractSpinBox*>(watched) != nullptr ||
                            qobject_cast<QAbstractSpinBox*>(watched->parent()) != nullptr;
        if (inSpin && (key == Qt::Key_Return || key == Qt::Key_Enter))
            event->accept();
        // Letters belong to type-ahead in a combo box, not to the tool shortcuts.
        const QString typed = static_cast<QKeyEvent*>(event)->text();
        if (qobject_cast<QComboBox*>(watched) != nullptr && !typed.isEmpty() && typed.at(0).isLetterOrNumber())
            event->accept();
    }
    return QWidget::eventFilter(watched, event);
}

// Sets a spin box without sending its signals, and without touching it when it already shows the value.
void PropertiesPanel::setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const bool before = spin->blockSignals(true);
    spin->setValue(value);
    spin->blockSignals(before);
}

// Shows the page for the current selection and fills it from the document.
void PropertiesPanel::refresh()
{
    refreshing_ = true;
    const bool readOnly = document_.isReadOnly();
    int page = kNothingPage;
    const bool detecting = controller_.active() == ToolId::Detect;
    if (detecting) {
        page = kDetectPage;
        refreshDetect();
    }
    const bool placing = controller_.active() == ToolId::Opening;
    if (placing) {
        page = kOpeningToolPage;
        refreshOpeningTool();
    }
    switch (detecting || placing ? SelectionKind::None : selection_.kind()) {
    case SelectionKind::Point:
        page = kPointPage;
        refreshPoint();
        break;
    case SelectionKind::Wall:
        page = kWallPage;
        refreshWall();
        wallBandsGroup_->refresh();
        frameAssets_->refresh();
        curtainWallGroup_->refresh();
        wallFinishGroup_->refresh();
        wallUvGroup_->refresh();
        wallDecalGroup_->refresh();
        break;
    case SelectionKind::Room:
        page = kRoomPage;
        refreshRoom();
        roomUvGroup_->refresh();
        roomDecalGroup_->refresh();
        interiorGroup_->refresh();
        falseCeilingAssets_->refresh();
        break;
    case SelectionKind::Opening:
        page = kOpeningPage;
        refreshOpening();
        frameGroup_->refresh();
        surroundAssets_->refresh();
        break;
    case SelectionKind::Item:
        page = kItemPage;
        refreshItem();
        itemLookGroup_->refresh();
        break;
    case SelectionKind::Stair:
        page = kStairPage;
        refreshStair();
        break;
    case SelectionKind::Light:
        page = kLightPage;
        refreshLight();
        break;
    case SelectionKind::Canopy:
        page = kCanopyPage;
        canopyGroup_->refresh();
        canopyShape_->refresh();
        canopyRafterAssets_->refresh();
        break;
    case SelectionKind::LightStrip:
        page = kLightStripPage;
        refreshLightStrip();
        break;
    case SelectionKind::Deck:
        page = kDeckPage;
        refreshDeck();
        break;
    case SelectionKind::Railing:
        page = kRailingPage;
        railingGroup_->refresh();
        break;
    case SelectionKind::SlatScreen:
        page = kSlatScreenPage;
        slatScreenGroup_->refresh();
        break;
    case SelectionKind::Pergola:
        page = kPergolaPage;
        pergolaGroup_->refresh();
        pergolaAssets_->refresh();
        break;
    case SelectionKind::Column:
        page = kColumnPage;
        columnGroup_->refresh();
        columnAssets_->refresh();
        break;
    case SelectionKind::Awning:
        page = kAwningPage;
        awningGroup_->refresh();
        awningAssets_->refresh();
        break;
    case SelectionKind::Band:
        page = kBandPage;
        bandGroup_->refresh();
        bandAssets_->refresh();
        break;
    case SelectionKind::BayWindow:
        page = kBayWindowPage;
        bayWindowGroup_->refresh();
        break;
    case SelectionKind::FloorVoid:
        page = kFloorVoidPage;
        floorVoidGroup_->refresh();
        floorVoidAssets_->refresh();
        break;
    case SelectionKind::FixtureSet:
        page = kFixtureSetPage;
        fixtureSetGroup_->refresh();
        fixtureAssets_->refresh();
        break;
    case SelectionKind::Shell:
        page = kShellPage;
        shellGroup_->refresh();
        break;
    case SelectionKind::Dormer:
        page = kDormerPage;
        refreshDormer();
        break;
    case SelectionKind::Site:
        page = kSitePage;
        siteGroup_->refresh();
        break;
    case SelectionKind::Cladding:
        if (claddingPage_->refresh())
            page = kCladdingPage;
        break;
    case SelectionKind::RoofSection:
        if (selectedRoof()) {
            page = kRoofPage;
            refreshRoof();
        }
        break;
    default:
        break;
    }
    const bool many = !detecting && !placing && selection_.isMany();
    if (many) {
        page = multiPage_;
        multi_->refresh();
    }

    // A new pick on the plan, or a tool with its own settings, turns the panel to the Selection view. A light well
    // has its rows on the Floor page.
    const bool wallTool = controller_.active() == ToolId::Wall && selection_.isEmpty();
    const bool furnitureTool = controller_.active() == ToolId::Furniture && selection_.isEmpty();
    const QString followKey = QString::number(static_cast<int>(selection_.kind())) + QLatin1Char(':') + selection_.id() +
                              QLatin1Char(':') + QString::number(static_cast<int>(controller_.active())) + QLatin1Char(':') +
                              QString::number(selection_.count());
    bool viewMoved = false;
    if (followKey != followKey_) {
        followKey_ = followKey;
        std::optional<View> follow;
        if (selection_.kind() == SelectionKind::LightWell)
            follow = View::Floor;
        else if (page != kNothingPage || wallTool || furnitureTool)
            follow = View::Selection;
        if (follow && *follow != view_) {
            view_ = *follow;
            viewMoved = true;
        }
    }
    switch (view_) {
    case View::Selection:
        if (page == kNothingPage)
            page = wallTool ? wallToolPage_ : furnitureTool ? furnitureToolPage_ : emptyPage_;
        break;
    case View::Project:
        page = kNothingPage;
        break;
    case View::Floor:
        page = floorPage_;
        break;
    }
    if (page == kNothingPage || page == floorPage_ || page == wallToolPage_)
        refreshNothing();
    if (page == furnitureToolPage_)
        furnitureMode_->setCurrentIndex(std::max(0, furnitureMode_->findData(static_cast<int>(controller_.furnitureMount()))));

    pages_->setCurrentIndex(page);
    pages_->updateGeometry();
    updateHeader(page);
    // The inspector asks for the width the shown page needs, but never more than it has now: only a drag makes it
    // wider, so a selection never widens the window (issue 196). What does not fit scrolls.
    const auto fit = [this]() {
        const int room = std::max(scroll_->width(), Theme::instance().inspectorMinWidth() - 2 * Theme::instance().panelPadding());
        scroll_->setMinimumWidth(std::min(paneNeededWidth(scroll_), room));
    };
    fit();
    QTimer::singleShot(0, scroll_, fit);
    deleteRow_->setVisible(view_ == View::Selection && !selection_.isEmpty() && !many &&
                           selection_.kind() != SelectionKind::RoofSection && !detecting && !placing);
    for (QWidget* editor : editors_)
        editor->setEnabled(!readOnly);
    wallHeight_->setEnabled(!readOnly && wallOwnHeight_->isChecked());
    wallBeam_->setEnabled(!readOnly && wallKind_->currentData().toString() == QLatin1String("open"));
    refreshing_ = false;
    if (viewMoved)
        emit viewChanged(view_);
}

// Shows the selection, the project or the floor, and fills it.
void PropertiesPanel::setView(View view)
{
    if (view == view_)
        return;
    view_ = view;
    refresh();
    scroll_->verticalScrollBar()->setValue(0);
    emit viewChanged(view_);
}

// Names what the shown page is about above it: the kind of what is selected with its name, the tool in use or the
// shown floor. The id is only in the tooltip. The Project view and the empty page need no title.
void PropertiesPanel::updateHeader(int page)
{
    QString title;
    QString name;
    QString id;
    if (page == floorPage_) {
        if (const plynth::Floor* floor = controller_.floor()) {
            title = fromCore(plynth::floorDisplayName(document_.plan(), *floor));
            id = fromCore(floor->id);
        }
    } else if (page == multiPage_) {
        title = tr("%1 objects selected").arg(selection_.count());
    } else if (page == furnitureToolPage_) {
        title = tr("Place furniture");
    } else if (page == wallToolPage_) {
        title = tr("New walls");
    } else if (page == kDetectPage) {
        title = tr("Detect walls");
    } else if (page == kOpeningToolPage) {
        title = tr("New openings");
    } else if (page != kNothingPage && page != emptyPage_) {
        static const std::pair<int, const char*> names[] = {
            {kPointPage, "Point"},          {kWallPage, "Wall"},           {kRoomPage, "Room"},
            {kOpeningPage, "Opening"},      {kItemPage, "Item"},           {kStairPage, "Stair"},
            {kRoofPage, "Roof section"},    {kLightPage, "Light"},         {kCanopyPage, "Canopy"},
            {kLightStripPage, "Light strip"}, {kDeckPage, "Deck"},         {kRailingPage, "Railing"},
            {kDormerPage, "Dormer"},        {kSitePage, "Site element"},   {kCladdingPage, "Cladding"},
            {kSlatScreenPage, "Slat screen"}, {kColumnPage, "Column"},     {kAwningPage, "Awning"},
            {kBandPage, "Band"},            {kPergolaPage, "Pergola"},     {kBayWindowPage, "Bay window"},
            {kFloorVoidPage, "Floor void"}, {kFixtureSetPage, "Fixture set"}, {kShellPage, "Shell"},
        };
        for (const auto& [index, name] : names)
            if (index == page)
                title = tr(name);
        id = selection_.id();
        if (!id.isEmpty())
            if (const std::optional<plynth::ObjectRef> found = plynth::findObject(document_.plan(), id.toStdString()))
                name = fromCore(plynth::objectLabel(document_.plan(), *found));
        if (name == title)
            name.clear();
    }
    const QString idTip = id.isEmpty() ? QString() : tr("The id is %1. The build and the command line use it.").arg(id);
    title_->setText(title);
    title_->setToolTip(idTip.isEmpty() ? title : tr("%1. %2").arg(title, idTip));
    titleId_->setText(name);
    titleId_->setToolTip(idTip);
    titleId_->setVisible(!name.isEmpty());
    header_->setVisible(!title.isEmpty());
}

// Lists the roof entries that govern no section, each with a Remove button that runs RemoveRoofSectionCommand.
void PropertiesPanel::refreshUnusedRoofEntries()
{
    const Theme& t = Theme::instance();
    auto* layout = static_cast<QVBoxLayout*>(unusedRoofBox_->layout());
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    const plynth::Plan& plan = document_.plan();
    const std::vector<plynth::Id> unused = plynth::unusedRoofSections(plan);
    unusedRoofBox_->setVisible(!unused.empty());
    if (unused.empty())
        return;
    auto* title = new QLabel(tr("Unused roof entries"), unusedRoofBox_);
    t.setText(title, TextRole::Caption);
    t.setRole(title, Role::Hint);
    title->setToolTip(tr("Settings kept for a roof section that no longer exists at that spot. Remove them to clear the warning."));
    layout->addWidget(title);
    for (const plynth::Id& id : unused) {
        const plynth::RoofSection* entry = nullptr;
        for (const plynth::RoofSection& candidate : plan.roofSections)
            if (candidate.id == id)
                entry = &candidate;
        if (entry == nullptr)
            continue;
        auto* row = new QWidget(unusedRoofBox_);
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        auto* text = new QLabel(row);
        text->setTextFormat(Qt::PlainText);
        text->setText(fromCore(entry->id) + QStringLiteral("  ") + fromCore(entry->floor) +
                      QStringLiteral(" (%1, %2)").arg(entry->x, 0, 'f', 2).arg(entry->y, 0, 'f', 2));
        t.setText(text, TextRole::Mono);
        text->setToolTip(tr("A roof entry on this floor whose spot holds no roof section"));
        rowLayout->addWidget(text, 1);
        auto* remove = new QPushButton(tr("Remove"), row);
        remove->setToolTip(tr("Remove this unused roof entry. Undo brings it back."));
        Theme::setRole(remove, Role::Danger);
        remove->setEnabled(!document_.isReadOnly());
        rowLayout->addWidget(remove);
        connect(remove, &QPushButton::clicked, this, [this, id]() {
            if (!refreshing_)
                controller_.run(std::make_unique<plynth::RemoveRoofSectionCommand>(id));
        });
        layout->addWidget(row);
    }
}

// Fills the Project page, the Floor page and the Wall tool page.
void PropertiesPanel::refreshNothing()
{
    setSpin(wallCentreSpin_, document_.project().settings.defaults.wallItemCentre);
    const plynth::Plan& plan = document_.plan();
    if (plan.scale.pixelsPerMetre.has_value()) {
        scaleValue_->setText(tr("%1 px per m").arg(*plan.scale.pixelsPerMetre, 0, 'f', 1));
        scaleHint_->setText(QString());
    } else {
        scaleValue_->setText(tr("Not set"));
        scaleHint_->setText(plynth::viewPixelsPerMetre(plan).has_value()
                                ? tr("No plan image. The plan is drawn at %1 px per m.")
                                      .arg(plynth::kBlankSheetPixelsPerMetre, 0, 'f', 0)
                                : tr("Use the Scale tool (S)"));
    }
    scaleHint_->setVisible(!scaleHint_->text().isEmpty());
    setSpin(gridSpin_, document_.project().settings.gridSize);
    const plynth::Floor* floor = controller_.floor();
    const bool otherFloor = floor != nullptr && floor->id != shownFloorId_;
    if (floor != nullptr)
        shownFloorId_ = floor->id;
    if (otherFloor) {
        // Text typed for the floor that was shown must not be committed to this one when focus leaves.
        floorName_->setText(fromCore(floor->name));
        for (QDoubleSpinBox* spin : {ceilingSpin_, slabSpin_, offsetX_, offsetY_}) {
            const double now = spin->value();
            const bool before = spin->blockSignals(true);
            spin->setValue(now == spin->minimum() ? now + spin->singleStep() : now - spin->singleStep());
            spin->setValue(now);
            spin->blockSignals(before);
        }
    }
    setSpin(ceilingSpin_, floor ? floor->ceilingHeight : 0.0);
    setSpin(slabSpin_, floor ? floor->slabThickness : plynth::kDefaultSlabThickness);
    {
        const QSignalBlocker blocker(stepsAtDoors_);
        stepsAtDoors_->setChecked(floor ? floor->stepsAtDoors : true);
    }
    setSpin(offsetX_, floor ? floor->imageOffset.x : 0.0);
    setSpin(offsetY_, floor ? floor->imageOffset.y : 0.0);
    if (floor != nullptr && !floorName_->hasFocus())
        floorName_->setText(fromCore(floor->name));
    {
        const plynth::Plan& plan = document_.plan();
        const std::vector<double> levels = plynth::floorElevations(plan);
        std::optional<std::size_t> index;
        for (std::size_t i = 0; floor != nullptr && i < plan.floors.size(); ++i)
            if (plan.floors[i].id == floor->id)
                index = i;
        const bool ground = floor != nullptr && plynth::groundLevelFloor(plan).id == floor->id;
        const double level = index && *index < levels.size() ? levels[*index] : 0.0;
        const QString metres = tr("%1 m").arg(std::abs(level) < 0.0005 ? 0.0 : level, 0, 'f', 2);
        floorLevel_->setText(ground ? tr("%1, ground level").arg(metres)
                             : level < 0.0 ? tr("%1, below ground").arg(metres)
                                           : metres);
        const QSignalBlocker blocker(groundFloor_);
        groundFloor_->setChecked(ground);
        // Turning it off on the lowest floor would change nothing: that floor is at ground level anyway.
        const bool lowest = index && *index == 0;
        groundFloor_->setEnabled(floor != nullptr && !document_.isReadOnly() && !(ground && lowest));
        QStringList problems;
        if (floor != nullptr)
            for (const plynth::BuildProblem& problem : plynth::floorProblems(plan, *floor))
                problems << fromCore(problem.message);
        floorProblems_->setText(problems.join(QLatin1Char('\n')));
        for (QWidget* row : floorProblemRows_)
            row->setVisible(!problems.isEmpty());
    }
    floorImage_->setText(floor != nullptr && floor->image.has_value() ? fromCore(*floor->image) : tr("None"));
    floorImage_->setToolTip(plainToolTip(tr("The plan image of this floor: %1").arg(floorImage_->text())));
    pointCount_->setText(QString::number(floor ? floor->points.size() : 0));
    wallCount_->setText(QString::number(floor ? floor->walls.size() : 0));
    roomCount_->setText(QString::number(floor ? floor->rooms.size() : 0));
    fillRoofEditor(roofDefault_, document_.plan().roof);
    refreshUnusedRoofEntries();
    trimGroup_->refresh();
    detailsGroup_->refresh();
    detailAssets_->refresh();
    variationGroup_->refresh();
    lightingGroup_->refresh();
    buildingLightPlan_->refresh();
    lookGroup_->refresh();
    foundationGroup_->refresh();
    stairCoreGroup_->refresh();
    belowGroundGroup_->refresh();
    lightWellAssets_->refresh();
    ruinGroup_->refresh();
    buildingInteriorStyle_->refresh();
    flatsGroup_->refresh();
    roofShapeDefault_->refresh();
    defaultRafterAssets_->refresh();
    setSpin(newWallSpin_, controller_.newWallThickness());
    refreshMaterialRows(kNothingPage);
}

// Fills the page for a selected point.
void PropertiesPanel::refreshPoint()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Point* point = floor ? plynth::findPoint(*floor, selection_.id().toStdString()) : nullptr;
    if (point == nullptr)
        return;
    pointId_->setText(fromCore(point->id));
    setSpin(pointX_, point->x);
    setSpin(pointY_, point->y);
    QStringList walls;
    for (const plynth::Wall& wall : floor->walls)
        if (wall.from == point->id || wall.to == point->id)
            walls << fromCore(wall.id);
    pointWalls_->setText(walls.isEmpty() ? tr("None") : QString::number(walls.size()));
    pointWalls_->setToolTip(walls.isEmpty() ? tr("The walls that end at this point")
                                            : tr("The walls that end at this point: %1").arg(walls.join(QStringLiteral(", "))));
    setSpin(cornerRadius_, point->cornerRadius);
    const plynth::CornerRounding rounding = plynth::cornerRounding(*floor, *point);
    QString note;
    if (point->cornerRadius > 0.0 && !rounding.rounded)
        note = tr("Not rounded: needs exactly two straight walls");
    else if (rounding.rounded && std::abs(rounding.radius - point->cornerRadius) > 1e-6)
        note = tr("Rounded at %1 m").arg(rounding.radius, 0, 'f', 2);
    cornerNote_->setText(note);
    cornerNote_->setVisible(!note.isEmpty());
}

// Fills the page for a selected wall.
void PropertiesPanel::refreshWall()
{
    const plynth::Floor* floor = controller_.floor();
    const std::string id = selection_.id().toStdString();
    const plynth::Wall* wall = nullptr;
    if (floor != nullptr)
        for (const plynth::Wall& candidate : floor->walls)
            if (candidate.id == id)
                wall = &candidate;
    if (wall == nullptr)
        return;
    wallId_->setText(fromCore(wall->id));
    wallFrom_->setText(pointText(*floor, wall->from));
    wallFrom_->setToolTip(tr("The point the wall starts at. Its id is %1.").arg(fromCore(wall->from)));
    wallTo_->setText(pointText(*floor, wall->to));
    wallTo_->setToolTip(tr("The point the wall ends at. Its id is %1.").arg(fromCore(wall->to)));
    wallLength_->setText(tr("%1 m").arg(plynth::wallLength(*floor, *wall), 0, 'f', 3));
    setSpin(wallThickness_, wall->thickness);
    setSpin(wallBend_, wall->bulge);
    setSpin(wallLean_, wall->lean);
    setSpin(wallBatter_, wall->batter);
    {
        const bool before = wallOwnHeight_->blockSignals(true);
        wallOwnHeight_->setChecked(wall->height.has_value());
        wallOwnHeight_->blockSignals(before);
    }
    setSpin(wallHeight_, plynth::wallHeight(*floor, *wall));
    int openings = 0;
    for (const plynth::Opening& opening : floor->openings)
        if (opening.wall == wall->id)
            ++openings;
    wallOpenings_->setText(QString::number(openings));
    {
        const QSignalBlocker blocker(wallKind_);
        const std::string_view kindName = plynth::wallKindName(wall->kind);
        wallKind_->setCurrentIndex(
            std::max(0, wallKind_->findData(QString::fromLatin1(kindName.data(), static_cast<qsizetype>(kindName.size())))));
    }
    setSpin(wallBeam_, wall->beam.value_or(0.0));
    wallBeam_->setEnabled(!document_.isReadOnly() && wall->kind == plynth::WallKind::Open);
    refreshMaterialRows(kWallPage);
    claddingList_->refresh(*wall);
    straightenButton_->setEnabled(!document_.isReadOnly() && std::abs(wall->bulge) >= plynth::kMinBulge);
}

// Adds a row with a combo box and a muted label.
QComboBox* PropertiesPanel::addComboRow(QGridLayout* grid, const QString& label, const QString& tip,
                                        QLabel** labelOut)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(label, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    auto* combo = new QComboBox(grid->parentWidget());
    t.setText(combo, TextRole::Body);
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(combo, row, 1);
    editors_.push_back(combo);
    if (labelOut != nullptr)
        *labelOut = name;
    return combo;
}

// Fills a combo with the registered opening shapes. A shape id that is not registered stays listed so the
// opening keeps showing it.
void PropertiesPanel::fillShapeCombo(QComboBox* combo, const std::string& current)
{
    combo->clear();
    bool found = false;
    for (const plynth::OpeningShape* shape : plynth::allOpeningShapes()) {
        const std::string id(shape->id());
        combo->addItem(fromCore(std::string(shape->name())), fromCore(id));
        found = found || id == current;
    }
    if (!found && !current.empty())
        combo->addItem(fromCore(current), fromCore(current));
    combo->setCurrentIndex(std::max(0, combo->findData(fromCore(current))));
}

namespace {

// Adds the three opening types to a combo.
void fillTypeCombo(QComboBox* combo)
{
    combo->addItem(QObject::tr("Door"), static_cast<int>(plynth::OpeningType::Door));
    combo->addItem(QObject::tr("Window"), static_cast<int>(plynth::OpeningType::Window));
    combo->addItem(QObject::tr("Plain opening"), static_cast<int>(plynth::OpeningType::Plain));
}

// Adds the two hinge ends to a combo.
void fillHingeCombo(QComboBox* combo)
{
    combo->addItem(QObject::tr("Start of wall"), static_cast<int>(plynth::HingeEnd::Start));
    combo->addItem(QObject::tr("End of wall"), static_cast<int>(plynth::HingeEnd::End));
}

// Adds the two swing sides to a combo.
void fillSwingCombo(QComboBox* combo)
{
    combo->addItem(QObject::tr("Left"), static_cast<int>(plynth::WallSide::Left));
    combo->addItem(QObject::tr("Right"), static_cast<int>(plynth::WallSide::Right));
}

QString hingeTip()
{
    return QObject::tr("Which end of the wall the door hangs from, between the first and second point of the wall");
}

QString swingTip()
{
    return QObject::tr("Which side of the wall the door opens toward, looking from the first point of the wall to its second");
}

}

// The page for a selected opening: id, wall, type, shape, door hinge and swing, place, size and fit.
void PropertiesPanel::buildOpeningPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    makePage(&grid);
    openingId_ = addLabelRow(grid, tr("Opening"));
    hideHeaderRow(grid, openingId_);
    openingWall_ = addLabelRow(grid, tr("Wall"));
    openingType_ = addComboRow(grid, tr("Type"), tr("Door, window or plain opening"));
    fillTypeCombo(openingType_);
    openingShape_ = addComboRow(grid, tr("Shape"), tr("The shape of the cutout in the wall"));
    openingHinge_ = addComboRow(grid, tr("Hinge"), hingeTip(), &openingHingeLabel_);
    fillHingeCombo(openingHinge_);
    openingSwing_ = addComboRow(grid, tr("Swing"), swingTip(), &openingSwingLabel_);
    fillSwingCombo(openingSwing_);
    openingOffset_ = addKeyedSpinRow(grid, tr("Offset"), 0.0, 1000.0, 0.05,
                                     tr("Distance along the wall from its first point to the middle of the opening"));
    openingSill_ = addKeyedSpinRow(grid, tr("Sill"), 0.0, 100.0, 0.05, tr("Height of the bottom of the opening above the floor"));
    openingWidth_ = addKeyedSpinRow(grid, tr("Width"), 0.01, 100.0, 0.05, tr("Width of the opening along the wall"));
    openingHeight_ = addKeyedSpinRow(grid, tr("Height"), 0.01, 100.0, 0.05, tr("Height of the opening"));
    {
        const std::size_t before = flatsGroup_->editors().size();
        flatsGroup_->buildDoorRow(grid);
        for (std::size_t i = before; i < flatsGroup_->editors().size(); ++i)
            editors_.push_back(flatsGroup_->editors()[i]);
    }
    fillGroup_ = new OpeningFillGroup(controller_, selection_, grid, this);
    editors_.insert(editors_.end(), fillGroup_->editors().begin(), fillGroup_->editors().end());
    {
        const QString tip = tr("The door or window built into this opening: Automatic picks a fitting catalog asset, "
                               "Built by Plynth makes its own, or choose an asset of the door or window category");
        openingAssetLabel_ = new QLabel(tr("Asset"), grid->parentWidget());
        t.setText(openingAssetLabel_, TextRole::Label);
        t.setRole(openingAssetLabel_, Role::Hint);
        openingAssetLabel_->setToolTip(tip);
        openingAsset_ = new QPushButton(grid->parentWidget());
        t.setText(openingAsset_, TextRole::Body);
        openingAsset_->setToolTip(tip);
        const int row = grid->rowCount();
        grid->addWidget(openingAssetLabel_, row, 0, Qt::AlignVCenter);
        grid->addWidget(openingAsset_, row, 1);
        editors_.push_back(openingAsset_);
        connect(openingAsset_, &QPushButton::clicked, this, &PropertiesPanel::openAssetPicker);
    }
    openingProblem_ = new QLabel(grid->parentWidget());
    openingProblem_->setTextFormat(Qt::PlainText);
    t.setText(openingProblem_, TextRole::Small);
    openingProblem_->setWordWrap(true);
    t.setTone(openingProblem_, Tone::Warning);
    openingProblem_->setToolTip(tr("Why the opening does not fit its wall now, and what the build warns about its fill"));
    grid->addWidget(openingProblem_, grid->rowCount(), 0, 1, 2);
    fitGroup_ = new OpeningFitGroup(controller_, selection_, grid, this);
    editors_.insert(editors_.end(), fitGroup_->editors().begin(), fitGroup_->editors().end());
    frameGroup_ = new FacadeTrimGroup(document_, controller_, selection_, grid, FacadeTrimGroup::Part::Frame, this);
    editors_.insert(editors_.end(), frameGroup_->editors().begin(), frameGroup_->editors().end());
    surroundAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(), [this]() { return selectedPartId(SelectionKind::Opening); },
                                         this);

    connect(openingType_, &QComboBox::activated, this, [this](int index) { editOpeningStyle(0, index); });
    connect(openingShape_, &QComboBox::activated, this, [this](int index) { editOpeningStyle(1, index); });
    connect(openingHinge_, &QComboBox::activated, this, [this](int index) { editOpeningStyle(2, index); });
    connect(openingSwing_, &QComboBox::activated, this, [this](int index) { editOpeningStyle(3, index); });

    const auto move = [this]() {
        if (refreshing_ || selection_.kind() != SelectionKind::Opening)
            return;
        const plynth::Floor* floor = controller_.floor();
        const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
        if (opening == nullptr)
            return;
        runOpeningCommand(std::make_unique<plynth::MoveOpeningCommand>(opening->id, opening->wall,
                                                                       openingOffset_->value(), openingSill_->value(),
                                                                       focusKey_));
    };
    connect(openingOffset_, &QDoubleSpinBox::valueChanged, this, move);
    connect(openingSill_, &QDoubleSpinBox::valueChanged, this, move);

    // The centre and the sill stay where they are when the size changes.
    const auto resize = [this]() {
        if (refreshing_ || selection_.kind() != SelectionKind::Opening)
            return;
        const plynth::Floor* floor = controller_.floor();
        const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
        if (opening == nullptr)
            return;
        runOpeningCommand(std::make_unique<plynth::ResizeOpeningCommand>(opening->id, opening->offset,
                                                                         openingWidth_->value(), opening->sill,
                                                                         openingHeight_->value(), focusKey_));
    };
    connect(openingWidth_, &QDoubleSpinBox::valueChanged, this, resize);
    connect(openingHeight_, &QDoubleSpinBox::valueChanged, this, resize);
}

// Runs an opening command. When the plan refuses it the boxes go back to the real values.
void PropertiesPanel::runOpeningCommand(std::unique_ptr<plynth::Command> command)
{
    if (!controller_.run(std::move(command)).ok())
        refresh();
}

// Changes one field of the selected opening style: 0 type, 1 shape, 2 hinge, 3 swing.
void PropertiesPanel::editOpeningStyle(int field, int index)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Opening)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
    if (opening == nullptr)
        return;
    const plynth::OpeningStyle before{opening->type, opening->shape, opening->hinge, opening->swing};
    plynth::OpeningStyle style = before;
    switch (field) {
    case 0: style.type = static_cast<plynth::OpeningType>(openingType_->itemData(index).toInt()); break;
    case 1: style.shape = openingShape_->itemData(index).toString().toStdString(); break;
    case 2: style.hinge = static_cast<plynth::HingeEnd>(openingHinge_->itemData(index).toInt()); break;
    default: style.swing = static_cast<plynth::WallSide>(openingSwing_->itemData(index).toInt()); break;
    }
    if (style == before)
        return;
    runOpeningCommand(std::make_unique<plynth::SetOpeningStyleCommand>(opening->id, style));
}

// The page for the Opening tool: what it places, and the default sizes of that type.
void PropertiesPanel::buildOpeningToolPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    QWidget* page = makePage(&grid);
    toolType_ = addComboRow(grid, tr("Type"), tr("Door, window or plain opening"));
    fillTypeCombo(toolType_);
    toolShape_ = addComboRow(grid, tr("Shape"), tr("The shape of the cutout in the wall"));
    toolWidth_ = addSpinRow(grid, tr("Width"), 0.1, 100.0, 0.05,
                            tr("Width of new openings of this type. It is saved with the project."));
    toolHeight_ = addSpinRow(grid, tr("Height"), 0.1, 100.0, 0.05,
                             tr("Height of new openings of this type. It is saved with the project."));
    toolSill_ = addSpinRow(grid, tr("Sill"), 0.0, 100.0, 0.05,
                           tr("Height of the bottom of new windows above the floor. It is saved with the project."),
                           &toolSillLabel_);
    toolHinge_ = addComboRow(grid, tr("Hinge"), hingeTip(), &toolHingeLabel_);
    fillHingeCombo(toolHinge_);
    toolSwing_ = addComboRow(grid, tr("Swing"), swingTip(), &toolSwingLabel_);
    fillSwingCombo(toolSwing_);
    auto* note = new QLabel(tr("Ctrl places freely. The wall view sets the height."), page);
    t.setText(note, TextRole::Small);
    note->setWordWrap(true);
    t.setRole(note, Role::Hint);
    grid->addWidget(note, grid->rowCount(), 0, 1, 2);

    fillShapeCombo(toolShape_, std::string(plynth::kRectangleShapeId));
    connect(toolType_, &QComboBox::activated, this, [this](int index) { editToolSetting(0, index); });
    connect(toolShape_, &QComboBox::activated, this, [this](int index) { editToolSetting(1, index); });
    connect(toolHinge_, &QComboBox::activated, this, [this](int index) { editToolSetting(2, index); });
    connect(toolSwing_, &QComboBox::activated, this, [this](int index) { editToolSetting(3, index); });
    connect(toolWidth_, &QDoubleSpinBox::valueChanged, this, [this](double value) { editDefaultSize(0, value); });
    connect(toolHeight_, &QDoubleSpinBox::valueChanged, this, [this](double value) { editDefaultSize(1, value); });
    connect(toolSill_, &QDoubleSpinBox::valueChanged, this, [this](double value) { editDefaultSize(2, value); });
}

// Changes one Opening tool setting: 0 type, 1 shape, 2 hinge, 3 swing.
void PropertiesPanel::editToolSetting(int field, int index)
{
    if (refreshing_)
        return;
    OpeningToolSettings settings = controller_.openingSettings();
    switch (field) {
    case 0: settings.type = static_cast<plynth::OpeningType>(toolType_->itemData(index).toInt()); break;
    case 1: settings.shape = toolShape_->itemData(index).toString().toStdString(); break;
    case 2: settings.hinge = static_cast<plynth::HingeEnd>(toolHinge_->itemData(index).toInt()); break;
    default: settings.swing = static_cast<plynth::WallSide>(toolSwing_->itemData(index).toInt()); break;
    }
    controller_.setOpeningSettings(settings);
}

// Changes a default size of the type the tool places: 0 width, 1 height, 2 sill (windows only).
void PropertiesPanel::editDefaultSize(int field, double value)
{
    if (refreshing_)
        return;
    plynth::DefaultSizes sizes = document_.project().settings.defaults;
    const bool window = controller_.openingSettings().type == plynth::OpeningType::Window;
    if (field == 0)
        (window ? sizes.windowWidth : sizes.doorWidth) = value;
    else if (field == 1)
        (window ? sizes.windowHeight : sizes.doorHeight) = value;
    else
        sizes.windowSill = value;
    if (!controller_.run(std::make_unique<plynth::SetDefaultSizesCommand>(sizes)).ok())
        refresh();
}

// Fills the Opening tool page from the tool settings and the default sizes of the project.
void PropertiesPanel::refreshOpeningTool()
{
    const OpeningToolSettings& settings = controller_.openingSettings();
    toolType_->setCurrentIndex(std::max(0, toolType_->findData(static_cast<int>(settings.type))));
    fillShapeCombo(toolShape_, settings.shape);
    toolHinge_->setCurrentIndex(std::max(0, toolHinge_->findData(static_cast<int>(settings.hinge))));
    toolSwing_->setCurrentIndex(std::max(0, toolSwing_->findData(static_cast<int>(settings.swing))));
    const plynth::DefaultSizes& sizes = document_.project().settings.defaults;
    const bool window = settings.type == plynth::OpeningType::Window;
    const bool door = settings.type == plynth::OpeningType::Door;
    setSpin(toolWidth_, window ? sizes.windowWidth : sizes.doorWidth);
    setSpin(toolHeight_, window ? sizes.windowHeight : sizes.doorHeight);
    setSpin(toolSill_, sizes.windowSill);
    toolSill_->setVisible(window);
    toolSillLabel_->setVisible(window);
    for (QWidget* widget : {static_cast<QWidget*>(toolHinge_), static_cast<QWidget*>(toolHingeLabel_),
                            static_cast<QWidget*>(toolSwing_), static_cast<QWidget*>(toolSwingLabel_)})
        widget->setVisible(door);
}

// Fills the page for a selected opening.
void PropertiesPanel::refreshOpening()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
    if (opening == nullptr)
        return;
    openingId_->setText(fromCore(opening->id));
    openingWall_->setText(wallText(*floor, opening->wall));
    openingWall_->setToolTip(tr("The wall this opening is cut in. Its id is %1.").arg(fromCore(opening->wall)));
    openingType_->setCurrentIndex(std::max(0, openingType_->findData(static_cast<int>(opening->type))));
    fillShapeCombo(openingShape_, opening->shape);
    openingHinge_->setCurrentIndex(std::max(0, openingHinge_->findData(static_cast<int>(opening->hinge))));
    openingSwing_->setCurrentIndex(std::max(0, openingSwing_->findData(static_cast<int>(opening->swing))));
    const bool door = opening->type == plynth::OpeningType::Door;
    for (QWidget* widget : {static_cast<QWidget*>(openingHinge_), static_cast<QWidget*>(openingHingeLabel_),
                            static_cast<QWidget*>(openingSwing_), static_cast<QWidget*>(openingSwingLabel_)})
        widget->setVisible(door);
    setSpin(openingOffset_, opening->offset);
    setSpin(openingSill_, opening->sill);
    setSpin(openingWidth_, opening->width);
    setSpin(openingHeight_, opening->height);
    fillGroup_->refresh(*floor, *opening);
    fitGroup_->refresh(*floor, *opening);
    flatsGroup_->refreshDoor(*floor, *opening);
    // With a fill of its own the opening needs no catalog asset, so the Asset row shows only to clear a chosen one.
    const bool framed = opening->type != plynth::OpeningType::Plain &&
                        (!plynth::openingFill(*opening).has_value() || opening->frame.has_value());
    openingAsset_->setVisible(framed);
    openingAssetLabel_->setVisible(framed);
    if (opening->frame.has_value()) {
        QString name = fromCore(*opening->frame);
        if (plynth::AssetCatalog* catalog = controller_.catalog())
            if (const std::optional<plynth::AssetRecord> record = catalog->asset(*opening->frame))
                name = fromCore(record->name);
        openingAsset_->setText(name);
    } else {
        openingAsset_->setText(opening->autoFrame ? tr("Automatic") : tr("Built by Plynth"));
    }
    const plynth::Status fit = plynth::checkOpeningFit(*floor, *opening);
    QStringList problems;
    if (!fit.ok())
        problems << fromCore(fit.message);
    if (plynth::openingFill(*opening).has_value() && opening->frame.has_value())
        problems << tr("The chosen asset is built instead of the fill. Set Asset to Automatic to build the fill.");
    for (const plynth::BuildProblem& problem : plynth::facadeProblems(*floor))
        if (problem.object == opening->id)
            problems << fromCore(problem.message);
    openingProblem_->setText(problems.join(QLatin1Char('\n')));
    openingProblem_->setVisible(!problems.isEmpty());
}

// Opens the door and window picker beside the panel for the selected opening. A chosen asset passes core's frame
// check first, then the choice runs SetOpeningFrameCommand.
void PropertiesPanel::openAssetPicker()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
    LibraryHost* host = controller_.library();
    if (opening == nullptr || host == nullptr || selection_.kind() != SelectionKind::Opening)
        return;
    if (assetPicker_ == nullptr) {
        assetPicker_ = new OpeningAssetPicker(*host, window());
        connect(assetPicker_, &OpeningAssetPicker::chosen, this, [this](OpeningFrameKind kind, const QString& asset) {
            if (selection_.kind() != SelectionKind::Opening)
                return;
            std::optional<std::string> frame;
            if (kind == OpeningFrameKind::Asset) {
                const plynth::Floor* shown = controller_.floor();
                const plynth::Opening* chosenFor = shown ? plynth::findOpening(*shown, selection_.id().toStdString()) : nullptr;
                LibraryHost* library = controller_.library();
                if (chosenFor == nullptr || library == nullptr || library->catalog() == nullptr)
                    return;
                const plynth::Status check = plynth::checkFrameAsset(*library->catalog(), asset.toStdString(), chosenFor->type);
                if (!check.ok()) {
                    controller_.showMessage(fromCore(check.message));
                    return;
                }
                frame = asset.toStdString();
            }
            runOpeningCommand(std::make_unique<plynth::SetOpeningFrameCommand>(selection_.id().toStdString(), frame,
                                                                               kind == OpeningFrameKind::Automatic));
        });
    }
    const OpeningFrameKind current = opening->frame.has_value() ? OpeningFrameKind::Asset
                                     : opening->autoFrame        ? OpeningFrameKind::Automatic
                                                                 : OpeningFrameKind::BuiltIn;
    const QPoint anchor(mapTo(window(), QPoint(0, 0)).x(), openingAsset_->mapTo(window(), QPoint(0, 0)).y());
    assetPicker_->openAt(anchor, opening->type, current, opening->frame ? fromCore(*opening->frame) : QString());
}

// For checks only: opens the door and window picker of the selected opening and hovers an asset when one is given.
bool PropertiesPanel::showOpeningAssetPicker(const QString& hoverAsset)
{
    if (selection_.kind() != SelectionKind::Opening || openingAsset_ == nullptr || !openingAsset_->isVisible())
        return false;
    openAssetPicker();
    if (assetPicker_ == nullptr || !assetPicker_->isOpen())
        return false;
    if (!hoverAsset.isEmpty())
        assetPicker_->hoverAsset(hoverAsset);
    return true;
}

// For checks only: scrolls the project page to the Trim title.
void PropertiesPanel::scrollToFinish()
{
    setView(View::Project);
    refresh();
    if (InspectorSection* section = sectionOf(trimGroup_->title()))
        section->setFolded(false);
    pages_->adjustSize();
    QWidget* anchor = trimGroup_->title();
    const int top = anchor->mapTo(pages_, QPoint(0, 0)).y();
    scroll_->verticalScrollBar()->setValue(top);
}

// Says whether the Variation group works out a preview now.
bool PropertiesPanel::variationPreviewBusy() const
{
    return variationGroup_ != nullptr && variationGroup_->previewBusy();
}

// For checks only: lists what the seed picks and brings the Variation group to the top of the page.
void PropertiesPanel::showVariationPreview()
{
    setView(View::Project);
    refresh();
    if (InspectorSection* section = sectionOf(variationGroup_->title()))
        section->setFolded(false);
    variationGroup_->preview();
    pages_->adjustSize();
    const int top = variationGroup_->title()->mapTo(pages_, QPoint(0, 0)).y();
    scroll_->verticalScrollBar()->setValue(top);
}

// The page for a selected light marker: id, kind, height, place on the plan and the room it is in.
void PropertiesPanel::buildLightPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    lightId_ = addLabelRow(grid, tr("Light"));
    hideHeaderRow(grid, lightId_);
    lightKind_ = addComboRow(grid, tr("Kind"),
                             tr("A ceiling light hangs below the ceiling, a wall light sits on a wall and a standing "
                                "lamp stands on the floor. Without a fixture the build makes a plain point light."));
    lightKind_->addItem(tr("Ceiling light"), static_cast<int>(plynth::LightKind::Ceiling));
    lightKind_->addItem(tr("Wall light"), static_cast<int>(plynth::LightKind::Wall));
    lightKind_->addItem(tr("Standing lamp"), static_cast<int>(plynth::LightKind::Standing));
    lightHeight_ = addSpinRow(grid, tr("Height"), 0.0, 100.0, 0.05, tr("Height of the light above the floor"));
    lightX_ = addKeyedSpinRow(grid, tr("X"), -10000.0, 10000.0, 0.05, tr("Place of the light across the plan"));
    lightY_ = addKeyedSpinRow(grid, tr("Y"), -10000.0, 10000.0, 0.05, tr("Place of the light down the plan"));
    lightRoom_ = addLabelRow(grid, tr("Room"));
    lightRoom_->setToolTip(tr("The room the light is in. A light outside every room still builds."));
    lightAsset_ = addLabelRow(grid, tr("Lamp asset"));
    lightAsset_->setToolTip(tr("The lamp asset that stands in for this marker. Its bulb is at the marker, and the light keeps "
                               "its power and colour"));
    lightSwap_ = new QPushButton(tr("Swap for lamp asset..."), grid->parentWidget());
    lightSwap_->setToolTip(tr("Pick a lamp asset from the library. Only the mesh changes: the light stays where it is"));
    lightPlain_ = new QPushButton(tr("Use the plain light"), grid->parentWidget());
    lightPlain_->setToolTip(tr("Go back to the Plynth light with no lamp mesh"));
    grid->addWidget(lightSwap_, grid->rowCount(), 0, 1, 2);
    grid->addWidget(lightPlain_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(lightSwap_);
    editors_.push_back(lightPlain_);
    connect(lightSwap_, &QPushButton::clicked, this, &PropertiesPanel::swapLightAsset);
    connect(lightPlain_, &QPushButton::clicked, this, [this]() {
        const plynth::Floor* floor = controller_.floor();
        const plynth::LightMarker* light = floor ? plynth::findLight(*floor, selection_.id().toStdString()) : nullptr;
        if (light != nullptr && light->asset.has_value())
            runItemCommand(std::make_unique<plynth::SetLightAssetCommand>(light->id, std::nullopt));
    });

    lightLook_ = new LightLookGroup(controller_, selection_, grid, this);
    for (QWidget* editor : lightLook_->editors())
        editors_.push_back(editor);

    connect(lightKind_, &QComboBox::activated, this, [this]() { editLight(false); });
    connect(lightHeight_, &QDoubleSpinBox::valueChanged, this, [this]() { editLight(false); });
    connect(lightX_, &QDoubleSpinBox::valueChanged, this, [this]() { editLight(true); });
    connect(lightY_, &QDoubleSpinBox::valueChanged, this, [this]() { editLight(true); });
}

// The page for a selected canopy: the Canopy group with its roof, materials and problems.
void PropertiesPanel::buildCanopyPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    canopyGroup_ = new CanopyGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : canopyGroup_->editors())
        editors_.push_back(editor);
    const auto selectedCanopy = [this]() -> const plynth::Canopy* {
        const plynth::Floor* floor = controller_.floor();
        if (floor == nullptr || selection_.kind() != SelectionKind::Canopy)
            return nullptr;
        return plynth::findCanopy(*floor, selection_.id().toStdString());
    };
    canopyShape_ = new RoofShapeGroup(
        grid,
        [selectedCanopy]() -> std::optional<plynth::RoofSettings> {
            const plynth::Canopy* canopy = selectedCanopy();
            if (canopy == nullptr)
                return std::nullopt;
            return canopy->roof;
        },
        [this, selectedCanopy](const std::function<void(plynth::RoofSettings&)>& change) {
            const plynth::Canopy* canopy = selectedCanopy();
            if (canopy == nullptr)
                return true;
            plynth::Canopy values = *canopy;
            change(values.roof);
            if (values == *canopy)
                return true;
            return controller_.run(std::make_unique<plynth::SetCanopyCommand>(canopy->id, values)).ok();
        },
        materialHooks(), this, false);
    for (QWidget* editor : canopyShape_->editors())
        editors_.push_back(editor);
    canopyRafterAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                             [this]() { return selectedPartId(SelectionKind::Canopy); }, this);
}

// Runs MoveLightCommand for a new place, or SetLightCommand for a new kind or height. A new kind takes the start
// height of that kind. The boxes go back to the real values on a refusal.
void PropertiesPanel::editLight(bool place)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Light)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::LightMarker* light = floor ? plynth::findLight(*floor, selection_.id().toStdString()) : nullptr;
    if (light == nullptr)
        return;
    std::unique_ptr<plynth::Command> command;
    if (place) {
        command = std::make_unique<plynth::MoveLightCommand>(light->id, lightX_->value(), lightY_->value(), focusKey_);
    } else {
        const auto kind = static_cast<plynth::LightKind>(lightKind_->currentData().toInt());
        double z = lightHeight_->value();
        if (kind != light->kind)
            z = plynth::defaultLightHeight(kind, floor->ceilingHeight);
        if (kind == light->kind && std::abs(z - light->z) < 1e-9)
            return;
        command = std::make_unique<plynth::SetLightCommand>(light->id, kind, z);
    }
    if (!controller_.run(std::move(command)).ok())
        refresh();
}

// Fills the page for a selected light marker.
void PropertiesPanel::refreshLight()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::LightMarker* light = floor ? plynth::findLight(*floor, selection_.id().toStdString()) : nullptr;
    if (light == nullptr)
        return;
    lightId_->setText(fromCore(light->id));
    lightKind_->setCurrentIndex(std::max(0, lightKind_->findData(static_cast<int>(light->kind))));
    {
        const QSignalBlocker blocker(lightHeight_);
        lightHeight_->setMaximum(floor->ceilingHeight);
    }
    setSpin(lightHeight_, light->z);
    setSpin(lightX_, light->x);
    setSpin(lightY_, light->y);
    QString room = tr("None");
    QString roomTip = tr("The room the light is in. A light outside every room still builds.");
    if (light->room.has_value()) {
        room = tr("A room");
        for (const plynth::Room& candidate : floor->rooms)
            if (candidate.id == *light->room) {
                room = fromCore(plynth::roomDisplayName(*floor, candidate));
                roomTip = tr("The room the light is in. Its id is %1.").arg(fromCore(candidate.id));
            }
    }
    lightRoom_->setText(room);
    lightRoom_->setToolTip(roomTip);
    lightAsset_->setText(light->asset.has_value() ? assetNiceName(controller_.catalog(), *light->asset) : tr("None"));
    lightAsset_->setToolTip(light->asset.has_value() ? tr("The lamp asset that stands in for this marker. Its id is %1.").arg(fromCore(*light->asset))
                                                      : tr("The lamp asset that stands in for this marker"));
    lightPlain_->setVisible(light->asset.has_value());
    lightLook_->refresh();
}

// Picks a lamp asset for the selected light marker and swaps it in. The check that the asset is in the library is the
// picker's own: it lists only what the library has.
void PropertiesPanel::swapLightAsset()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Light || controller_.catalog() == nullptr)
        return;
    const plynth::LightMarker* light = plynth::findLight(*floor, selection_.id().toStdString());
    if (light == nullptr)
        return;
    PlanCanvas& canvas = controller_.canvas();
    const QPoint button = canvas.mapFromGlobal(lightSwap_->mapToGlobal(QPoint(0, lightSwap_->height() / 2)));
    const plynth::Id lightId = light->id;
    controller_.pickAsset(&canvas, QPoint(canvas.width() - 4, button.y()), QString(), [this, lightId](const QString& assetId) {
        plynth::AssetCatalog* catalog = controller_.catalog();
        if (catalog == nullptr || !catalog->asset(assetId.toStdString()).has_value()) {
            controller_.showMessage(tr("The asset %1 is not in the library.").arg(assetId));
            return;
        }
        runItemCommand(std::make_unique<plynth::SetLightAssetCommand>(lightId, assetId.toStdString()));
    });
}

// The Light strip group: id, kind, height, power, the total it draws, its color, its line or stair, and its problem.
void PropertiesPanel::buildLightStripPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    makePage(&grid);
    const auto rowLabel = [grid]() {
        return static_cast<QLabel*>(grid->itemAtPosition(grid->rowCount() - 1, 0)->widget());
    };
    stripKind_ = addComboRow(grid, tr("Kind"),
                             tr("Where the strip goes and which way it shines. Step lights follow a stair and cannot "
                                "become a line, and a line cannot become step lights."));
    for (const plynth::LightStripKind kind : {plynth::LightStripKind::Cove, plynth::LightStripKind::Soffit,
                                              plynth::LightStripKind::Edge, plynth::LightStripKind::Step}) {
        stripKind_->addItem(lightStripKindText(kind), static_cast<int>(kind));
        stripKind_->setItemData(stripKind_->count() - 1, lightStripKindTip(kind), Qt::ToolTipRole);
    }
    stripHeight_ = addKeyedSpinRow(grid, tr("Height"), 0.0, 100.0, 0.05,
                                   tr("Height of the line above the floor. A cove and a soffit hang just below "
                                      "it and an edge strip is centred on it."));
    stripHeightLabel_ = rowLabel();
    // The range and the tip follow the kind (refreshLightStrip), since more watts than the kind's most add no light.
    stripPower_ = addKeyedSpinRow(grid, tr("Power"), 0.0, 200.0, 0.5, tr("Watts for each metre of strip"));
    stripPower_->setDecimals(1);
    stripPower_->setSuffix(tr(" W/m"));
    stripLight_ = addLabelRow(grid, tr("Light"));
    stripLightLabel_ = rowLabel();
    stripLight_->setToolTip(tr("The light the power really gives: lumens for each metre and for the whole strip. A strip "
                               "gives no more than the most of its kind, however many watts it has"));
    stripTotal_ = addLabelRow(grid, tr("Total"));
    stripTotalLabel_ = rowLabel();
    stripTotal_->setToolTip(tr("The power and the light of the whole strip: watts per metre and lumens per metre, each "
                               "times its length"));
    stripLine_ = addLabelRow(grid, tr("Line"));
    stripLineLabel_ = rowLabel();
    stripLine_->setToolTip(tr("How many points the line has and how long it is. Drag a point on the plan to move it."));
    stripStair_ = addLabelRow(grid, tr("Stair"));
    stripStairLabel_ = rowLabel();
    stripStair_->setToolTip(tr("The stair whose steps these lights sit under. Removing the stair removes them."));
    stripProblems_ = new QLabel(grid->parentWidget());
    stripProblems_->setTextFormat(Qt::PlainText);
    t.setText(stripProblems_, TextRole::Small);
    stripProblems_->setWordWrap(true);
    t.setTone(stripProblems_, Tone::Warning);
    stripProblems_->setToolTip(tr("What is wrong with this light strip now. It is left out of the build until fixed."));
    grid->addWidget(stripProblems_, grid->rowCount(), 0, 1, 2);

    connect(stripKind_, &QComboBox::activated, this, [this](int index) {
        const auto kind = static_cast<plynth::LightStripKind>(stripKind_->itemData(index).toInt());
        const plynth::Floor* floor = controller_.floor();
        if (floor == nullptr)
            return;
        const double ceiling = floor->ceilingHeight;
        editLightStrip(
            [kind, ceiling](plynth::LightStrip& strip) {
                if (strip.kind == kind)
                    return;
                strip.kind = kind;
                strip.z = plynth::defaultStripHeight(kind, ceiling);
            },
            false);
    });
    connect(stripHeight_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editLightStrip([value](plynth::LightStrip& strip) { strip.z = value; }, true);
    });
    connect(stripPower_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editLightStrip([value](plynth::LightStrip& strip) { strip.power = value; }, true);
    });
}

// Runs SetLightStripCommand with the selected strip after a change. Edits from one visit to a box merge into one
// undo step. The boxes go back to the real values on a refusal.
void PropertiesPanel::editLightStrip(const std::function<void(plynth::LightStrip&)>& change, bool merge)
{
    if (refreshing_ || selection_.kind() != SelectionKind::LightStrip)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::LightStrip* strip = floor ? plynth::findLightStrip(*floor, selection_.id().toStdString()) : nullptr;
    if (strip == nullptr)
        return;
    plynth::LightStrip values = *strip;
    change(values);
    if (values == *strip)
        return;
    const plynth::Id id = strip->id;
    if (!controller_.run(std::make_unique<plynth::SetLightStripCommand>(id, values, merge ? focusKey_ : 0)).ok())
        refresh();
}

// Fills the Light strip group from the selected strip. Rows that do not apply to its kind are hidden.
void PropertiesPanel::refreshLightStrip()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::LightStrip* strip = floor ? plynth::findLightStrip(*floor, selection_.id().toStdString()) : nullptr;
    if (strip == nullptr)
        return;
    const bool step = strip->kind == plynth::LightStripKind::Step;
    if (auto* model = qobject_cast<QStandardItemModel*>(stripKind_->model()))
        for (int row = 0; row < model->rowCount(); ++row) {
            const bool stepRow = static_cast<plynth::LightStripKind>(stripKind_->itemData(row).toInt()) ==
                                 plynth::LightStripKind::Step;
            if (QStandardItem* item = model->item(row))
                item->setEnabled(stepRow == step);
        }
    stripKind_->setCurrentIndex(std::max(0, stripKind_->findData(static_cast<int>(strip->kind))));
    {
        const QSignalBlocker blocker(stripHeight_);
        stripHeight_->setMaximum(floor->ceilingHeight);
    }
    setSpin(stripHeight_, strip->z);
    {
        // A power above the kind's most is shown as it is, but a new value cannot go above that most.
        const double usefulMost = plynth::stripMaxWattsPerMetre(strip->kind);
        const QSignalBlocker blocker(stripPower_);
        stripPower_->setMaximum(std::max(usefulMost, strip->power));
        stripPower_->setToolTip(tr("Watts for each metre of strip. This kind gives light up to %1 W a metre (%2 lm a "
                                   "metre). More watts add no light.")
                                    .arg(usefulMost, 0, 'f', 1)
                                    .arg(plynth::stripMaxLumensPerMetre(strip->kind), 0, 'f', 0));
    }
    setSpin(stripPower_, strip->power);
    stripHeight_->setVisible(!step);
    stripHeightLabel_->setVisible(!step);

    double length = 0.0;
    for (std::size_t i = 1; i < strip->points.size(); ++i)
        length += std::hypot(strip->points[i].x - strip->points[i - 1].x, strip->points[i].y - strip->points[i - 1].y);
    stripLine_->setText(tr("%1 points, %2 m").arg(strip->points.size()).arg(length, 0, 'f', 2));
    const double lumensPerMetre = plynth::stripLumensPerMetre(strip->kind, strip->power);
    const bool atMost = strip->power > plynth::stripMaxWattsPerMetre(strip->kind);
    stripTotal_->setText(tr("%1 W, %2 lm").arg(strip->power * length, 0, 'f', 1).arg(lumensPerMetre * length, 0, 'f', 0));
    stripLight_->setText((atMost ? tr("%1 lm a metre, the most") : tr("%1 lm a metre")).arg(lumensPerMetre, 0, 'f', 0));
    for (QWidget* row : {static_cast<QWidget*>(stripLine_), static_cast<QWidget*>(stripLineLabel_),
                         static_cast<QWidget*>(stripTotal_), static_cast<QWidget*>(stripTotalLabel_),
                         static_cast<QWidget*>(stripLight_), static_cast<QWidget*>(stripLightLabel_)})
        row->setVisible(!step);

    QString stair = tr("None");
    QString stairTip = tr("The stair whose steps these lights sit under. Removing the stair removes them.");
    if (strip->stair) {
        const plynth::ObjectRef ref{plynth::ObjectKind::Stair, *strip->stair, floor->id};
        stair = fromCore(plynth::objectLabel(document_.plan(), ref));
        if (stair.isEmpty())
            stair = tr("Stair");
        stairTip += QLatin1Char(' ') + tr("Its id is %1.").arg(fromCore(*strip->stair));
        if (plynth::findStair(*floor, *strip->stair) == nullptr)
            stair = tr("%1, not on this floor").arg(stair);
    }
    stripStair_->setToolTip(stairTip);
    stripStair_->setText(stair);
    stripStair_->setVisible(step);
    stripStairLabel_->setVisible(step);

    const QString problem = lightStripProblem(document_.plan(), *floor, *strip);
    stripProblems_->setText(problem);
    stripProblems_->setVisible(!problem.isEmpty());
}

// The page for a selected railing: the Railing group with its style, height, footing, line, materials and problems.
void PropertiesPanel::buildRailingPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    railingGroup_ = new RailingGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : railingGroup_->editors())
        editors_.push_back(editor);
}

// The page for a selected slat screen: the Slat screen group with its wall, range, heights, slats and material.
void PropertiesPanel::buildSlatScreenPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    slatScreenGroup_ = new SlatScreenGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : slatScreenGroup_->editors())
        editors_.push_back(editor);
}

// The page for a selected pergola: the Pergola group with its height, direction, posts, beams, rafters and materials.
void PropertiesPanel::buildPergolaPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    pergolaGroup_ = new PergolaGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : pergolaGroup_->editors())
        editors_.push_back(editor);
    pergolaAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(), [this]() { return selectedPartId(SelectionKind::Pergola); },
                                        this);
}

// The page for a selected column: the Column group with its place, shape, size, height and material.
void PropertiesPanel::buildColumnPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    columnGroup_ = new ColumnGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : columnGroup_->editors())
        editors_.push_back(editor);
    columnAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(), [this]() { return selectedPartId(SelectionKind::Column); },
                                       this);
}

// The page for a selected awning: the Awning group with its wall, range, style and size.
void PropertiesPanel::buildAwningPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    awningGroup_ = new AwningGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : awningGroup_->editors())
        editors_.push_back(editor);
    awningAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(), [this]() { return selectedPartId(SelectionKind::Awning); },
                                       this);
}

// The id of the selection when it is of this kind, for the part asset groups; empty otherwise.
plynth::Id PropertiesPanel::selectedPartId(SelectionKind kind) const
{
    return selection_.kind() == kind ? selection_.id().toStdString() : plynth::Id();
}

// The page for a selected bay window: the Bay window group with its shape, size, height, roof and materials.
void PropertiesPanel::buildBayWindowPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    bayWindowGroup_ = new BayWindowGroup(document_, controller_, selection_, grid, this);
    for (QWidget* editor : bayWindowGroup_->editors())
        editors_.push_back(editor);
}

// The page for a selected floor void: the Floor void group with its floors and guard rail, and the rail's post and
// panel assets.
void PropertiesPanel::buildFloorVoidPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    floorVoidGroup_ = new FloorVoidGroup(document_, controller_, selection_, grid, materialHooks(), this);
    for (QWidget* editor : floorVoidGroup_->editors())
        editors_.push_back(editor);
    floorVoidAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                          [this]() { return selectedPartId(SelectionKind::FloorVoid); }, this);
}

// The page for a selected ceiling fixture set: the Ceiling fixtures group with its kind, layout and power, and the
// asset that can stand at every fixture.
void PropertiesPanel::buildFixtureSetPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    fixtureSetGroup_ = new InteriorGroup(document_, controller_, selection_, grid, InteriorGroup::Part::FixtureSet, materialHooks(), this);
    for (QWidget* editor : fixtureSetGroup_->editors())
        editors_.push_back(editor);
    fixtureAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(),
                                        [this]() { return selectedPartId(SelectionKind::FixtureSet); }, this);
}

// The page for a selected shell building: the Shell group with its type, size, material and openings. A shell has no
// asset swap, since it is part of the building's shell.
void PropertiesPanel::buildShellPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    shellGroup_ = new ShellGroup(document_, controller_, selection_, grid, materialHooks(), this);
    for (QWidget* editor : shellGroup_->editors())
        editors_.push_back(editor);
}

// The page for a selected band or cornice: the Facade trim group with the list of bands and the fields of the picked one.
void PropertiesPanel::buildBandPage()
{
    QGridLayout* grid = nullptr;
    makePage(&grid);
    bandGroup_ = new FacadeTrimGroup(document_, controller_, selection_, grid, FacadeTrimGroup::Part::BandPage, this);
    for (QWidget* editor : bandGroup_->editors())
        editors_.push_back(editor);
    bandAssets_ = new PartAssetGroup(document_, controller_, grid, materialHooks(), [this]() { return selectedPartId(SelectionKind::Band); },
                                     this);
}

// The page for a selected dormer: its kind, the place of its front, its size and pitch, its window, the roof
// section it stands on, its problems and its materials.
void PropertiesPanel::buildDormerPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    makePage(&grid);
    dormerId_ = addLabelRow(grid, tr("Dormer"));
    hideHeaderRow(grid, dormerId_);
    dormerRoof_ = addLabelRow(grid, tr("Roof"));
    dormerRoof_->setToolTip(tr("The roof section of this floor the dormer stands on, and its type"));
    dormerType_ = addComboRow(grid, tr("Kind"),
                              tr("A gable dormer has a small pitched roof whose ridge runs back into the main roof. "
                                 "A shed dormer has one slope that falls toward its front."));
    dormerType_->addItem(tr("Gable"), QStringLiteral("gable"));
    dormerType_->addItem(tr("Shed"), QStringLiteral("shed"));
    dormerX_ = addKeyedSpinRow(grid, tr("X"), -10000.0, 10000.0, 0.05,
                               tr("Place of the middle of the dormer's front across the plan"));
    dormerY_ = addKeyedSpinRow(grid, tr("Y"), -10000.0, 10000.0, 0.05,
                               tr("Place of the middle of the dormer's front down the plan"));
    dormerWidth_ = addKeyedSpinRow(grid, tr("Width"), plynth::kMinDormerWidth, plynth::kMaxDormerWidth, 0.05, tr("Width of the dormer across its front"));
    dormerDepth_ = addKeyedSpinRow(grid, tr("Depth"), plynth::kMinDormerDepth, plynth::kMaxDormerDepth, 0.05,
                                   tr("How far the dormer reaches back into the roof at least. It reaches further "
                                      "when its window needs a higher front."));
    dormerPitch_ = addKeyedSpinRow(grid, tr("Pitch"), plynth::kMinPitchedRoofPitch, plynth::kMaxRoofPitch, 1.0,
                                   tr("How steep the dormer's own roof slopes, in degrees from level"));
    dormerPitch_->setDecimals(1);
    dormerPitch_->setSuffix(QStringLiteral("°"));

    grid = addSection(grid, tr("Window"));
    dormerWindowWidth_ = addKeyedSpinRow(grid, tr("Width"), plynth::kMinDormerWindow, plynth::kMaxDormerWidth, 0.05,
                                         tr("Width of the window in the middle of the dormer's front"));
    dormerWindowHeight_ = addKeyedSpinRow(grid, tr("Height"), plynth::kMinDormerWindow, 100.0, 0.05, tr("Height of the window"));
    dormerWindowSill_ = addKeyedSpinRow(grid, tr("Sill"), 0.0, 100.0, 0.05,
                                        tr("Height of the window's sill above the foot of the dormer's front"));

    dormerProblems_ = new QLabel(grid->parentWidget());
    dormerProblems_->setTextFormat(Qt::PlainText);
    t.setText(dormerProblems_, TextRole::Small);
    dormerProblems_->setWordWrap(true);
    t.setTone(dormerProblems_, Tone::Warning);
    dormerProblems_->setToolTip(tr("Why this dormer is left out of the build now"));
    grid->addWidget(dormerProblems_, grid->rowCount(), 0, 1, 2);

    grid = addSection(grid, tr("Materials"));
    const auto addRow = [this, grid, &t](const QString& label, const QString& tip, bool roof) {
        auto* name = new QLabel(label, grid->parentWidget());
        t.setText(name, TextRole::Label);
        t.setRole(name, Role::Hint);
        name->setToolTip(tip);
        auto* row = new MaterialRow(grid->parentWidget());
        row->setToolTip(tip);
        const int index = grid->rowCount();
        grid->addWidget(name, index, 0, Qt::AlignVCenter);
        grid->addWidget(row, index, 1);
        editors_.push_back(row);
        connect(row, &QAbstractButton::clicked, this, [this, roof]() { openDormerPicker(roof); });
        return row;
    };
    dormerWalls_ = addRow(tr("Walls"),
                          tr("The material of the dormer's front and side walls. Without one, the project default "
                             "for outside walls shows"),
                          false);
    dormerRoofMaterial_ = addRow(tr("Roof"),
                                 tr("The material of the dormer's own roof. Without one, the project default for "
                                    "pitched roofs shows"),
                                 true);

    connect(dormerType_, &QComboBox::activated, this, [this](int index) {
        const std::string type = dormerType_->itemData(index).toString().toStdString();
        editDormer([type](plynth::Dormer& dormer) { dormer.type = type; }, false);
    });
    const auto spin = [this](QDoubleSpinBox* box, double plynth::Dormer::*field) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, field](double value) {
            editDormer([field, value](plynth::Dormer& dormer) { dormer.*field = value; }, true);
        });
    };
    spin(dormerX_, &plynth::Dormer::x);
    spin(dormerY_, &plynth::Dormer::y);
    spin(dormerWidth_, &plynth::Dormer::width);
    spin(dormerDepth_, &plynth::Dormer::depth);
    spin(dormerPitch_, &plynth::Dormer::pitch);
    spin(dormerWindowWidth_, &plynth::Dormer::windowWidth);
    spin(dormerWindowHeight_, &plynth::Dormer::windowHeight);
    spin(dormerWindowSill_, &plynth::Dormer::windowSill);
}

// Runs SetDormerCommand with the selected dormer after a change. Edits from one visit to a box merge into one
// undo step. The boxes go back to the real values on a refusal.
void PropertiesPanel::editDormer(const std::function<void(plynth::Dormer&)>& change, bool merge)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Dormer)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Dormer* dormer = floor ? plynth::findDormer(*floor, selection_.id().toStdString()) : nullptr;
    if (dormer == nullptr)
        return;
    plynth::Dormer values = *dormer;
    change(values);
    if (values == *dormer)
        return;
    if (!controller_.run(std::make_unique<plynth::SetDormerCommand>(dormer->id, values, merge ? focusKey_ : 0)).ok())
        refresh();
}

// Fills the page for a selected dormer. Its problems are what core says about its values, and what the build
// would report about it now, an overlap with another dormer included.
void PropertiesPanel::refreshDormer()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Dormer* dormer = floor ? plynth::findDormer(*floor, selection_.id().toStdString()) : nullptr;
    if (dormer == nullptr)
        return;
    dormerId_->setText(fromCore(dormer->id));
    int index = dormerType_->findData(fromCore(dormer->type));
    if (index < 0) {
        dormerType_->addItem(fromCore(dormer->type), fromCore(dormer->type));
        index = dormerType_->count() - 1;
    }
    dormerType_->setCurrentIndex(index);
    setSpin(dormerX_, dormer->x);
    setSpin(dormerY_, dormer->y);
    setSpin(dormerWidth_, dormer->width);
    setSpin(dormerDepth_, dormer->depth);
    setSpin(dormerPitch_, dormer->pitch);
    setSpin(dormerWindowWidth_, dormer->windowWidth);
    setSpin(dormerWindowHeight_, dormer->windowHeight);
    setSpin(dormerWindowSill_, dormer->windowSill);

    const plynth::Plan& plan = document_.plan();
    QStringList problems;
    QString roof = tr("none");
    const plynth::Status values = plynth::checkDormer(*dormer);
    if (!values.ok()) {
        problems << fromCore(values.message);
    } else {
        const plynth::DormerPlacement placement =
            plynth::dormerPlacement(plan, *floor, *dormer, plynth::floorElevations(plan));
        if (!placement.footprint.empty()) {
            roof = QStringLiteral("%1:%2").arg(fromCore(floor->id)).arg(placement.roofIndex);
            for (const plynth::RoofArea& area : plynth::roofAreasOf(plan, floor->id))
                if (area.index == placement.roofIndex)
                    if (const plynth::RoofType* type = plynth::findRoofType(area.settings.type))
                        roof += QStringLiteral(" (%1)").arg(fromCore(std::string(type->name())));
        }
        for (const plynth::BuildProblem& problem : plynth::dormerProblems(plan, *floor))
            if (problem.object == dormer->id)
                problems << fromCore(problem.message);
    }
    dormerRoof_->setText(roof);
    dormerProblems_->setText(problems.join(QLatin1Char('\n')));
    dormerProblems_->setVisible(!problems.isEmpty());

    const auto own = [](const std::optional<std::string>& material) {
        plynth::ResolvedMaterial resolved;
        resolved.material = material;
        return resolved;
    };
    const auto fill = [this, &own](MaterialRow* row, const std::optional<std::string>& material, plynth::Surface surface) {
        if (material.has_value()) {
            showMaterialOn(row, own(material), tr("set on this dormer"));
            return;
        }
        const plynth::ResolvedMaterial resolved = plynth::surfaceDefaultMaterial(document_.project(), surface);
        showMaterialOn(row, resolved,
                       resolved.origin == plynth::MaterialOrigin::None ? tr("neutral look") : tr("project default"));
    };
    fill(dormerWalls_, dormer->material, plynth::Surface::WallOutside);
    fill(dormerRoofMaterial_, dormer->roofMaterial, plynth::Surface::Roof);
}

// Opens the material picker beside a dormer material row, with the first row giving it back to the default.
void PropertiesPanel::openDormerPicker(bool roof)
{
    LibraryHost* host = controller_.library();
    const plynth::Floor* floor = controller_.floor();
    const plynth::Dormer* dormer = floor ? plynth::findDormer(*floor, selection_.id().toStdString()) : nullptr;
    if (host == nullptr || dormer == nullptr || selection_.kind() != SelectionKind::Dormer)
        return;
    if (!host->materialCatalog()) {
        controller_.showMessage(LibraryHost::noLibraryReason());
        return;
    }
    pickGeneratorParam_.clear();
    pickDormer_ = roof ? 2 : 1;
    const std::optional<std::string>& current = roof ? dormer->roofMaterial : dormer->material;
    MaterialRow* row = roof ? dormerRoofMaterial_ : dormerWalls_;
    const QPoint anchor(mapTo(window(), QPoint(0, 0)).x(), row->mapTo(window(), QPoint(0, 0)).y());
    ensurePicker()->openAt(anchor, tr("Use the default"), current ? fromCore(*current) : QString());
}

// Checks a material with the library, then sets it on the selected dormer's walls or roof. None gives it back
// to the default. Nothing changes on a refusal.
void PropertiesPanel::applyDormerMaterial(bool roof, const std::optional<std::string>& material)
{
    if (material.has_value()) {
        LibraryHost* host = controller_.library();
        if (host == nullptr || host->materialCatalog() == nullptr) {
            controller_.showMessage(tr("There is no library with materials."));
            return;
        }
        const plynth::MaterialForUse use = plynth::materialForUse(*host->materialCatalog(), *material);
        if (!use.status.ok()) {
            controller_.showMessage(fromCore(use.status.message));
            return;
        }
    }
    editDormer([roof, &material](plynth::Dormer& dormer) { (roof ? dormer.roofMaterial : dormer.material) = material; },
               false);
}

// The page for a selected item: picture, name, state, size, place, rotation, heights, room and wall.
void PropertiesPanel::buildItemPage()
{
    const Theme& t = Theme::instance();
    QGridLayout* grid = nullptr;
    QWidget* page = makePage(&grid);

    itemThumb_ = new QLabel(page);
    itemThumb_->setFixedSize(128, 128);
    itemThumb_->setAlignment(Qt::AlignCenter);
    t.setText(itemThumb_, TextRole::Small);
    t.setRole(itemThumb_, Role::Card);
    itemThumb_->setToolTip(tr("The thumbnail of the asset"));
    grid->addWidget(itemThumb_, grid->rowCount(), 0, 1, 2, Qt::AlignLeft);

    itemName_ = new QLabel(page);
    itemName_->setTextFormat(Qt::PlainText);
    t.setText(itemName_, TextRole::Label);
    itemName_->setToolTip(tr("The name of the asset"));
    grid->addWidget(itemName_, grid->rowCount(), 0, 1, 2);

    itemAsset_ = addLabelRow(grid, tr("Asset"));
    hideHeaderRow(grid, itemAsset_);
    itemAsset_->setToolTip(tr("The id of the asset in the library"));
    itemLength_ = addKeyedSpinRow(grid, tr("Length"), plynth::kItemSizeMin, plynth::kItemSizeMax, 0.05,
                                  tr("Length of the item along its own left to right axis (its width)"));
    itemBreadth_ = addKeyedSpinRow(grid, tr("Breadth"), plynth::kItemSizeMin, plynth::kItemSizeMax, 0.05,
                                   tr("Breadth of the item from its back to its front (its depth)"));
    itemHeight_ = addKeyedSpinRow(grid, tr("Height"), plynth::kItemSizeMin, plynth::kItemSizeMax, 0.05,
                                  tr("Height of the item. The asset is scaled to this size"));
    {
        auto* buttons = new QWidget(page);
        auto* box = new QHBoxLayout(buttons);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(t.unit() * 2);
        itemSizeLock_ = new QPushButton(buttons);
        itemSizeLock_->setCheckable(true);
        itemSizeLock_->setIcon(icon("unlock"));
        itemSizeLock_->setToolTip(tr("Lock the proportions: changing one side scales the other two with it"));
        itemSizeReset_ = new QPushButton(tr("Reset size"), buttons);
        itemSizeReset_->setToolTip(tr("Put back the size the library gives this asset"));
        box->addWidget(itemSizeLock_);
        box->addWidget(itemSizeReset_);
        box->addStretch(1);
        grid->addWidget(buttons, grid->rowCount(), 0, 1, 2);
        editors_.push_back(itemSizeReset_);
        itemSizeButtons_ = buttons;
    }
    itemSize_ = addLabelRow(grid, tr("Library size"));
    t.setText(itemSize_, TextRole::Mono);
    itemSize_->setToolTip(tr("Width, depth and height the library gives this asset"));

    itemState_ = new QLabel(page);
    itemState_->setTextFormat(Qt::PlainText);
    t.setText(itemState_, TextRole::Small);
    itemState_->setWordWrap(true);
    t.setTone(itemState_, Tone::Warning);
    itemState_->setToolTip(tr("What is wrong with the asset of this item"));
    grid->addWidget(itemState_, grid->rowCount(), 0, 1, 2);
    itemUpdate_ = new QPushButton(tr("Update size"), page);
    itemUpdate_->setToolTip(tr("Use the size the library has now for this asset"));
    grid->addWidget(itemUpdate_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(itemUpdate_);

    itemX_ = addKeyedSpinRow(grid, tr("X"), -100000.0, 100000.0, 0.05, tr("Position of the centre of the item on the plan"));
    itemY_ = addKeyedSpinRow(grid, tr("Y"), -100000.0, 100000.0, 0.05, tr("Position of the centre of the item on the plan"));
    itemRotation_ = addKeyedSpinRow(grid, tr("Rotation"), 0.0, 359.99, 15.0,
                                    tr("Turn of the item on the plan in degrees, clockwise. 0 faces down the plan."));
    itemRotation_->setSuffix(tr(" deg"));
    itemRotation_->setWrapping(true);
    itemRotation_->setDecimals(1);
    {
        const int row = grid->rowCount();
        auto* turns = new QWidget(page);
        auto* box = new QHBoxLayout(turns);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(t.unit() * 2);
        itemTurnLeft_ = new QPushButton(tr("Turn left"), turns);
        itemTurnLeft_->setToolTip(tr("Turn the item 90 degrees counterclockwise ([)"));
        itemTurnRight_ = new QPushButton(tr("Turn right"), turns);
        itemTurnRight_->setToolTip(tr("Turn the item 90 degrees clockwise (])"));
        box->addWidget(itemTurnLeft_);
        box->addWidget(itemTurnRight_);
        grid->addWidget(turns, row, 0, 1, 2);
        editors_.push_back(itemTurnLeft_);
        editors_.push_back(itemTurnRight_);
        floorOnly_.push_back(turns);
    }
    itemZ_ = addKeyedSpinRow(grid, tr("Bottom height"), 0.0, 100.0, 0.05, tr("Height of the bottom of the item above the floor"));
    itemCentre_ = addKeyedSpinRow(grid, tr("Centre height"), 0.0, 100.0, 0.05,
                                  tr("Height of the middle of the item above the floor"));
    itemTiltX_ = addKeyedSpinRow(grid, tr("Tilt forward"), -plynth::kItemTiltLimit, plynth::kItemTiltLimit, plynth::kItemTiltStep,
                                 tr("Lean about the item's left to right axis, in degrees. Positive tips the top forward"));
    itemTiltY_ = addKeyedSpinRow(grid, tr("Tilt right"), -plynth::kItemTiltLimit, plynth::kItemTiltLimit, plynth::kItemTiltStep,
                                 tr("Lean about the item's front to back axis, in degrees. Positive tips the top to the right"));
    itemRoom_ = addLabelRow(grid, tr("Room"), false);
    itemRoom_->setToolTip(tr("The room the item stands in"));
    itemWall_ = addLabelRow(grid, tr("Wall"));
    itemWall_->setToolTip(tr("The wall the item hangs on"));
    itemOn_ = addLabelRow(grid, tr("Stands on"), false);
    itemOn_->setToolTip(tr("The item this one stands on. It moves with that item. Right click the item on the plan to change it"));
    itemToFloor_ = new QPushButton(tr("Put on floor"), page);
    itemToFloor_->setToolTip(tr("Stand the item on the floor instead of on the item below it"));
    grid->addWidget(itemToFloor_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(itemToFloor_);

    auto* wallButtons = new QWidget(page);
    auto* wallBox = new QHBoxLayout(wallButtons);
    wallBox->setContentsMargins(0, 0, 0, 0);
    wallBox->setSpacing(t.unit() * 2);
    itemMount_ = new QPushButton(tr("Mount on wall"), wallButtons);
    itemMount_->setToolTip(tr("Hang the item flat on the nearest wall"));
    itemTakeOff_ = new QPushButton(tr("Take off wall"), wallButtons);
    itemTakeOff_->setToolTip(tr("Take the item off its wall. It stays where it is"));
    wallBox->addWidget(itemMount_);
    wallBox->addWidget(itemTakeOff_);
    grid->addWidget(wallButtons, grid->rowCount(), 0, 1, 2);
    editors_.push_back(itemMount_);
    editors_.push_back(itemTakeOff_);

    auto* ceilingButtons = new QWidget(page);
    auto* ceilingBox = new QHBoxLayout(ceilingButtons);
    ceilingBox->setContentsMargins(0, 0, 0, 0);
    ceilingBox->setSpacing(t.unit() * 2);
    itemMountCeiling_ = new QPushButton(tr("Mount on ceiling"), ceilingButtons);
    itemMountCeiling_->setToolTip(tr("Hang the item from the ceiling of its room. Its height then follows the ceiling"));
    itemTakeOffCeiling_ = new QPushButton(tr("Take off ceiling"), ceilingButtons);
    itemTakeOffCeiling_->setToolTip(tr("Take the item off the ceiling. It stays where it is"));
    ceilingBox->addWidget(itemMountCeiling_);
    ceilingBox->addWidget(itemTakeOffCeiling_);
    grid->addWidget(ceilingButtons, grid->rowCount(), 0, 1, 2);
    editors_.push_back(itemMountCeiling_);
    editors_.push_back(itemTakeOffCeiling_);

    itemSwap_ = new QPushButton(tr("Swap asset..."), page);
    itemSwap_->setToolTip(tr("Pick another asset for this item. It keeps its place"));
    grid->addWidget(itemSwap_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(itemSwap_);

    itemProblems_ = new QLabel(page);
    itemProblems_->setTextFormat(Qt::PlainText);
    t.setText(itemProblems_, TextRole::Small);
    itemProblems_->setWordWrap(true);
    t.setTone(itemProblems_, Tone::Warning);
    itemProblems_->setToolTip(tr("Warnings about this item"));
    grid->addWidget(itemProblems_, grid->rowCount(), 0, 1, 2);

    InspectorSection* genSection = nullptr;
    QGridLayout* genRows = openSection(grid, tr("Generator"), false, &genSection);
    genSection->setToolTip(tr("The parameters of the generator this item runs"));
    genGroup_ = new QWidget(genRows->parentWidget());
    genGroup_->setToolTip(genSection->toolTip());
    auto* genColumn = new QVBoxLayout(genGroup_);
    genColumn->setContentsMargins(0, 0, 0, 0);
    genColumn->setSpacing(t.unit() * 2);
    genRows->addWidget(genGroup_, genRows->rowCount(), 0, 1, -1);
    genSection->setVisible(false);

    itemLookGroup_ = new ItemLookGroup(document_, controller_, selection_, grid, materialHooks(), this);

    const auto labelOf = [grid](QWidget* widget) -> QWidget* {
        int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
        grid->getItemPosition(grid->indexOf(widget), &row, &column, &rowSpan, &columnSpan);
        QLayoutItem* label = grid->itemAtPosition(row, 0);
        return label != nullptr && label->widget() != widget ? label->widget() : nullptr;
    };
    assetOnly_ = {itemThumb_, itemSwap_, itemLength_, labelOf(itemLength_), itemBreadth_, labelOf(itemBreadth_),
                  itemHeight_, labelOf(itemHeight_), itemSizeButtons_};
    itemSizeLabel_ = labelOf(itemSize_);
    floorOnly_.push_back(itemX_);
    floorOnly_.push_back(itemY_);
    floorOnly_.push_back(itemRotation_);
    wallOnly_.push_back(itemTakeOff_);
    wallOnly_.push_back(itemWall_);

    const auto currentItem = [this]() -> const plynth::Item* {
        const plynth::Floor* floor = controller_.floor();
        if (selection_.kind() != SelectionKind::Item || floor == nullptr)
            return nullptr;
        return plynth::findItem(*floor, selection_.id().toStdString());
    };
    const auto place = [this, currentItem]() {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr || item->wall.has_value())
            return;
        runItemCommand(std::make_unique<plynth::MoveItemCommand>(item->id, plynth::Vec2{itemX_->value(), itemY_->value()},
                                                                 focusKey_));
    };
    connect(itemX_, &QDoubleSpinBox::valueChanged, this, place);
    connect(itemY_, &QDoubleSpinBox::valueChanged, this, place);
    connect(itemRotation_, &QDoubleSpinBox::valueChanged, this, [this, currentItem](double value) {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr || item->wall.has_value())
            return;
        runItemCommand(std::make_unique<plynth::RotateItemCommand>(item->id, plynth::normalizeRotation(value), focusKey_));
    });
    connect(itemZ_, &QDoubleSpinBox::valueChanged, this, [this, currentItem](double value) {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr)
            return;
        runItemCommand(std::make_unique<plynth::SetItemHeightCommand>(item->id, value, focusKey_));
    });
    connect(itemCentre_, &QDoubleSpinBox::valueChanged, this, [this, currentItem](double value) {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr)
            return;
        runItemCommand(std::make_unique<plynth::SetItemHeightCommand>(
            item->id, std::max(0.0, value - item->size.height / 2.0), focusKey_));
    });
    // Sets the size of the selected item from one box. With the lock on the other two sides follow with the same factor.
    const auto sizeEdited = [this, currentItem](int axis, double value) {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr || plynth::isGeneratorItem(*item))
            return;
        plynth::ItemSize size = item->size;
        double* sides[3] = {&size.width, &size.depth, &size.height};
        const double factor = *sides[axis] > 0.0 ? value / *sides[axis] : 1.0;
        if (itemSizeLock_->isChecked()) {
            for (double* side : sides)
                *side = std::clamp(*side * factor, plynth::kItemSizeMin, plynth::kItemSizeMax);
        }
        *sides[axis] = value;
        runItemCommand(std::make_unique<plynth::SetItemSizeCommand>(item->id, size, focusKey_));
    };
    connect(itemLength_, &QDoubleSpinBox::valueChanged, this, [sizeEdited](double value) { sizeEdited(0, value); });
    connect(itemBreadth_, &QDoubleSpinBox::valueChanged, this, [sizeEdited](double value) { sizeEdited(1, value); });
    connect(itemHeight_, &QDoubleSpinBox::valueChanged, this, [sizeEdited](double value) { sizeEdited(2, value); });
    connect(itemSizeLock_, &QPushButton::toggled, this, [this](bool locked) {
        itemSizeLock_->setIcon(icon(locked ? "lock" : "unlock"));
        itemSizeLock_->setToolTip(locked ? tr("Proportions locked: changing one side scales the other two with it. Click to unlock")
                                         : tr("Lock the proportions: changing one side scales the other two with it"));
    });
    connect(itemSizeReset_, &QPushButton::clicked, this, [this, currentItem]() {
        const plynth::Item* item = currentItem();
        if (item == nullptr || plynth::isGeneratorItem(*item) || !item->assetSize.has_value())
            return;
        runItemCommand(std::make_unique<plynth::SetItemSizeCommand>(item->id, std::nullopt));
    });
    connect(itemTurnLeft_, &QPushButton::clicked, this, [this]() { controller_.turnSelectedItem(-plynth::kItemQuarterTurn); });
    connect(itemTurnRight_, &QPushButton::clicked, this, [this]() { controller_.turnSelectedItem(plynth::kItemQuarterTurn); });
    connect(itemToFloor_, &QPushButton::clicked, this, [this, currentItem]() {
        const plynth::Item* item = currentItem();
        if (item == nullptr || !item->on.has_value())
            return;
        runItemCommand(std::make_unique<plynth::SetItemOnCommand>(item->id, std::nullopt));
    });
    connect(itemTiltX_, &QDoubleSpinBox::valueChanged, this, [this, currentItem](double value) {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr)
            return;
        runItemCommand(std::make_unique<plynth::SetItemTiltCommand>(item->id, value, item->tiltY, focusKey_));
    });
    connect(itemTiltY_, &QDoubleSpinBox::valueChanged, this, [this, currentItem](double value) {
        const plynth::Item* item = currentItem();
        if (refreshing_ || item == nullptr)
            return;
        runItemCommand(std::make_unique<plynth::SetItemTiltCommand>(item->id, item->tiltX, value, focusKey_));
    });
    connect(itemMountCeiling_, &QPushButton::clicked, this, &PropertiesPanel::mountItemOnCeiling);
    connect(itemTakeOffCeiling_, &QPushButton::clicked, this, &PropertiesPanel::takeOffCeiling);
    connect(itemTakeOff_, &QPushButton::clicked, this, &PropertiesPanel::takeOffItem);
    connect(itemMount_, &QPushButton::clicked, this, &PropertiesPanel::mountItem);
    connect(itemSwap_, &QPushButton::clicked, this, &PropertiesPanel::swapItemAsset);
    connect(itemUpdate_, &QPushButton::clicked, this, &PropertiesPanel::updateItemSize);
}

// Runs an item command. When the plan refuses it the boxes go back to the real values.
void PropertiesPanel::runItemCommand(std::unique_ptr<plynth::Command> command)
{
    if (!controller_.run(std::move(command)).ok())
        refresh();
}

// Mounts the selected item on the wall core picks for its centre, within the snap radius.
void PropertiesPanel::mountItem()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Item)
        return;
    const plynth::Item* item = plynth::findItem(*floor, selection_.id().toStdString());
    if (item == nullptr)
        return;
    const plynth::Id wall = plynth::nearestWallForMount(*floor, plynth::Vec2{item->x, item->y}, controller_.snapRadiusMetres());
    if (wall.empty()) {
        controller_.showMessage(tr("No wall is near this item. Move it next to a wall first."));
        return;
    }
    runItemCommand(std::make_unique<plynth::SetItemWallCommand>(item->id, wall));
}

// Hangs the selected item from the ceiling of its room.
void PropertiesPanel::mountItemOnCeiling()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Item* item = floor && selection_.kind() == SelectionKind::Item
                                   ? plynth::findItem(*floor, selection_.id().toStdString())
                                   : nullptr;
    if (item != nullptr)
        runItemCommand(std::make_unique<plynth::SetItemCeilingCommand>(item->id, true));
}

// Takes the selected item off the ceiling.
void PropertiesPanel::takeOffCeiling()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Item* item = floor && selection_.kind() == SelectionKind::Item
                                   ? plynth::findItem(*floor, selection_.id().toStdString())
                                   : nullptr;
    if (item != nullptr)
        runItemCommand(std::make_unique<plynth::SetItemCeilingCommand>(item->id, false));
}

// Takes the selected item off its wall.
void PropertiesPanel::takeOffItem()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Item* item = floor && selection_.kind() == SelectionKind::Item
                                   ? plynth::findItem(*floor, selection_.id().toStdString())
                                   : nullptr;
    if (item != nullptr)
        runItemCommand(std::make_unique<plynth::SetItemWallCommand>(item->id, std::nullopt));
}

// Gives the selected item the size its asset has in the library now. A generator item has no asset and is
// left as it is.
void PropertiesPanel::updateItemSize()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Item* item = floor && selection_.kind() == SelectionKind::Item
                                   ? plynth::findItem(*floor, selection_.id().toStdString())
                                   : nullptr;
    plynth::AssetCatalog* catalog = controller_.catalog();
    if (item == nullptr || catalog == nullptr || plynth::isGeneratorItem(*item))
        return;
    const plynth::ItemAsset asset = plynth::itemAssetFor(*catalog, item->asset);
    if (!asset.status.ok()) {
        controller_.showMessage(fromCore(asset.status.message));
        return;
    }
    runItemCommand(std::make_unique<plynth::SwapItemAssetCommand>(item->id, item->asset, asset.size));
}

// Opens the picker beside the panel with the room type of the item. Choosing an asset swaps it in. Nothing
// happens for a generator item.
void PropertiesPanel::swapItemAsset()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Item || controller_.catalog() == nullptr)
        return;
    const plynth::Item* item = plynth::findItem(*floor, selection_.id().toStdString());
    if (item == nullptr || plynth::isGeneratorItem(*item))
        return;
    QString roomType;
    if (item->room.has_value())
        for (const plynth::Room& room : floor->rooms)
            if (room.id == *item->room && room.type.has_value())
                roomType = QString::fromStdString(*room.type);
    PlanCanvas& canvas = controller_.canvas();
    const QPoint button = canvas.mapFromGlobal(itemSwap_->mapToGlobal(QPoint(0, itemSwap_->height() / 2)));
    const plynth::Id itemId = item->id;
    controller_.pickAsset(&canvas, QPoint(canvas.width() - 4, button.y()), roomType, [this, itemId](const QString& assetId) {
        plynth::AssetCatalog* catalog = controller_.catalog();
        if (catalog == nullptr)
            return;
        const plynth::ItemAsset asset = plynth::itemAssetFor(*catalog, assetId.toStdString());
        if (!asset.status.ok()) {
            controller_.showMessage(fromCore(asset.status.message));
            return;
        }
        runItemCommand(std::make_unique<plynth::SwapItemAssetCommand>(itemId, assetId.toStdString(), asset.size));
    });
}

// Fills the page for a selected item.
void PropertiesPanel::refreshItem()
{
    const Theme& t = Theme::instance();
    const plynth::Floor* floor = controller_.floor();
    const plynth::Item* item = floor ? plynth::findItem(*floor, selection_.id().toStdString()) : nullptr;
    if (item == nullptr)
        return;
    plynth::AssetCatalog* catalog = controller_.catalog();
    const bool isGenerator = plynth::isGeneratorItem(*item);
    LibraryHost* host = controller_.library();
    const plynth::GeneratorInfo* generatorInfo =
        isGenerator && host != nullptr ? host->generators().find(item->generator->name) : nullptr;
    for (QWidget* widget : assetOnly_)
        if (widget != nullptr)
            widget->setVisible(!isGenerator);
    if (InspectorSection* section = sectionOf(genGroup_))
        section->setVisible(isGenerator);
    std::optional<plynth::AssetRecord> record;
    if (catalog != nullptr && !isGenerator)
        record = catalog->asset(item->asset);

    QString name = assetNiceName(catalog, item->asset);
    if (isGenerator)
        name = fromCore(generatorInfo != nullptr ? generatorInfo->name : item->generator->name);
    itemName_->setText(item->wall.has_value() ? tr("%1 on a wall").arg(name) : name);
    itemAsset_->setText(fromCore(item->asset));
    itemName_->setToolTip(isGenerator ? name : tr("%1. The asset id is %2.").arg(name, fromCore(item->asset)));
    {
        const plynth::ItemSize library = plynth::itemAssetSize(*item);
        itemSize_->setText(AssetPreview::sizeText(plynth::AssetSize{library.width, library.depth, library.height}));
        const bool resized = item->assetSize.has_value() && !isGenerator;
        itemSize_->setVisible(resized);
        if (itemSizeLabel_ != nullptr)
            itemSizeLabel_->setVisible(resized);
        setSpin(itemLength_, item->size.width);
        setSpin(itemBreadth_, item->size.depth);
        setSpin(itemHeight_, item->size.height);
        itemSizeReset_->setEnabled(resized);
    }

    QPixmap pixmap;
    if (!isGenerator && record && record->state != plynth::AssetState::Broken && record->thumbnail == plynth::ThumbnailState::Ok)
        pixmap = AssetPreview::loadPixmap(QString::fromStdWString(record->thumbFile.wstring()), 128, devicePixelRatioF());
    if (isGenerator) {
        itemThumb_->setPixmap(QPixmap());
    } else if (!pixmap.isNull()) {
        itemThumb_->setText(QString());
        t.setTone(itemThumb_, Tone::Neutral);
        itemThumb_->setPixmap(pixmap);
    } else {
        QString text = tr("No thumbnail");
        Tone tone = Tone::Neutral;
        if (catalog != nullptr && !record) {
            text = tr("Missing asset");
            tone = Tone::Warning;
        } else if (record && record->state == plynth::AssetState::Broken) {
            text = tr("Broken");
            tone = Tone::Warning;
        } else if (record && record->thumbnail == plynth::ThumbnailState::Failed) {
            text = tr("Render failed");
            tone = Tone::Warning;
        } else if (record) {
            text = tr("Rendering");
        }
        itemThumb_->setPixmap(QPixmap());
        itemThumb_->setText(text);
        t.setTone(itemThumb_, tone);
    }

    QStringList state;
    bool sizeChanged = false;
    QStringList others;
    bool generatorChanged = false;
    const plynth::AssetLookup lookup = catalog != nullptr ? plynth::assetLookupFor(*catalog) : plynth::AssetLookup();
    const plynth::GeneratorItemLookup generatorLookup =
        isGenerator && host != nullptr ? plynth::generatorItemLookupFor(host->generators(), host->addonCache())
                                       : plynth::GeneratorItemLookup();
    const plynth::AssetMountLookup mountLookup = catalog != nullptr ? plynth::assetMountLookupFor(*catalog) : plynth::AssetMountLookup();
    for (const plynth::ItemProblem& problem : plynth::checkItem(*floor, *item, lookup, generatorLookup, mountLookup)) {
        if (problem.kind == plynth::ItemProblemKind::GeneratorChanged)
            generatorChanged = true;
        else if (problem.kind == plynth::ItemProblemKind::MissingGenerator ||
                 problem.kind == plynth::ItemProblemKind::GeneratorUnavailable) {
        } else if (problem.kind == plynth::ItemProblemKind::MissingAsset)
            state << tr("Missing asset");
        else if (problem.kind == plynth::ItemProblemKind::SizeChanged) {
            state << tr("Size in library differs");
            sizeChanged = true;
        } else
            others << fromCore(problem.message);
    }
    itemState_->setText(state.join(QStringLiteral(". ")));
    itemState_->setVisible(!state.isEmpty());
    itemUpdate_->setVisible(sizeChanged && !isGenerator);
    itemProblems_->setText(others.join(QLatin1Char('\n')));
    itemProblems_->setVisible(!others.isEmpty());

    if (isGenerator)
        refreshGenerator(*item, generatorInfo, generatorChanged);
    setSpin(itemX_, item->x);
    setSpin(itemY_, item->y);
    setSpin(itemRotation_, item->rotation);
    setSpin(itemZ_, item->z);
    itemCentre_->setMinimum(item->size.height / 2.0);
    setSpin(itemCentre_, plynth::itemCentreHeight(*item));
    setSpin(itemTiltX_, item->tiltX);
    setSpin(itemTiltY_, item->tiltY);
    itemZ_->setReadOnly(item->onCeiling);
    itemCentre_->setReadOnly(item->onCeiling);

    QString roomText = tr("None");
    QString roomTip = tr("The room the item stands in");
    if (item->room.has_value()) {
        roomText = tr("A room");
        for (const plynth::Room& room : floor->rooms)
            if (room.id == *item->room) {
                roomText = fromCore(plynth::roomDisplayName(*floor, room));
                roomTip = tr("The room this item stands in. Its id is %1.").arg(fromCore(room.id));
            }
    }
    itemRoom_->setText(roomText);
    itemRoom_->setToolTip(roomTip);
    const bool onWall = item->wall.has_value();
    itemWall_->setText(onWall ? tr("Wall") : QString());
    itemWall_->setToolTip(onWall ? tr("The wall this item hangs on. Its id is %1.").arg(fromCore(*item->wall))
                                  : tr("The wall the item hangs on"));
    QString onText = tr("Floor");
    if (item->on.has_value()) {
        onText = tr("An item");
        if (const plynth::Item* lower = plynth::findItem(*floor, *item->on))
            onText = controller_.itemName(*lower);
    }
    itemOn_->setText(onText);
    for (QWidget* widget : floorOnly_)
        widget->setVisible(!onWall);
    for (QWidget* widget : wallOnly_)
        widget->setVisible(onWall);
    itemMount_->setVisible(!onWall && !item->onCeiling);
    itemMountCeiling_->setVisible(!onWall && !item->onCeiling);
    itemTakeOffCeiling_->setVisible(item->onCeiling);
    itemOn_->setVisible(!onWall);
    itemToFloor_->setVisible(!onWall && item->on.has_value());
    // The rows of a wall item and the labels of the hidden rows follow their editors.
    for (QWidget* widget : {static_cast<QWidget*>(itemX_), static_cast<QWidget*>(itemY_), static_cast<QWidget*>(itemRotation_),
                            static_cast<QWidget*>(itemOn_)})
        if (auto* grid = qobject_cast<QGridLayout*>(widget->parentWidget()->layout())) {
            const int index = grid->indexOf(widget);
            int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
            grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
            if (QLayoutItem* label = grid->itemAtPosition(row, 0))
                if (label->widget() != nullptr)
                    label->widget()->setVisible(!onWall);
        }
    for (QWidget* widget : {static_cast<QWidget*>(itemWall_)})
        if (auto* grid = qobject_cast<QGridLayout*>(widget->parentWidget()->layout())) {
            const int index = grid->indexOf(widget);
            int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
            grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
            if (QLayoutItem* label = grid->itemAtPosition(row, 0))
                if (label->widget() != nullptr)
                    label->widget()->setVisible(onWall);
        }
}

namespace {

// The text of one stored parameter value.
QString valueText(const plynth::GeneratorValue& value)
{
    return fromCore(plynth::generatorValueText(value));
}

}

// Builds the rows of the Generator group for one item. Called again only when the item, the generator or its
// declaration changes, so a box keeps the focus while it is edited.
void PropertiesPanel::buildGeneratorBody(const plynth::Item& item, const plynth::GeneratorInfo* info)
{
    const Theme& t = Theme::instance();
    if (genBody_ != nullptr) {
        genBody_->hide();
        genBody_->deleteLater();
    }
    genRows_.clear();
    genBody_ = new QWidget(genGroup_);
    genGroup_->layout()->addWidget(genBody_);
    auto* grid = new QGridLayout(genBody_);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(t.unit() * 3);
    grid->setVerticalSpacing(t.unit() * 2);
    grid->setColumnStretch(1, 1);

    genName_ = new QLabel(genBody_);
    t.setText(genName_, TextRole::Label);
    genName_->setWordWrap(true);
    genName_->setToolTip(tr("The name of the generator"));
    genName_->setVisible(false);
    grid->addWidget(genName_, 0, 0, 1, 2);
    genDescription_ = new QLabel(genBody_);
    t.setText(genDescription_, TextRole::Small);
    genDescription_->setWordWrap(true);
    t.setRole(genDescription_, Role::Hint);
    genDescription_->setToolTip(tr("What the generator makes"));
    grid->addWidget(genDescription_, 1, 0, 1, 2);

    const auto addLabel = [&](const QString& text, const QString& tip) {
        auto* name = new QLabel(text, genBody_);
        t.setText(name, TextRole::Label);
        t.setRole(name, Role::Hint);
        name->setToolTip(tip);
        return name;
    };
    if (info != nullptr) {
        for (const plynth::GeneratorParam& param : info->params) {
            const QString label = fromCore(param.label);
            const QString tip = param.help.empty() ? label : fromCore(param.help);
            const std::string id = param.id;
            QWidget* editor = nullptr;
            switch (param.type) {
            case plynth::GeneratorParamType::Number: {
                auto* spin = new QDoubleSpinBox(genBody_);
                const bool degrees = param.unit == plynth::GeneratorUnit::Degrees;
                spin->setDecimals(degrees ? 1 : 3);
                spin->setRange(param.min.value_or(-100000.0), param.max.value_or(100000.0));
                spin->setSingleStep(param.step > 0.0 ? param.step
                                    : param.unit == plynth::GeneratorUnit::Metres ? 0.01
                                    : degrees ? 1.0 : 0.1);
                if (param.unit == plynth::GeneratorUnit::Metres)
                    spin->setSuffix(tr(" m"));
                else if (degrees)
                    spin->setSuffix(tr(" deg"));
                spin->setKeyboardTracking(false);
                t.setText(spin, TextRole::Mono);
                spin->setStyle(t.controlStyle());
                connect(spin, &QDoubleSpinBox::valueChanged, this, [this, id](double value) {
                    if (!refreshing_)
                        editGeneratorParam(id, plynth::GeneratorValue{value});
                });
                editor = spin;
                break;
            }
            case plynth::GeneratorParamType::Integer: {
                auto* spin = new QSpinBox(genBody_);
                spin->setRange(static_cast<int>(param.min.value_or(-100000.0)),
                               static_cast<int>(param.max.value_or(100000.0)));
                spin->setSingleStep(param.step >= 1.0 ? static_cast<int>(param.step) : 1);
                spin->setKeyboardTracking(false);
                t.setText(spin, TextRole::Mono);
                spin->setStyle(t.controlStyle());
                connect(spin, &QSpinBox::valueChanged, this, [this, id](int value) {
                    if (!refreshing_)
                        editGeneratorParam(id, plynth::GeneratorValue{static_cast<double>(value)});
                });
                editor = spin;
                break;
            }
            case plynth::GeneratorParamType::Boolean: {
                auto* box = new QCheckBox(genBody_);
                t.setText(box, TextRole::Body);
                connect(box, &QCheckBox::toggled, this, [this, id](bool on) {
                    if (!refreshing_)
                        editGeneratorParam(id, plynth::GeneratorValue{on});
                });
                editor = box;
                break;
            }
            case plynth::GeneratorParamType::Choice: {
                auto* combo = new QComboBox(genBody_);
                t.setText(combo, TextRole::Body);
                combo->setStyle(t.controlStyle());
                for (const plynth::GeneratorChoice& choice : param.choices)
                    combo->addItem(fromCore(choice.label), fromCore(choice.id));
                connect(combo, &QComboBox::activated, this, [this, id, combo](int index) {
                    if (!refreshing_)
                        editGeneratorParam(id, plynth::GeneratorValue{combo->itemData(index).toString().toStdString()});
                });
                combo->installEventFilter(this);
                editor = combo;
                break;
            }
            case plynth::GeneratorParamType::Material: {
                auto* row = new MaterialRow(genBody_);
                connect(row, &QAbstractButton::clicked, this, [this, id, row]() {
                    LibraryHost* library = controller_.library();
                    if (library == nullptr || !library->materialCatalog()) {
                        controller_.showMessage(LibraryHost::noLibraryReason());
                        return;
                    }
                    const plynth::Floor* floor = controller_.floor();
                    const plynth::Item* current =
                        floor ? plynth::findItem(*floor, selection_.id().toStdString()) : nullptr;
                    const plynth::GeneratorValue* value =
                        current && current->generator ? plynth::findGeneratorValue(current->generator->params, id) : nullptr;
                    QString currentId;
                    if (value != nullptr && std::holds_alternative<std::string>(*value))
                        currentId = fromCore(std::get<std::string>(*value));
                    pickGeneratorParam_ = id;
                    pickDormer_ = 0;
                    pickOwn_ = nullptr;
                    const QPoint anchor(mapTo(window(), QPoint(0, 0)).x(), row->mapTo(window(), QPoint(0, 0)).y());
                    ensurePicker()->openAt(anchor, tr("No material"), currentId);
                });
                editor = row;
                break;
            }
            }
            editor->setToolTip(tip);
            // As for the fixed boxes of the panel: the wheel scrolls the page unless the box has focus.
            if (qobject_cast<QAbstractSpinBox*>(editor) != nullptr || qobject_cast<QComboBox*>(editor) != nullptr)
                editor->setFocusPolicy(Qt::StrongFocus);
            if (qobject_cast<QAbstractSpinBox*>(editor) != nullptr) {
                editor->installEventFilter(this);
                if (auto* edit = editor->findChild<QLineEdit*>())
                    edit->installEventFilter(this);
            }
            const int row = grid->rowCount();
            grid->addWidget(addLabel(label, tip), row, 0, Qt::AlignVCenter);
            grid->addWidget(editor, row, 1);
            genRows_.push_back({param.id, param.type, editor});
        }
    } else if (item.generator) {
        for (const plynth::GeneratorParamValue& stored : item.generator->params) {
            auto* value = new QLabel(valueText(stored.value), genBody_);
            t.setText(value, TextRole::Mono);
            value->setToolTip(tr("The value stored in the plan"));
            const int row = grid->rowCount();
            grid->addWidget(addLabel(fromCore(stored.id), tr("A parameter value stored in the plan")), row, 0,
                            Qt::AlignTop);
            grid->addWidget(value, row, 1, Qt::AlignTop);
        }
    }

    genSize_ = new QLabel(genBody_);
    t.setText(genSize_, TextRole::Mono);
    genSize_->setToolTip(tr("Width, depth and height the generator makes with these values"));
    const int sizeRow = grid->rowCount();
    grid->addWidget(addLabel(tr("Size"), tr("Width, depth and height the generator makes with these values")), sizeRow,
                    0, Qt::AlignTop);
    grid->addWidget(genSize_, sizeRow, 1, Qt::AlignTop);

    genNote_ = new QLabel(genBody_);
    t.setText(genNote_, TextRole::Small);
    genNote_->setWordWrap(true);
    t.setTone(genNote_, Tone::Warning);
    genNote_->setToolTip(tr("What is wrong with this generator"));
    grid->addWidget(genNote_, grid->rowCount(), 0, 1, 2);

    auto* buttons = new QWidget(genBody_);
    auto* box = new QHBoxLayout(buttons);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(t.unit() * 2);
    genReset_ = new QPushButton(tr("Reset to defaults"), buttons);
    genReset_->setToolTip(tr("Give every parameter of this item its default value"));
    genUpdate_ = new QPushButton(tr("Update"), buttons);
    genUpdate_->setToolTip(tr("Fit the stored values to the generator as it is now"));
    box->addWidget(genReset_);
    box->addWidget(genUpdate_);
    box->addStretch(1);
    grid->addWidget(buttons, grid->rowCount(), 0, 1, 2);
    connect(genReset_, &QPushButton::clicked, this, &PropertiesPanel::resetGenerator);
    connect(genUpdate_, &QPushButton::clicked, this, &PropertiesPanel::updateGenerator);
}

// Fills the Generator group from the item's stored values.
void PropertiesPanel::refreshGenerator(const plynth::Item& item, const plynth::GeneratorInfo* info, bool changed)
{
    const Theme& t = Theme::instance();
    QString key = fromCore(item.id) + QLatin1Char('|') + fromCore(item.generator->name) + QLatin1Char('|');
    if (info == nullptr) {
        key += QStringLiteral("missing");
    } else {
        for (const plynth::GeneratorParam& param : info->params)
            key += fromCore(param.id) + QLatin1Char(':') + QString::number(static_cast<int>(param.type)) +
                   QLatin1Char(':') + QString::number(param.choices.size()) + QLatin1Char(',');
    }
    if (key != genKey_ || genBody_ == nullptr) {
        genKey_ = key;
        buildGeneratorBody(item, info);
    }
    genName_->setText(fromCore(info != nullptr ? info->name : item.generator->name));
    genDescription_->setText(info != nullptr ? fromCore(info->description) : QString());
    genDescription_->setVisible(info != nullptr && !info->description.empty());
    genSize_->setText(AssetPreview::sizeText(plynth::AssetSize{item.size.width, item.size.depth, item.size.height}));

    plynth::MaterialCatalog* materials = controller_.library() ? controller_.library()->materialCatalog() : nullptr;
    for (const GeneratorRow& row : genRows_) {
        const plynth::GeneratorValue* value = plynth::findGeneratorValue(item.generator->params, row.id);
        const plynth::GeneratorParam* param = info != nullptr ? info->findParam(row.id) : nullptr;
        row.editor->setEnabled(!document_.isReadOnly() && !changed);
        if (param == nullptr)
            continue;
        const bool before = row.editor->blockSignals(true);
        const auto number = [&]() {
            return value && std::holds_alternative<double>(*value) ? std::get<double>(*value)
                                                                    : std::get<double>(param->defaultValue);
        };
        switch (row.type) {
        case plynth::GeneratorParamType::Number:
            if (auto* spin = qobject_cast<QDoubleSpinBox*>(row.editor))
                spin->setValue(number());
            break;
        case plynth::GeneratorParamType::Integer:
            if (auto* spin = qobject_cast<QSpinBox*>(row.editor))
                spin->setValue(static_cast<int>(number()));
            break;
        case plynth::GeneratorParamType::Boolean:
            if (auto* box = qobject_cast<QCheckBox*>(row.editor))
                box->setChecked(value && std::holds_alternative<bool>(*value) && std::get<bool>(*value));
            break;
        case plynth::GeneratorParamType::Choice:
            if (auto* combo = qobject_cast<QComboBox*>(row.editor))
                combo->setCurrentIndex(value && std::holds_alternative<std::string>(*value)
                                           ? std::max(0, combo->findData(fromCore(std::get<std::string>(*value))))
                                           : 0);
            break;
        case plynth::GeneratorParamType::Material:
            if (auto* material = qobject_cast<MaterialRow*>(row.editor)) {
                const std::string id =
                    value && std::holds_alternative<std::string>(*value) ? std::get<std::string>(*value) : std::string();
                if (id.empty()) {
                    material->setContent(QPixmap(), tr("No material"), tr("neutral look"), QString());
                } else {
                    const std::optional<plynth::MaterialRecord> record = materials ? materials->material(id) : std::nullopt;
                    if (!record) {
                        material->setContent(QPixmap(), fromCore(plynth::materialDisplayName(materials, id)), QString(),
                                             materials == nullptr ? tr("No library") : tr("not in the library"));
                    } else {
                        QPixmap swatch;
                        if (record->state != plynth::MaterialState::Broken &&
                            record->thumbnail == plynth::ThumbnailState::Ok)
                            swatch = AssetPreview::loadPixmap(QString::fromStdWString(record->thumbFile.wstring()),
                                                              t.materialSwatch(), devicePixelRatioF());
                        material->setContent(swatch, fromCore(record->name), QString(),
                                             record->state == plynth::MaterialState::Broken ? tr("broken") : QString());
                    }
                }
            }
            break;
        }
        row.editor->blockSignals(before);
    }

    QString note;
    if (info == nullptr) {
        note = tr("The generator %1 is not in the library. Its values are kept.").arg(fromCore(item.generator->name));
    } else {
        const plynth::GeneratorState state = plynth::generatorState(*info, controller_.library()->addonCache());
        note = fromCore(state.message);
        if (changed)
            note += (note.isEmpty() ? QString() : QStringLiteral(" ")) +
                    tr("The generator changed since this item was placed. Press Update to fit it.");
    }
    genNote_->setText(note);
    genNote_->setVisible(!note.isEmpty());
    genReset_->setVisible(info != nullptr);
    genReset_->setEnabled(!document_.isReadOnly());
    genUpdate_->setVisible(info != nullptr && changed);
    genUpdate_->setEnabled(!document_.isReadOnly());
}

// For checks only: parses "id=value" like the command line does and runs the edit through the same path as a box.
bool PropertiesPanel::setGeneratorParamText(const QString& assignment, QString* message)
{
    const plynth::Item* item = selectedGeneratorItem();
    LibraryHost* host = controller_.library();
    const qsizetype at = assignment.indexOf(QLatin1Char('='));
    if (item == nullptr || host == nullptr || at <= 0) {
        *message = tr("Select a generator item and give id=value.");
        return false;
    }
    const plynth::GeneratorInfo* info = host->generators().find(item->generator->name);
    const std::string id = assignment.left(at).toStdString();
    const plynth::GeneratorParam* param = info != nullptr ? info->findParam(id) : nullptr;
    if (param == nullptr) {
        *message = tr("The generator has no parameter %1.").arg(assignment.left(at));
        return false;
    }
    const plynth::GeneratorValueRead read = plynth::parseGeneratorValue(*param, assignment.mid(at + 1).toStdString());
    if (!read.status.ok()) {
        *message = fromCore(read.status.message);
        return false;
    }
    static std::string lastCheckParam;
    if (id != lastCheckParam) {
        genFocusKey_ = controller_.nextMergeKey();
        lastCheckParam = id;
    }
    editGeneratorParam(id, read.value);
    return true;
}

// The generator item that is selected, or null.
const plynth::Item* PropertiesPanel::selectedGeneratorItem() const
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Item* item = floor && selection_.kind() == SelectionKind::Item
                                   ? plynth::findItem(*floor, selection_.id().toStdString())
                                   : nullptr;
    return item != nullptr && item->generator ? item : nullptr;
}

// Changes one parameter of the selected generator item. One visit to a box is one undo step. Only the value
// changed here is checked against the materials catalog, as "plynth item params" checks the values it is given.
void PropertiesPanel::editGeneratorParam(const std::string& paramId, const plynth::GeneratorValue& value)
{
    LibraryHost* host = controller_.library();
    const plynth::Item* item = selectedGeneratorItem();
    if (item == nullptr || host == nullptr)
        return;
    const plynth::GeneratorInfo* info = host->generators().find(item->generator->name);
    if (info == nullptr)
        return;
    const plynth::Status materials =
        plynth::checkGeneratorMaterials(*info, {plynth::GeneratorParamValue{paramId, value}}, host->materialCatalog());
    if (!materials.ok()) {
        controller_.showMessage(fromCore(materials.message));
        return;
    }
    std::vector<plynth::GeneratorParamValue> params = item->generator->params;
    plynth::Status status = plynth::setGeneratorParam(*info, params, paramId, value);
    plynth::GeneratorPlacement placement;
    if (status.ok()) {
        placement = plynth::makeGeneratorUse(*info, params);
        status = placement.status;
    }
    if (!status.ok()) {
        controller_.showMessage(fromCore(status.message));
        refresh();
        return;
    }
    const int key = genFocusKey_ != 0 ? genFocusKey_ : controller_.nextMergeKey();
    runItemCommand(std::make_unique<plynth::SetItemGeneratorCommand>(item->id, placement.use, placement.size, key));
}

// Gives the selected generator item the default value of every parameter.
void PropertiesPanel::resetGenerator()
{
    LibraryHost* host = controller_.library();
    const plynth::Item* item = selectedGeneratorItem();
    if (item == nullptr || host == nullptr)
        return;
    const plynth::GeneratorInfo* info = host->generators().find(item->generator->name);
    if (info == nullptr)
        return;
    const plynth::GeneratorPlacement placement =
        plynth::makeGeneratorUse(*info, plynth::defaultGeneratorParams(*info, controller_.floor()->ceilingHeight));
    if (!placement.status.ok()) {
        controller_.showMessage(fromCore(placement.status.message));
        return;
    }
    runItemCommand(std::make_unique<plynth::SetItemGeneratorCommand>(item->id, placement.use, placement.size,
                                                                     controller_.nextMergeKey()));
}

// Fits the stored values to the generator as it is now.
void PropertiesPanel::updateGenerator()
{
    LibraryHost* host = controller_.library();
    const plynth::Item* item = selectedGeneratorItem();
    if (item == nullptr || host == nullptr)
        return;
    const plynth::GeneratorInfo* info = host->generators().find(item->generator->name);
    if (info == nullptr)
        return;
    const plynth::GeneratorParamsFit fit =
        plynth::fitGeneratorParams(*info, item->generator->params, controller_.floor()->ceilingHeight);
    const plynth::GeneratorPlacement placement = plynth::makeGeneratorUse(*info, fit.params);
    if (!placement.status.ok()) {
        controller_.showMessage(fromCore(placement.status.message));
        return;
    }
    runItemCommand(std::make_unique<plynth::SetItemGeneratorCommand>(item->id, placement.use, placement.size,
                                                                     controller_.nextMergeKey()));
}

}
