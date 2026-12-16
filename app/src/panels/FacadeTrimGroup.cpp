#include "FacadeTrimGroup.h"

#include "document/Selection.h"
#include "inspector/Sections.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"
#include "widgets/EmptyState.h"

#include <plynth/core/Document.h>
#include <plynth/core/DisplayNames.h>
#include <plynth/core/FacadeTrim.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/BandCommands.h>
#include <plynth/core/commands/FrameCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    return row;
}

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    t.setText(value, TextRole::Mono);
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// Adds a row with a metre spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.01);
    spin->setSuffix(QObject::tr(" m"));
    t.setText(spin, TextRole::Mono);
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
    t.setText(combo, TextRole::Body);
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    return combo;
}

// Adds a check box in the right column.
QCheckBox* addCheck(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(text, grid->parentWidget());
    t.setText(box, TextRole::Body);
    box->setStyle(t.controlStyle());
    box->setToolTip(tip);
    grid->addWidget(box, grid->rowCount(), 1);
    return box;
}

// Adds a button that spans the page.
QPushButton* addButton(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* button = new QPushButton(text, grid->parentWidget());
    t.setText(button, TextRole::Body);
    button->setToolTip(tip);
    grid->addWidget(button, grid->rowCount(), 0, 1, 2);
    return button;
}

// The name label and the control of the row that holds a control, so both can be shown or hidden together.
void addRowWidgets(QGridLayout* grid, QWidget* control, std::vector<QWidget*>& into)
{
    int row = 0;
    int column = 0;
    int rowSpan = 0;
    int columnSpan = 0;
    const int index = grid->indexOf(control);
    if (index < 0)
        return;
    grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
    if (QLayoutItem* name = grid->itemAtPosition(row, 0))
        if (name->widget() != nullptr && name->widget() != control)
            into.push_back(name->widget());
    into.push_back(control);
}

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

// Fills a combo box with the trim profiles, behind a "Plain box" entry when asked. The data is the profile id.
void fillProfiles(QComboBox* combo, bool plainBox)
{
    if (plainBox)
        combo->addItem(QObject::tr("Plain box"), QString());
    for (const plynth::TrimProfile* profile : plynth::allTrimProfiles()) {
        const std::string_view id = profile->id();
        const std::string_view name = profile->name();
        combo->addItem(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())),
                       QString::fromUtf8(id.data(), static_cast<qsizetype>(id.size())));
    }
}

// The name of a trim profile for text, or its id when it is not registered.
QString profileText(const std::string& id)
{
    const plynth::TrimProfile* profile = plynth::findTrimProfile(id);
    if (profile == nullptr)
        return fromCore(id);
    const std::string_view name = profile->name();
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

// Selects the entry of a combo box that has this data, the first one when none has.
void setCombo(QComboBox* combo, const QString& data)
{
    const QSignalBlocker blocker(combo);
    combo->setCurrentIndex(std::max(0, combo->findData(data)));
}

}

// Adds the rows of the part and connects each one to an edit.
FacadeTrimGroup::FacadeTrimGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                                 QGridLayout* grid, Part part, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection), part_(part)
{
    grid = openSection(grid, tr("Facade trim"), part_ != Part::BandPage);
    if (part_ == Part::Frame) {
        buildFrame(grid);
        return;
    }
    buildBandList(grid);
    if (part_ == Part::BandPage)
        buildBandFields(grid);
    if (part_ == Part::WallBands)
        buildPlanFrames(grid);
}

// The frames of the plan: a list, the buttons to add and remove one and the fields of the picked frame.
void FacadeTrimGroup::buildPlanFrames(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    grid = openSection(grid, tr("Frames"), true);
    planFrameList_ = new QListWidget(grid->parentWidget());
    t.setText(planFrameList_, TextRole::Body);
    planFrameList_->setMaximumHeight(t.unit() * 30);
    planFrameList_->setToolTip(tr("The projecting frames of this plan. Pick one to edit it."));
    grid->addWidget(planFrameList_, grid->rowCount(), 0, 1, 2);
    planFramesEmpty_ = new EmptyState("opening", tr("No frames in this plan yet."), grid->parentWidget());
    planFramesEmpty_->setToolTip(planFrameList_->toolTip());
    planFramesEmpty_->setVisible(false);
    grid->addWidget(planFramesEmpty_, grid->rowCount(), 0, 1, 2);
    addPlanFrame_ = addButton(grid, tr("Add frame on this wall"),
                              tr("Add a projecting frame on the outside face of the selected wall."));
    removePlanFrame_ = addButton(grid, tr("Remove frame"), tr("Remove the picked frame."));
    pfStart_ = addSpin(grid, tr("Start"), 0.0, 1000.0, tr("Where the frame starts along the wall."));
    pfEnd_ = addSpin(grid, tr("End"), 0.0, 1000.0, tr("Where the frame ends along the wall."));
    pfFrom_ = addCombo(grid, tr("From floor"), tr("The lowest floor the frame covers."));
    pfTo_ = addCombo(grid, tr("To floor"), tr("The highest floor the frame covers."));
    pfDepth_ = addSpin(grid, tr("Depth"), 0.01, 3.0, tr("How far the frame stands out from the wall face."));
    pfThickness_ = addSpin(grid, tr("Thickness"), 0.02, 2.0, tr("Width of each side of the frame seen from the front."));
    pfSide_ = addCombo(grid, tr("Side"),
                       tr("The face of the wall the frame stands on. Auto picks the face that looks into no room."));
    pfSide_->addItem(tr("Auto"), QString());
    pfSide_->addItem(tr("Left"), QStringLiteral("left"));
    pfSide_->addItem(tr("Right"), QStringLiteral("right"));
    pfTop_ = addCheck(grid, tr("Top side"), tr("Close the frame along its top."));
    pfBottom_ = addCheck(grid, tr("Bottom side"), tr("Close the frame along its bottom."));

    for (QWidget* control : std::initializer_list<QWidget*>{pfStart_, pfEnd_, pfFrom_, pfTo_, pfDepth_, pfThickness_, pfSide_})
        addRowWidgets(grid, control, planFrameRows_);
    planFrameRows_.push_back(pfTop_);
    planFrameRows_.push_back(pfBottom_);
    for (QWidget* control : std::initializer_list<QWidget*>{planFrameList_, addPlanFrame_, removePlanFrame_, pfStart_, pfEnd_,
                                                           pfFrom_, pfTo_, pfDepth_, pfThickness_, pfSide_, pfTop_, pfBottom_})
        editors_.push_back(control);
    for (QDoubleSpinBox* spin : {pfStart_, pfEnd_, pfDepth_, pfThickness_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(planFrameList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (refreshing_ || item == nullptr)
            return;
        pickedFrame_ = item->data(Qt::UserRole).toString().toStdString();
        refresh();
        emit picked();
    });
    connect(addPlanFrame_, &QPushButton::clicked, this, [this]() { addPlanFrame(); });
    connect(removePlanFrame_, &QPushButton::clicked, this, [this]() { removePlanFrame(); });
    connect(pfStart_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editPlanFrame([v](plynth::FacadeFrame& f) { f.start = v; }, true); });
    connect(pfEnd_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editPlanFrame([v](plynth::FacadeFrame& f) { f.end = v; }, true); });
    connect(pfFrom_, &QComboBox::activated, this, [this](int index) {
        const std::string id = pfFrom_->itemData(index).toString().toStdString();
        editPlanFrame([id](plynth::FacadeFrame& f) { f.fromFloor = id; }, false);
    });
    connect(pfTo_, &QComboBox::activated, this, [this](int index) {
        const std::string id = pfTo_->itemData(index).toString().toStdString();
        editPlanFrame([id](plynth::FacadeFrame& f) { f.toFloor = id; }, false);
    });
    connect(pfDepth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editPlanFrame([v](plynth::FacadeFrame& f) { f.depth = v; }, true); });
    connect(pfThickness_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editPlanFrame([v](plynth::FacadeFrame& f) { f.thickness = v; }, true); });
    connect(pfSide_, &QComboBox::activated, this, [this](int index) {
        const std::optional<plynth::WallSide> side = plynth::wallSideFromName(pfSide_->itemData(index).toString().toStdString());
        editPlanFrame([side](plynth::FacadeFrame& f) { f.side = side; }, false);
    });
    connect(pfTop_, &QCheckBox::clicked, this, [this](bool on) { editPlanFrame([on](plynth::FacadeFrame& f) { f.top = on; }, false); });
    connect(pfBottom_, &QCheckBox::clicked, this,
            [this](bool on) { editPlanFrame([on](plynth::FacadeFrame& f) { f.bottom = on; }, false); });
}

// The frame picked in the list, or null when it is gone.
const plynth::FacadeFrame* FacadeTrimGroup::pickedPlanFrame() const
{
    return pickedFrame_.empty() ? nullptr : plynth::findFrame(document_.plan(), pickedFrame_);
}

// Runs SetFrameCommand with the picked frame after a change, merged and reverted like the other edits.
void FacadeTrimGroup::editPlanFrame(const std::function<void(plynth::FacadeFrame&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::FacadeFrame* frame = pickedPlanFrame();
    if (frame == nullptr)
        return;
    plynth::FacadeFrame values = *frame;
    change(values);
    if (values == *frame)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = frame->id;
    if (!controller_.run(std::make_unique<plynth::SetFrameCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Adds a frame on the selected wall, over its whole length and its own floor, and picks it.
void FacadeTrimGroup::addPlanFrame()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || selection_.kind() != SelectionKind::Wall)
        return;
    const plynth::Wall* wall = plynth::findWall(*floor, selection_.id().toStdString());
    if (wall == nullptr)
        return;
    plynth::FacadeFrame frame;
    frame.wall = wall->id;
    frame.start = 0.0;
    const double length = plynth::wallLength(*floor, *wall);
    frame.end = length > 0.0 ? length : 1.0;
    frame.fromFloor = floor->id;
    frame.toFloor = floor->id;
    auto command = std::make_unique<plynth::AddFrameCommand>(frame);
    const plynth::AddFrameCommand* added = command.get();
    if (!controller_.run(std::move(command)).ok())
        return;
    pickedFrame_ = added->newFrameId();
    refresh();
}

// Removes the picked frame.
void FacadeTrimGroup::removePlanFrame()
{
    const plynth::FacadeFrame* frame = pickedPlanFrame();
    if (frame == nullptr)
        return;
    const plynth::Id id = frame->id;
    if (!controller_.run(std::make_unique<plynth::RemoveFrameCommand>(id)).ok())
        return;
    pickedFrame_.clear();
    refresh();
}

// Fills the frame list and the fields of the picked frame.
void FacadeTrimGroup::refreshPlanFrames()
{
    const plynth::Plan& plan = document_.plan();
    refreshing_ = true;
    if (pickedPlanFrame() == nullptr)
        pickedFrame_.clear();
    const plynth::FacadeFrame* picked = pickedPlanFrame();
    {
        const QSignalBlocker blocker(planFrameList_);
        planFrameList_->clear();
        for (const plynth::FacadeFrame& frame : plan.frames) {
            auto* item = new QListWidgetItem(
                tr("%1, wall %2, floors %3 to %4").arg(fromCore(frame.id), fromCore(frame.wall), fromCore(frame.fromFloor), fromCore(frame.toFloor)),
                planFrameList_);
            item->setData(Qt::UserRole, fromCore(frame.id));
            if (picked != nullptr && frame.id == picked->id)
                planFrameList_->setCurrentItem(item);
        }
    }
    planFrameList_->setVisible(!plan.frames.empty());
    planFramesEmpty_->setVisible(plan.frames.empty());
    addPlanFrame_->setVisible(selection_.kind() == SelectionKind::Wall);
    removePlanFrame_->setVisible(picked != nullptr);
    for (QWidget* row : planFrameRows_)
        row->setVisible(picked != nullptr);
    if (picked != nullptr) {
        for (QComboBox* combo : {pfFrom_, pfTo_}) {
            const QSignalBlocker blocker(combo);
            combo->clear();
            for (const plynth::Floor& floor : plan.floors)
                combo->addItem(fromCore(plynth::floorDisplayName(plan, floor)), fromCore(floor.id));
        }
        setCombo(pfFrom_, fromCore(picked->fromFloor));
        setCombo(pfTo_, fromCore(picked->toFloor));
        setSpin(pfStart_, picked->start);
        setSpin(pfEnd_, picked->end);
        setSpin(pfDepth_, picked->depth);
        setSpin(pfThickness_, picked->thickness);
        setCombo(pfSide_, picked->side ? fromCore(std::string(plynth::wallSideName(*picked->side))) : QString());
        {
            const QSignalBlocker topBlocker(pfTop_);
            pfTop_->setChecked(picked->top);
            const QSignalBlocker bottomBlocker(pfBottom_);
            pfBottom_->setChecked(picked->bottom);
        }
    }
    refreshing_ = false;
}

// The frame round an opening: a check box and the rows of its depth, width, side, profile and bottom edge.
void FacadeTrimGroup::buildFrame(QGridLayout* grid)
{
    frameOn_ = addCheck(grid, tr("Frame round the opening"),
                        tr("Put a frame round this opening on the outside face of the wall."));
    frameDepth_ = addSpin(grid, tr("Depth"), plynth::kMinSurroundDepth, plynth::kMaxSurroundDepth,
                          tr("How far the frame stands out from the wall face."));
    frameWidth_ = addSpin(grid, tr("Width"), plynth::kMinSurroundWidth, plynth::kMaxSurroundWidth,
                          tr("Width of the frame seen from the front, away from the opening."));
    frameSide_ = addCombo(grid, tr("Side"),
                          tr("The face of the wall the frame stands on. Auto picks the face that looks into no room."));
    frameSide_->addItem(tr("Auto"), QString());
    frameSide_->addItem(tr("Left"), QStringLiteral("left"));
    frameSide_->addItem(tr("Right"), QStringLiteral("right"));
    frameProfile_ = addCombo(grid, tr("Profile"), tr("The shape of the frame's section. Plain box is a simple rectangle."));
    fillProfiles(frameProfile_, true);
    frameBottom_ = addCheck(grid, tr("Bottom side"), tr("Put the frame on the bottom edge of the opening too."));

    for (QWidget* control : std::initializer_list<QWidget*>{frameDepth_, frameWidth_, frameSide_, frameProfile_})
        addRowWidgets(grid, control, frameRows_);
    frameRows_.push_back(frameBottom_);
    editors_ = {frameOn_, frameDepth_, frameWidth_, frameSide_, frameProfile_, frameBottom_};
    for (QDoubleSpinBox* spin : {frameDepth_, frameWidth_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(frameOn_, &QCheckBox::clicked, this, [this](bool on) {
        if (refreshing_)
            return;
        const plynth::Opening* opening = selectedOpening();
        if (opening == nullptr)
            return;
        const plynth::Id id = opening->id;
        std::optional<plynth::OpeningSurround> next;
        if (on)
            next = plynth::OpeningSurround{};
        if (!controller_.run(std::make_unique<plynth::SetOpeningSurroundCommand>(id, next, 0)).ok())
            refresh();
    });
    connect(frameDepth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editFrame([v](plynth::OpeningSurround& s) { s.depth = v; }, true); });
    connect(frameWidth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editFrame([v](plynth::OpeningSurround& s) { s.width = v; }, true); });
    connect(frameSide_, &QComboBox::activated, this, [this](int index) {
        const std::optional<plynth::WallSide> side = plynth::wallSideFromName(frameSide_->itemData(index).toString().toStdString());
        editFrame([side](plynth::OpeningSurround& s) { s.side = side; }, false);
    });
    connect(frameProfile_, &QComboBox::activated, this, [this](int index) {
        const std::string id = frameProfile_->itemData(index).toString().toStdString();
        editFrame(
            [id](plynth::OpeningSurround& s) {
                if (id.empty())
                    s.profile.reset();
                else
                    s.profile = id;
            },
            false);
    });
    connect(frameBottom_, &QCheckBox::clicked, this,
            [this](bool on) { editFrame([on](plynth::OpeningSurround& s) { s.bottom = on; }, false); });
}

// The list of bands of the shown floor with the buttons to add and remove one.
void FacadeTrimGroup::buildBandList(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    list_ = new QListWidget(grid->parentWidget());
    t.setText(list_, TextRole::Body);
    list_->setMaximumHeight(t.unit() * 30);
    list_->setToolTip(tr("The bands and cornices of this floor. Pick one to edit it."));
    grid->addWidget(list_, grid->rowCount(), 0, 1, 2);
    listEmpty_ = new EmptyState("wall", tr("No bands or cornices on this floor yet."), grid->parentWidget());
    listEmpty_->setToolTip(list_->toolTip());
    listEmpty_->setVisible(false);
    grid->addWidget(listEmpty_, grid->rowCount(), 0, 1, 2);
    addAlongBand_ = addButton(grid, tr("Add band along this wall"),
                              tr("Add a band along the outside face of the selected wall."));
    addAlongCornice_ = addButton(grid, tr("Add cornice along this wall"),
                                 tr("Add a cornice along the top of the outside face of the selected wall."));
    addWhole_ = addButton(grid, tr("Add band round the whole floor"),
                          tr("Add a band along every outside wall face of this floor."));
    remove_ = addButton(grid, tr("Remove"), tr("Remove the picked band or cornice."));
    editors_ = {list_, addAlongBand_, addAlongCornice_, addWhole_, remove_};

    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (refreshing_ || item == nullptr)
            return;
        selection_.set(SelectionKind::Band, item->data(Qt::UserRole).toString());
    });
    connect(addAlongBand_, &QPushButton::clicked, this, [this]() { addBand(plynth::BandKind::Band, false); });
    connect(addAlongCornice_, &QPushButton::clicked, this, [this]() { addBand(plynth::BandKind::Cornice, false); });
    connect(addWhole_, &QPushButton::clicked, this, [this]() { addBand(plynth::BandKind::Band, true); });
    connect(remove_, &QPushButton::clicked, this, [this]() { removeBand(); });
}

// The fields of the picked band.
void FacadeTrimGroup::buildBandFields(QGridLayout* grid)
{
    grid = openSection(grid, tr("Band"));
    kind_ = addCombo(grid, tr("Kind"),
                     tr("A band sits at a height above the floor. A cornice sits at the top of the wall."));
    kind_->addItem(tr("Band"), QStringLiteral("band"));
    kind_->addItem(tr("Cornice"), QStringLiteral("cornice"));
    profile_ = addCombo(grid, tr("Profile"), tr("The shape of the band's section."));
    fillProfiles(profile_, false);
    height_ = addSpin(grid, tr("Height"), 0.0, plynth::kMaxBandHeight,
                      tr("Height of the bottom of the band above the floor."));
    wallTop_ = addCheck(grid, tr("Wall top"), tr("Put a cornice at the top of the wall."));
    profileHeight_ = addSpin(grid, tr("Profile height"), plynth::kMinBandProfileHeight, plynth::kMaxBandProfileHeight,
                             tr("How tall the band's section is."));
    profileDepth_ = addSpin(grid, tr("Profile depth"), plynth::kMinBandProfileDepth, plynth::kMaxBandProfileDepth,
                            tr("How far the band stands out from the wall face."));
    wholeFloor_ = addCheck(grid, tr("Whole floor"), tr("Run the band along every outside wall face of the floor."));
    walls_ = addValue(grid, tr("Walls"), tr("The walls the band runs along."));

    for (QWidget* field : std::initializer_list<QWidget*>{kind_, profile_, height_, wallTop_, profileHeight_, profileDepth_, wholeFloor_})
        editors_.push_back(field);
    for (QDoubleSpinBox* spin : {height_, profileHeight_, profileDepth_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(kind_, &QComboBox::activated, this, [this](int index) {
        const std::optional<plynth::BandKind> kind = plynth::bandKindFromName(kind_->itemData(index).toString().toStdString());
        editBand([kind](plynth::FacadeBand& b) { b.kind = kind.value_or(b.kind); }, false);
    });
    connect(profile_, &QComboBox::activated, this, [this](int index) {
        const std::string id = profile_->itemData(index).toString().toStdString();
        editBand([id](plynth::FacadeBand& b) { b.profile = id; }, false);
    });
    connect(height_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editBand([v](plynth::FacadeBand& b) { b.height = v; }, true); });
    connect(wallTop_, &QCheckBox::clicked, this, [this](bool on) {
        const plynth::Floor* floor = controller_.floor();
        const double ceiling = floor != nullptr ? floor->ceilingHeight : 2.5;
        editBand(
            [on, ceiling](plynth::FacadeBand& b) {
                if (on)
                    b.height.reset();
                else
                    b.height = std::max(0.0, ceiling - b.profileHeight);
            },
            false);
    });
    connect(profileHeight_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editBand([v](plynth::FacadeBand& b) { b.profileHeight = v; }, true); });
    connect(profileDepth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editBand([v](plynth::FacadeBand& b) { b.profileDepth = v; }, true); });
    connect(wholeFloor_, &QCheckBox::clicked, this, [this](bool on) {
        const plynth::Floor* floor = controller_.floor();
        std::vector<plynth::Id> all;
        if (floor != nullptr)
            for (const plynth::Wall& wall : floor->walls)
                all.push_back(wall.id);
        editBand(
            [on, all](plynth::FacadeBand& b) {
                if (on)
                    b.walls.clear();
                else if (b.walls.empty())
                    b.walls = all;
            },
            false);
    });
}

// A new visit to a box starts a new undo step.
bool FacadeTrimGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The opening the selection names on the shown floor, or null.
const plynth::Opening* FacadeTrimGroup::selectedOpening() const
{
    if (selection_.kind() != SelectionKind::Opening)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
}

// The band the selection names on the shown floor, or null.
const plynth::FacadeBand* FacadeTrimGroup::selectedBand() const
{
    if (selection_.kind() != SelectionKind::Band)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findBand(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetOpeningSurroundCommand after a change. A surround that is not there yet starts from the defaults. Edits from
// one visit to a box merge into one undo step. The rows go back to the real values on a refusal.
void FacadeTrimGroup::editFrame(const std::function<void(plynth::OpeningSurround&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::Opening* opening = selectedOpening();
    if (opening == nullptr)
        return;
    plynth::OpeningSurround values = opening->surround.value_or(plynth::OpeningSurround{});
    change(values);
    if (opening->surround && values == *opening->surround)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = opening->id;
    if (!controller_.run(std::make_unique<plynth::SetOpeningSurroundCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Runs SetBandCommand with the selected band after a change, merged and reverted the same way.
void FacadeTrimGroup::editBand(const std::function<void(plynth::FacadeBand&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::FacadeBand* band = selectedBand();
    if (band == nullptr)
        return;
    plynth::FacadeBand values = *band;
    change(values);
    if (values == *band)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = band->id;
    if (!controller_.run(std::make_unique<plynth::SetBandCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Adds a band or cornice to the shown floor, along the selected wall or round the whole floor, and selects it.
void FacadeTrimGroup::addBand(plynth::BandKind kind, bool wholeFloor)
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    plynth::FacadeBand band;
    band.kind = kind;
    if (kind == plynth::BandKind::Cornice)
        band.profile = "cornice";
    if (!wholeFloor) {
        if (selection_.kind() != SelectionKind::Wall)
            return;
        band.walls.push_back(selection_.id().toStdString());
    }
    auto command = std::make_unique<plynth::AddBandCommand>(floor->id, band);
    const plynth::AddBandCommand* added = command.get();
    if (!controller_.run(std::move(command)).ok())
        return;
    const QString id = fromCore(added->newBandId());
    if (!id.isEmpty())
        selection_.set(SelectionKind::Band, id);
}

// Removes the picked band.
void FacadeTrimGroup::removeBand()
{
    const plynth::FacadeBand* band = selectedBand();
    if (band == nullptr)
        return;
    const plynth::Id id = band->id;
    if (!controller_.run(std::make_unique<plynth::RemoveBandCommand>(id)).ok())
        refresh();
}

// Fills the frame rows from the selected opening.
void FacadeTrimGroup::refreshFrame()
{
    const plynth::Opening* opening = selectedOpening();
    if (opening == nullptr)
        return;
    refreshing_ = true;
    const bool on = opening->surround.has_value();
    const plynth::OpeningSurround surround = opening->surround.value_or(plynth::OpeningSurround{});
    {
        const QSignalBlocker blocker(frameOn_);
        frameOn_->setChecked(on);
    }
    for (QWidget* row : frameRows_)
        row->setVisible(on);
    setSpin(frameDepth_, surround.depth);
    setSpin(frameWidth_, surround.width);
    setCombo(frameSide_, surround.side ? fromCore(std::string(plynth::wallSideName(*surround.side))) : QString());
    setCombo(frameProfile_, surround.profile ? fromCore(*surround.profile) : QString());
    {
        const QSignalBlocker blocker(frameBottom_);
        frameBottom_->setChecked(surround.bottom);
    }
    refreshing_ = false;
}

// Fills the list and, on the band page, the fields of the picked band.
void FacadeTrimGroup::refreshBands()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    refreshing_ = true;
    const plynth::FacadeBand* picked = selectedBand();
    const QSignalBlocker blocker(list_);
    list_->clear();
    for (const plynth::FacadeBand& band : floor->bands) {
        const QString kind = band.kind == plynth::BandKind::Cornice ? tr("Cornice") : tr("Band");
        QString walls = tr("whole floor");
        if (!band.walls.empty()) {
            QStringList names;
            for (const plynth::Id& wall : band.walls)
                names << fromCore(wall);
            walls = names.join(QStringLiteral(", "));
        }
        auto* item = new QListWidgetItem(tr("%1, %2, %3").arg(kind, profileText(band.profile), walls), list_);
        item->setData(Qt::UserRole, fromCore(band.id));
        if (picked != nullptr && band.id == picked->id)
            list_->setCurrentItem(item);
    }
    list_->setVisible(!floor->bands.empty());
    listEmpty_->setVisible(floor->bands.empty());
    const bool wallSelected = selection_.kind() == SelectionKind::Wall;
    addAlongBand_->setVisible(wallSelected);
    addAlongCornice_->setVisible(wallSelected);
    remove_->setVisible(picked != nullptr);

    if (part_ == Part::BandPage && picked != nullptr) {
        const bool cornice = picked->kind == plynth::BandKind::Cornice;
        setCombo(kind_, fromCore(std::string(plynth::bandKindName(picked->kind))));
        setCombo(profile_, fromCore(picked->profile));
        const double ceiling = floor->ceilingHeight;
        setSpin(height_, picked->height.value_or(cornice ? ceiling : ceiling / 2.0));
        {
            const QSignalBlocker wallTopBlocker(wallTop_);
            wallTop_->setChecked(!picked->height.has_value());
        }
        wallTop_->setVisible(cornice);
        setSpin(profileHeight_, picked->profileHeight);
        setSpin(profileDepth_, picked->profileDepth);
        {
            const QSignalBlocker wholeBlocker(wholeFloor_);
            wholeFloor_->setChecked(picked->walls.empty());
        }
        QStringList names;
        for (const plynth::Id& wall : picked->walls)
            names << fromCore(wall);
        walls_->setText(names.isEmpty() ? tr("Whole floor") : names.join(QStringLiteral(", ")));
    }
    refreshing_ = false;
}

// Shows the part for the current selection.
void FacadeTrimGroup::refresh()
{
    if (part_ == Part::Frame)
        refreshFrame();
    else
        refreshBands();
    if (part_ == Part::WallBands)
        refreshPlanFrames();
}

}
