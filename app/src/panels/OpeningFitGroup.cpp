#include "OpeningFitGroup.h"

#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/OpeningAssets.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/commands/OpeningFitCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>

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

// Fills a combo with Automatic, On and Off, whose data is -1, 1 and 0.
void fillThreeWay(QComboBox* box)
{
    box->addItem(QObject::tr("Automatic"), -1);
    box->addItem(QObject::tr("On"), 1);
    box->addItem(QObject::tr("Off"), 0);
}

// The combo index for an optional switch.
int threeWayIndex(QComboBox* box, const std::optional<bool>& value)
{
    return std::max(0, box->findData(value ? (*value ? 1 : 0) : -1));
}

// The optional switch a combo item stands for.
std::optional<bool> threeWayValue(QComboBox* box, int index)
{
    const int data = box->itemData(index).toInt();
    if (data < 0)
        return std::nullopt;
    return data == 1;
}

}

// Adds the rows of the group and connects each one to an edit of the selected opening.
OpeningFitGroup::OpeningFitGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent)
    : QObject(parent), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    QWidget* host = grid->parentWidget();

    auto addRow = [&](Row& row, const QString& text, const QString& tip, QWidget* field) {
        row.label = new QLabel(text, host);
        row.label->setFont(t.uiFont(t.sizeSmall()));
        row.label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        row.label->setToolTip(tip);
        row.field = field;
        field->setToolTip(tip);
        const int at = grid->rowCount();
        grid->addWidget(row.label, at, 0, Qt::AlignVCenter);
        grid->addWidget(field, at, 1);
    };
    auto makeCombo = [&]() {
        auto* box = new QComboBox(host);
        box->setFont(t.uiFont(t.sizeNormal()));
        box->setStyle(t.controlStyle());
        editors_.push_back(box);
        return box;
    };

    title_ = new QLabel(tr("Fitting"), host);
    title_->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    title_->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    title_->setToolTip(tr("How a catalog door or window sits in this opening, its frame and trim, and its depth in the wall"));
    {
        const int at = grid->rowCount();
        grid->addWidget(title_, at, 0, 1, 2, Qt::AlignBottom);
        grid->setRowMinimumHeight(at, t.unit() * 6);
    }

    fitBox_ = makeCombo();
    fitBox_->addItem(tr("Stretch"), QStringLiteral("stretch"));
    fitBox_->addItem(tr("Keep proportions"), QStringLiteral("keep_proportions"));
    fitBox_->addItem(tr("Repeat (windows)"), QStringLiteral("repeat"));
    fitBox_->addItem(tr("Leaf only"), QStringLiteral("leaf_only"));
    addRow(fit_, tr("Fit"),
           tr("How the catalog door or window fills the opening. Stretch fits its width and height to the opening. "
              "Keep proportions scales it evenly to the largest size that fits. Repeat places side by side copies "
              "across a wide window. Leaf only treats the asset as a leaf or sash and builds Plynth's own frame "
              "round it."),
           fitBox_);

    frameBox_ = makeCombo();
    fillThreeWay(frameBox_);
    addRow(frame_, tr("Plynth frame"),
           tr("Plynth's own frame round the catalog door or window. Automatic builds it for Leaf only and not for "
              "the other fits."),
           frameBox_);

    casingBox_ = makeCombo();
    fillThreeWay(casingBox_);
    addRow(casing_, tr("Casing"), tr("The trim round this door. Automatic follows the project's trim settings."),
           casingBox_);

    sillBox_ = makeCombo();
    fillThreeWay(sillBox_);
    addRow(sill_, tr("Sill trim"), tr("The sill board of this window. Automatic follows the project's trim settings."),
           sillBox_);

    profileBox_ = makeCombo();
    addRow(profile_, tr("Casing profile"),
           tr("The shape of this opening's casing. The project's profile is used unless you choose one."), profileBox_);

    depthSpin_ = new QDoubleSpinBox(host);
    depthSpin_->setDecimals(3);
    depthSpin_->setRange(-plynth::kMaxOpeningDepth, plynth::kMaxOpeningDepth);
    depthSpin_->setSingleStep(0.01);
    depthSpin_->setSuffix(tr(" m"));
    depthSpin_->setFont(t.monoFont(t.sizeNormal()));
    depthSpin_->setKeyboardTracking(false);
    depthSpin_->setStyle(t.controlStyle());
    editors_.push_back(depthSpin_);
    addRow(depth_, tr("Depth"),
           tr("Where the middle of the door or window sits across the wall, in metres from the wall's centre line "
              "toward its right side, looking from the wall's first point to its second. The plan shows the door "
              "or window line moved across the wall."),
           depthSpin_);

    buttons_ = new QWidget(host);
    auto* row = new QHBoxLayout(buttons_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.unit());
    auto makeButton = [&](const QString& text, const QString& tip) {
        auto* button = new QPushButton(text, buttons_);
        button->setFont(t.uiFont(t.sizeSmall()));
        button->setToolTip(tip);
        button->setStyle(t.controlStyle());
        row->addWidget(button);
        editors_.push_back(button);
        return button;
    };
    outside_ = makeButton(tr("Outside"), tr("Put the door or window flush with the outer face of the wall."));
    centre_ = makeButton(tr("Centre"), tr("Put the door or window on the wall's centre line."));
    inside_ = makeButton(tr("Inside"), tr("Put the door or window flush with the inner face of the wall."));
    default_ = makeButton(tr("Default"), tr("Clear the depth, so the door or window sits where it did before."));
    grid->addWidget(buttons_, grid->rowCount(), 1);

    problem_ = new QLabel(host);
    problem_->setTextFormat(Qt::PlainText);
    problem_->setFont(t.uiFont(t.sizeSmall()));
    problem_->setWordWrap(true);
    problem_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    problem_->setToolTip(tr("Why the last fitting change was refused"));
    problem_->hide();
    grid->addWidget(problem_, grid->rowCount(), 0, 1, 2);

    depthSpin_->installEventFilter(this);
    if (auto* text = depthSpin_->findChild<QLineEdit*>())
        text->installEventFilter(this);

    connect(fitBox_, &QComboBox::activated, this, [this](int index) {
        const auto fit = plynth::openingFitFromName(fitBox_->itemData(index).toString().toStdString());
        edit([fit](plynth::OpeningFitting& f) { f.fit = fit.value_or(f.fit); }, false);
    });
    connect(frameBox_, &QComboBox::activated, this, [this](int index) {
        const auto value = threeWayValue(frameBox_, index);
        edit([value](plynth::OpeningFitting& f) { f.trim.frame = value; }, false);
    });
    connect(casingBox_, &QComboBox::activated, this, [this](int index) {
        const auto value = threeWayValue(casingBox_, index);
        edit([value](plynth::OpeningFitting& f) { f.trim.casing = value; }, false);
    });
    connect(sillBox_, &QComboBox::activated, this, [this](int index) {
        const auto value = threeWayValue(sillBox_, index);
        edit([value](plynth::OpeningFitting& f) { f.trim.sill = value; }, false);
    });
    connect(profileBox_, &QComboBox::activated, this, [this](int index) {
        const QString id = profileBox_->itemData(index).toString();
        edit(
            [id](plynth::OpeningFitting& f) {
                if (id.isEmpty())
                    f.trim.casingProfile.reset();
                else
                    f.trim.casingProfile = id.toStdString();
            },
            false);
    });
    connect(depthSpin_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::OpeningFitting& f) { f.depth = v; }, true); });
    connect(outside_, &QPushButton::clicked, this, [this] { setDepthAt(1); });
    connect(centre_, &QPushButton::clicked, this, [this] { setDepthAt(0); });
    connect(inside_, &QPushButton::clicked, this, [this] { setDepthAt(2); });
    connect(default_, &QPushButton::clicked, this,
            [this] { edit([](plynth::OpeningFitting& f) { f.depth.reset(); }, false); });
}

// A new visit to the depth box starts a new undo step.
bool OpeningFitGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// Shows or hides a label and its field together.
void OpeningFitGroup::setRowVisible(const Row& row, bool visible)
{
    row.label->setVisible(visible);
    row.field->setVisible(visible);
}

// Runs SetOpeningFittingCommand with the selected opening's fitting after a change. Depth edits from one visit to
// the box merge into one undo step. A refusal is shown and the rows go back to the real values.
void OpeningFitGroup::edit(const std::function<void(plynth::OpeningFitting&)>& change, bool merge)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Opening)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
    if (opening == nullptr)
        return;
    const plynth::OpeningFitting before{opening->fit, opening->trim, opening->depth};
    plynth::OpeningFitting values = before;
    change(values);
    if (values == before)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = opening->id;
    const plynth::Status status =
        controller_.run(std::make_unique<plynth::SetOpeningFittingCommand>(id, values, merge ? key_ : 0));
    if (status.ok()) {
        problem_->hide();
        return;
    }
    problem_->setText(fromCore(status.message));
    problem_->show();
    const plynth::Floor* now = controller_.floor();
    const plynth::Opening* again = now ? plynth::findOpening(*now, id) : nullptr;
    if (again != nullptr)
        refresh(*now, *again);
}

// Sets the depth that puts the fill flush with a face of the wall. face is 0 centre, 1 outside, 2 inside.
void OpeningFitGroup::setDepthAt(int face)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Opening)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Opening* opening = floor ? plynth::findOpening(*floor, selection_.id().toStdString()) : nullptr;
    if (opening == nullptr)
        return;
    double fillDepth = 0.1;
    if (opening->frame) {
        if (plynth::AssetCatalog* catalog = controller_.catalog())
            if (const std::optional<plynth::AssetRecord> record = catalog->asset(*opening->frame))
                if (record->size.depth > 0.0)
                    fillDepth = record->size.depth;
    }
    const plynth::OpeningFace where = face == 1   ? plynth::OpeningFace::Outside
                                      : face == 2 ? plynth::OpeningFace::Inside
                                                  : plynth::OpeningFace::Centre;
    const double depth = plynth::openingDepthAt(where, *floor, *opening, fillDepth);
    edit([depth](plynth::OpeningFitting& f) { f.depth = depth; }, false);
}

// Fills the rows from an opening. A plain opening has no door or window to fit, so the group hides.
void OpeningFitGroup::refresh(const plynth::Floor& floor, const plynth::Opening& opening)
{
    Q_UNUSED(floor);
    refreshing_ = true;
    const bool plain = opening.type == plynth::OpeningType::Plain;
    const bool door = opening.type == plynth::OpeningType::Door;
    const bool window = opening.type == plynth::OpeningType::Window;
    title_->setVisible(!plain);
    setRowVisible(fit_, !plain);
    setRowVisible(frame_, !plain);
    setRowVisible(casing_, door);
    setRowVisible(sill_, window);
    setRowVisible(profile_, door);
    setRowVisible(depth_, !plain);
    buttons_->setVisible(!plain);
    if (plain) {
        problem_->hide();
        refreshing_ = false;
        return;
    }

    {
        const QSignalBlocker blocker(fitBox_);
        fitBox_->setCurrentIndex(std::max(0, fitBox_->findData(fromCore(plynth::openingFitName(opening.fit)))));
        if (auto* model = qobject_cast<QStandardItemModel*>(fitBox_->model()))
            if (QStandardItem* repeat = model->item(fitBox_->findData(QStringLiteral("repeat"))))
                repeat->setEnabled(window);
    }
    {
        const QSignalBlocker a(frameBox_);
        frameBox_->setCurrentIndex(threeWayIndex(frameBox_, opening.trim.frame));
        const QSignalBlocker b(casingBox_);
        casingBox_->setCurrentIndex(threeWayIndex(casingBox_, opening.trim.casing));
        const QSignalBlocker c(sillBox_);
        sillBox_->setCurrentIndex(threeWayIndex(sillBox_, opening.trim.sill));
    }
    {
        const QSignalBlocker blocker(profileBox_);
        profileBox_->clear();
        profileBox_->addItem(tr("Project default"), QString());
        for (const plynth::TrimProfile* profile : plynth::allTrimProfiles())
            profileBox_->addItem(fromCore(profile->name()), fromCore(profile->id()));
        const QString current = opening.trim.casingProfile ? fromCore(*opening.trim.casingProfile) : QString();
        int index = profileBox_->findData(current);
        if (index < 0) {
            profileBox_->addItem(tr("%1 (not available)").arg(current), current);
            index = profileBox_->count() - 1;
        }
        profileBox_->setCurrentIndex(index);
    }
    {
        const QSignalBlocker blocker(depthSpin_);
        const double value = opening.depth.value_or(0.0);
        if (std::abs(depthSpin_->value() - value) > 1e-9)
            depthSpin_->setValue(value);
    }
    refreshing_ = false;
}

}
