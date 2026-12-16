#include "ShellGroup.h"

#include "document/Selection.h"
#include "inspector/Sections.h"
#include "materials/MaterialRow.h"
#include "panels/HideRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Shells.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Turns a core text view into Qt text.
QString fromCoreView(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted name in the left column of a new row. The label is given back through out when asked, and the row is
// returned.
int addName(QGridLayout* grid, const QString& text, const QString& tip, QLabel** out = nullptr)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    if (out != nullptr)
        *out = name;
    return row;
}

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip, bool mono = true)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    t.setText(value, mono ? TextRole::Mono : TextRole::Body);
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// Makes a spin box that sends its value only when an edit is finished.
QDoubleSpinBox* makeSpin(QWidget* parent, double min, double max, double step, int decimals, const QString& suffix,
                         const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(parent);
    spin->setDecimals(decimals);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(suffix);
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    return spin;
}

// Adds a row with a metre spin box.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        QLabel** nameOut = nullptr)
{
    const int row = addName(grid, text, tip, nameOut);
    QDoubleSpinBox* spin = makeSpin(grid->parentWidget(), min, max, 0.01, 3, QObject::tr(" m"), tip);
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

// Adds a row with a material that opens the material picker when clicked.
MaterialRow* addMaterial(QGridLayout* grid, const QString& text, const QString& tip)
{
    const int row = addName(grid, text, tip);
    auto* material = new MaterialRow(grid->parentWidget());
    material->setToolTip(tip);
    grid->addWidget(material, row, 1);
    return material;
}

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

// The radius of a foot that is a circle, or nothing when the foot is any other shape.
std::optional<double> roundFootRadius(const plynth::Shell& shell)
{
    if (shell.outline.size() < 8)
        return std::nullopt;
    std::vector<plynth::Vec2> ring;
    for (const plynth::PlanXY& p : shell.outline)
        ring.push_back(plynth::Vec2{p.x, p.y});
    const plynth::Vec2 centre = plynth::shellCentre(ring);
    double sum = 0.0;
    for (const plynth::Vec2& p : ring)
        sum += std::hypot(p.x - centre.x, p.y - centre.y);
    const double mean = sum / static_cast<double>(ring.size());
    if (!(mean > 0.0))
        return std::nullopt;
    for (const plynth::Vec2& p : ring)
        if (std::abs(std::hypot(p.x - centre.x, p.y - centre.y) - mean) > 0.01 * mean + 1e-6)
            return std::nullopt;
    return mean;
}

// The plain name of an opening type.
QString typeName(plynth::OpeningType type)
{
    switch (type) {
    case plynth::OpeningType::Door: return QObject::tr("Door");
    case plynth::OpeningType::Window: return QObject::tr("Window");
    case plynth::OpeningType::Plain: return QObject::tr("Plain opening");
    }
    return QString();
}

// The key a drop down list stores for an opening type.
int typeData(plynth::OpeningType type)
{
    return static_cast<int>(type);
}

}

// Adds the rows of the group and connects each one to an edit of the selected shell.
ShellGroup::ShellGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                       MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection),
      materials_(std::move(materials))
{
    const Theme& t = Theme::instance();
    grid = openSection(grid, tr("Shell"));
    id_ = addValue(grid, tr("Id"), tr("The id of this shell. The build names its part after it."));
    hideValueRow(grid, id_);
    type_ = addCombo(grid, tr("Type"), tr("The shape of the shell: a dome, a cone or a geodesic dome."));
    for (const plynth::ShellType* type : plynth::allShellTypes()) {
        type_->addItem(fromCoreView(type->name()), fromCoreView(type->id()));
        type_->setItemData(type_->count() - 1, fromCoreView(type->description()), Qt::ToolTipRole);
    }
    about_ = addValue(grid, tr("About"), tr("What this type of shell looks like."), false);
    rise_ = addSpin(grid, tr("Rise"), 0.1, 50.0, tr("How high the top of the shell stands above the floor."));
    thickness_ = addSpin(grid, tr("Thickness"), 0.02, 3.0, tr("How thick the shell is, measured across its surface."));
    foot_ = addSpin(grid, tr("Foot radius"), 0.2, 100.0,
                    tr("The radius of the round foot. Changing it scales the foot round its centre."), &footName_);

    grid = openSection(grid, tr("Material"));
    material_ = addMaterial(grid, tr("Shell"),
                            tr("The material of the shell. Click to choose one from the library. Without one, the "
                               "project's outside wall material shows."));

    grid = openSection(grid, tr("Openings"));
    openingsHost_ = new QWidget(grid->parentWidget());
    openingsLayout_ = new QVBoxLayout(openingsHost_);
    openingsLayout_->setContentsMargins(0, 0, 0, 0);
    openingsLayout_->setSpacing(t.gap());
    grid->addWidget(openingsHost_, grid->rowCount(), 0, 1, 2);
    noOpenings_ = new QLabel(tr("No openings. Add a door or a window."), grid->parentWidget());
    noOpenings_->setTextFormat(Qt::PlainText);
    t.setText(noOpenings_, TextRole::Small);
    t.setRole(noOpenings_, Role::Hint);
    noOpenings_->setWordWrap(true);
    grid->addWidget(noOpenings_, grid->rowCount(), 0, 1, 2);

    auto* buttons = new QWidget(grid->parentWidget());
    auto* buttonLayout = new QHBoxLayout(buttons);
    buttonLayout->setContentsMargins(0, 0, 0, 0);
    buttonLayout->setSpacing(t.gap());
    addDoor_ = new QPushButton(tr("Add door"), buttons);
    Theme::setRole(addDoor_, Role::Secondary);
    addDoor_->setToolTip(tr("Cut a door through the shell at angle 0. Change its angle after."));
    addWindow_ = new QPushButton(tr("Add window"), buttons);
    Theme::setRole(addWindow_, Role::Secondary);
    addWindow_->setToolTip(tr("Cut a window through the shell at angle 0. Change its angle after."));
    buttonLayout->addWidget(addDoor_);
    buttonLayout->addWidget(addWindow_);
    buttonLayout->addStretch(1);
    grid->addWidget(buttons, grid->rowCount(), 0, 1, 2);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    t.setText(problems_, TextRole::Small);
    problems_->setWordWrap(true);
    t.setTone(problems_, Tone::Warning);
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {type_, rise_, thickness_, foot_, material_};

    connect(type_, &QComboBox::activated, this, [this](int index) {
        const std::string value = type_->itemData(index).toString().toStdString();
        edit([value](plynth::Shell& s) { s.type = value; });
    });
    connect(rise_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Shell& s) { s.rise = v; }); });
    connect(thickness_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::Shell& s) { s.thickness = v; }); });
    connect(foot_, &QDoubleSpinBox::valueChanged, this, [this](double radius) {
        edit([radius](plynth::Shell& s) {
            std::vector<plynth::Vec2> ring;
            for (const plynth::PlanXY& p : s.outline)
                ring.push_back(plynth::Vec2{p.x, p.y});
            const std::optional<double> current = roundFootRadius(s);
            if (!current.has_value())
                return;
            const plynth::Vec2 centre = plynth::shellCentre(ring);
            const double scale = radius / *current;
            for (plynth::PlanXY& p : s.outline) {
                p.x = centre.x + (p.x - centre.x) * scale;
                p.y = centre.y + (p.y - centre.y) * scale;
            }
        });
    });
    connect(material_, &QAbstractButton::clicked, this, [this]() { pickMaterial(); });
    connect(addDoor_, &QPushButton::clicked, this, [this]() { addOpening(plynth::OpeningType::Door); });
    connect(addWindow_, &QPushButton::clicked, this, [this]() { addOpening(plynth::OpeningType::Window); });
}

// A spin box or list in an opening row never takes the wheel unless it has focus, so scrolling the page never edits.
bool ShellGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Wheel) {
        auto* box = qobject_cast<QWidget*>(watched);
        if (box != nullptr && !box->hasFocus() && !box->isAncestorOf(QApplication::focusWidget())) {
            for (QWidget* up = box->parentWidget(); up != nullptr; up = up->parentWidget())
                if (auto* scroll = qobject_cast<QScrollArea*>(up)) {
                    QCoreApplication::sendEvent(scroll->verticalScrollBar(), event);
                    return true;
                }
        }
    }
    return QObject::eventFilter(watched, event);
}

// The shell the selection names on the shown floor, or null.
const plynth::Shell* ShellGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Shell)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findShell(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetShellCommand with the selected shell after a change. The rows go back to the real values on a refusal.
void ShellGroup::edit(const std::function<void(plynth::Shell&)>& change)
{
    if (refreshing_)
        return;
    const plynth::Shell* shell = selected();
    if (shell == nullptr)
        return;
    plynth::Shell values = *shell;
    change(values);
    if (values == *shell)
        return;
    const plynth::Id id = shell->id;
    if (!controller_.run(std::make_unique<plynth::SetShellCommand>(id, values)).ok())
        refresh();
}

// Changes one opening of the selected shell, found by its place in the list and checked by its id.
void ShellGroup::editOpening(std::size_t index, const plynth::Id& id,
                             const std::function<void(plynth::ShellOpening&)>& change)
{
    edit([index, id, &change](plynth::Shell& s) {
        if (index < s.openings.size() && s.openings[index].id == id)
            change(s.openings[index]);
    });
}

// Adds a door or a window at angle 0 with the sizes the Shell tool gives a door, made to fit a small shell.
void ShellGroup::addOpening(plynth::OpeningType type)
{
    edit([type](plynth::Shell& s) {
        if (s.openings.size() >= plynth::kMaxShellOpenings)
            return;
        std::vector<plynth::Vec2> ring;
        for (const plynth::PlanXY& p : s.outline)
            ring.push_back(plynth::Vec2{p.x, p.y});
        const plynth::Vec2 centre = plynth::shellCentre(ring);
        const double radius = plynth::shellRadius(ring, centre, 0.0);
        plynth::ShellOpening opening;
        opening.type = type;
        opening.angle = 0.0;
        opening.width = plynth::kDefaultOpeningWidth;
        opening.height = radius > 0.0 && radius < 2.2 ? 0.8 * radius : plynth::kDefaultOpeningHeight;
        opening.height = std::max(opening.height, 0.2);
        if (type == plynth::OpeningType::Window) {
            opening.sill = std::min(0.9, opening.height * 0.4);
            opening.height = std::max(0.2, std::min(opening.height, 1.2));
        }
        s.openings.push_back(opening);
    });
}

// Takes one opening out of the selected shell.
void ShellGroup::removeOpening(std::size_t index, const plynth::Id& id)
{
    edit([index, id](plynth::Shell& s) {
        if (index < s.openings.size() && s.openings[index].id == id)
            s.openings.erase(s.openings.begin() + static_cast<std::ptrdiff_t>(index));
    });
}

// Opens the material picker and sets the chosen material, or none, on the selected shell.
void ShellGroup::pickMaterial()
{
    const plynth::Shell* current = selected();
    if (refreshing_ || !materials_.pick || current == nullptr)
        return;
    const plynth::Id id = current->id;
    materials_.pick(material_, current->material, [this, id](const std::optional<std::string>& chosen) {
        const plynth::Shell* now = selected();
        if (now == nullptr || now->id != id)
            return;
        edit([chosen](plynth::Shell& s) { s.material = chosen; });
    });
}

// Makes the controls of every opening again, one box each, in the order of the shell's list.
void ShellGroup::buildRows(const plynth::Shell& shell)
{
    const Theme& t = Theme::instance();
    for (OpeningRow& row : rows_) {
        row.box->hide();
        row.box->deleteLater();
    }
    rows_.clear();
    for (std::size_t i = 0; i < shell.openings.size(); ++i) {
        OpeningRow row;
        row.id = shell.openings[i].id;
        row.box = new QWidget(openingsHost_);
        auto* grid = new QGridLayout(row.box);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(t.gap());
        grid->setVerticalSpacing(t.gapTight());

        row.title = new QLabel(row.box);
        row.title->setTextFormat(Qt::PlainText);
        t.setText(row.title, TextRole::Label);
        grid->addWidget(row.title, 0, 0);
        row.remove = new QPushButton(tr("Remove"), row.box);
        Theme::setRole(row.remove, Role::Danger);
        row.remove->setToolTip(tr("Take this opening out of the shell."));
        grid->addWidget(row.remove, 0, 1, Qt::AlignRight);

        const auto addLabel = [&](int at, const QString& text, const QString& tip) {
            auto* name = new QLabel(text, row.box);
            t.setText(name, TextRole::Label);
            t.setRole(name, Role::Hint);
            name->setToolTip(tip);
            grid->addWidget(name, at, 0, Qt::AlignVCenter);
        };
        addLabel(1, tr("Kind"), tr("Whether the opening is a door, a window or a plain hole."));
        row.type = new QComboBox(row.box);
        t.setText(row.type, TextRole::Body);
        row.type->setStyle(t.controlStyle());
        row.type->setToolTip(tr("Whether the opening is a door, a window or a plain hole."));
        for (plynth::OpeningType type : {plynth::OpeningType::Door, plynth::OpeningType::Window, plynth::OpeningType::Plain})
            row.type->addItem(typeName(type), typeData(type));
        grid->addWidget(row.type, 1, 1);

        addLabel(2, tr("Angle"), tr("Where round the shell the opening is. 0 faces the right of the plan and it grows clockwise."));
        row.angle = makeSpin(row.box, 0.0, 359.99, 1.0, 2, QString::fromUtf8(" \xC2\xB0"),
                             tr("Where round the shell the opening is. 0 faces the right of the plan and it grows clockwise."));
        grid->addWidget(row.angle, 2, 1);
        addLabel(3, tr("Width"), tr("How wide the opening is."));
        row.width = makeSpin(row.box, 0.2, 20.0, 0.05, 3, tr(" m"), tr("How wide the opening is."));
        grid->addWidget(row.width, 3, 1);
        addLabel(4, tr("Height"), tr("How high the opening is."));
        row.height = makeSpin(row.box, 0.2, 50.0, 0.05, 3, tr(" m"), tr("How high the opening is."));
        grid->addWidget(row.height, 4, 1);
        addLabel(5, tr("Sill"), tr("How far the bottom of the opening is above the floor."));
        row.sill = makeSpin(row.box, 0.0, 50.0, 0.05, 3, tr(" m"), tr("How far the bottom of the opening is above the floor."));
        grid->addWidget(row.sill, 5, 1);

        for (QWidget* box : {static_cast<QWidget*>(row.type), static_cast<QWidget*>(row.angle),
                             static_cast<QWidget*>(row.width), static_cast<QWidget*>(row.height),
                             static_cast<QWidget*>(row.sill)}) {
            box->setFocusPolicy(Qt::StrongFocus);
            box->installEventFilter(this);
        }

        const plynth::Id id = row.id;
        connect(row.remove, &QPushButton::clicked, this, [this, i, id]() { removeOpening(i, id); });
        connect(row.type, &QComboBox::activated, this, [this, i, id, combo = row.type](int index) {
            const auto type = static_cast<plynth::OpeningType>(combo->itemData(index).toInt());
            editOpening(i, id, [type](plynth::ShellOpening& o) { o.type = type; });
        });
        connect(row.angle, &QDoubleSpinBox::valueChanged, this,
                [this, i, id](double v) { editOpening(i, id, [v](plynth::ShellOpening& o) { o.angle = v; }); });
        connect(row.width, &QDoubleSpinBox::valueChanged, this,
                [this, i, id](double v) { editOpening(i, id, [v](plynth::ShellOpening& o) { o.width = v; }); });
        connect(row.height, &QDoubleSpinBox::valueChanged, this,
                [this, i, id](double v) { editOpening(i, id, [v](plynth::ShellOpening& o) { o.height = v; }); });
        connect(row.sill, &QDoubleSpinBox::valueChanged, this,
                [this, i, id](double v) { editOpening(i, id, [v](plynth::ShellOpening& o) { o.sill = v; }); });

        openingsLayout_->addWidget(row.box);
        rows_.push_back(row);
    }
}

// Shows one opening's values in its controls.
void ShellGroup::fillRow(OpeningRow& row, const plynth::ShellOpening& opening, std::size_t index)
{
    row.title->setText(tr("%1 %2").arg(typeName(opening.type)).arg(index + 1));
    {
        const QSignalBlocker blocker(row.type);
        row.type->setCurrentIndex(std::max(0, row.type->findData(typeData(opening.type))));
    }
    setSpin(row.angle, opening.angle);
    setSpin(row.width, opening.width);
    setSpin(row.height, opening.height);
    setSpin(row.sill, opening.sill);
    row.box->setEnabled(!document_.isReadOnly());
}

// Fills the rows from the selected shell.
void ShellGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Shell* shell = selected();
    if (floor == nullptr || shell == nullptr)
        return;
    refreshing_ = true;
    id_->setText(fromCore(shell->id));
    {
        const QSignalBlocker blocker(type_);
        int at = type_->findData(fromCore(shell->type));
        if (at < 0) {
            type_->addItem(tr("%1 (not known)").arg(fromCore(shell->type)), fromCore(shell->type));
            at = type_->count() - 1;
        }
        type_->setCurrentIndex(at);
    }
    const plynth::ShellType* type = plynth::findShellType(shell->type);
    about_->setText(type ? fromCoreView(type->description()) : tr("This type is not registered, so the shell is left out of the build."));
    setSpin(rise_, shell->rise);
    setSpin(thickness_, shell->thickness);
    const std::optional<double> radius = roundFootRadius(*shell);
    footName_->setVisible(radius.has_value());
    foot_->setVisible(radius.has_value());
    if (radius.has_value())
        setSpin(foot_, *radius);
    if (materials_.show)
        materials_.show(material_, shell->material, plynth::Surface::WallOutside);

    bool same = rows_.size() == shell->openings.size();
    for (std::size_t i = 0; same && i < rows_.size(); ++i)
        same = rows_[i].id == shell->openings[i].id;
    if (!same)
        buildRows(*shell);
    for (std::size_t i = 0; i < rows_.size(); ++i)
        fillRow(rows_[i], shell->openings[i], i);
    noOpenings_->setVisible(shell->openings.empty());
    addDoor_->setEnabled(shell->openings.size() < plynth::kMaxShellOpenings && !document_.isReadOnly());
    addWindow_->setEnabled(shell->openings.size() < plynth::kMaxShellOpenings && !document_.isReadOnly());

    QStringList lines;
    bool hasError = false;
    for (const plynth::BuildProblem& problem : plynth::checkShellBuild(*shell, floor->id).problems) {
        hasError = hasError || problem.severity == plynth::BuildSeverity::Error;
        lines << fromCore(problem.message);
    }
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    Theme::instance().setTone(problems_, hasError ? Tone::Danger : Tone::Warning);
    refreshing_ = false;
}

}
