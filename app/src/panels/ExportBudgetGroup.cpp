#include "ExportBudgetGroup.h"

#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/QualityTargets.h>

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <vector>

namespace plynth::app {

namespace {

constexpr int kTexturesShown = 6;
constexpr int kItemsShown = 8;

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Fills a combo box with "Full size" (data 0, no cap) and the texture sizes a budget may use, 128 up to 8192.
void fillSizes(QComboBox* box, const QString& fullText)
{
    box->addItem(fullText, 0);
    for (int size = plynth::kMinBudgetTextureSize; size <= plynth::kMaxBudgetTextureSize; size *= 2)
        box->addItem(QStringLiteral("%1 px").arg(size), size);
}

// Picks the entry of a size combo box that holds the given cap, "Full size" for none.
void selectSize(QComboBox* box, const std::optional<int>& size)
{
    box->setCurrentIndex(box->findData(size.value_or(0)));
}

// The cap a size combo box shows: empty for "Full size".
std::optional<int> sizeOf(const QComboBox* box)
{
    const int size = box->currentData().toInt();
    return size > 0 ? std::optional<int>(size) : std::nullopt;
}

// A row label in the muted colour.
QLabel* mutedLabel(const QString& text, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(text, parent);
    t.setText(label, TextRole::Label);
    Theme::setRole(label, Role::Hint);
    return label;
}

}

// Builds the Game budget section: the quality target, the five numbers on the label grid, Use defaults and the
// line that says why a change was not saved.
ExportBudgetGroup::ExportBudgetGroup(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto* section = new InspectorSection(tr("Game budget"), this);
    section->setToolTip(tr("How much one export may hold. Every export is measured against these numbers and "
                           "only warns; the two texture sizes are also applied to the files"));
    section->setAdvanced(true);
    column->addWidget(section);

    auto* hint = new QLabel(tr("Every export is measured against these limits. They only warn, except the "
                               "texture sizes: no exported texture is larger than a size that is set. Full size "
                               "keeps every texture as it is."),
                            section);
    hint->setWordWrap(true);
    t.setText(hint, TextRole::Small);
    hint->setToolTip(tr("What the game budget does"));
    section->addWide(hint);

    auto prepareSpin = [&](QSpinBox* box, int low, int high, int step, const QString& tip) {
        box->setRange(low, high);
        box->setSingleStep(step);
        box->setKeyboardTracking(false);
        box->setGroupSeparatorShown(true);
        t.setText(box, TextRole::Mono);
        box->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        box->setToolTip(tip);
    };

    const QString targetTip = tr("What the exports are made for. Full quality keeps every texture and mesh as it is. "
                                 "Another target writes its texture sizes and counts into the numbers below and sets "
                                 "Nanite, distance versions, collision and packing for the engine");
    target_ = new QComboBox(section);
    for (const plynth::QualityTarget* target : plynth::allQualityTargets())
        target_->addItem(fromCore(target->name), fromCore(target->id));
    target_->setToolTip(targetTip);
    section->addRow(tr("Quality target"), target_);
    targetHint_ = new QLabel(section);
    targetHint_->setWordWrap(true);
    t.setText(targetHint_, TextRole::Small);
    targetHint_->setToolTip(tr("What the chosen target does"));
    section->addWide(targetHint_);

    materials_ = new QSpinBox(section);
    prepareSpin(materials_, 1, 1000, 1,
                tr("The most different materials the building's parts may use. Furniture is not counted"));
    section->addRow(tr("Materials"), materials_);

    textureSize_ = new QComboBox(section);
    fillSizes(textureSize_, tr("Full size"));
    textureSize_->setToolTip(tr("The largest side of any texture the export writes. Bigger pictures are made smaller. "
                                "Full size keeps 4K and 8K textures as they are"));
    section->addRow(tr("Texture size"), textureSize_);

    smallTextureSize_ = new QComboBox(section);
    fillSizes(smallTextureSize_, tr("Full size"));
    smallTextureSize_->setToolTip(tr("The largest texture side for small items such as a cup or a lamp (half a metre "
                                     "or less). Full size gives them the texture size above"));
    section->addRow(tr("Small items"), smallTextureSize_);

    buildingTriangles_ = new QSpinBox(section);
    prepareSpin(buildingTriangles_, 1000, 1000000000, 100000,
                tr("The most triangles the whole export may draw. A repeated item counts once for each place it stands"));
    section->addRow(tr("Triangles"), buildingTriangles_);

    itemTriangles_ = new QSpinBox(section);
    prepareSpin(itemTriangles_, 100, 1000000000, 10000, tr("The most triangles one placed item may have"));
    section->addRow(tr("Item triangles"), itemTriangles_);

    // The four performance limits. The lowest value of each box reads "No limit", which is the same as none on the
    // command line, so a limit is cleared by turning the box down to it.
    drawCalls_ = new QSpinBox(section);
    prepareSpin(drawCalls_, 0, 1000000, 100, tr("The most draw calls (meshes times material slots) the building may make"));
    drawCalls_->setSpecialValueText(tr("No limit"));
    section->addRow(tr("Draw calls"), drawCalls_);

    textureMemory_ = new QSpinBox(section);
    prepareSpin(textureMemory_, 0, static_cast<int>(plynth::kMaxTextureMemoryBudget / 1048576), 64,
                tr("The most texture memory the building may take in the engine before compression"));
    textureMemory_->setSpecialValueText(tr("No limit"));
    textureMemory_->setSuffix(tr(" MB"));
    section->addRow(tr("Texture memory"), textureMemory_);

    lights_ = new QSpinBox(section);
    prepareSpin(lights_, -1, 100000, 1, tr("The most lights an export may hold"));
    lights_->setSpecialValueText(tr("No limit"));
    section->addRow(tr("Lights"), lights_);

    shadowLights_ = new QSpinBox(section);
    prepareSpin(shadowLights_, -1, 100000, 1, tr("The most lights that cast shadows, not above the light limit"));
    shadowLights_->setSpecialValueText(tr("No limit"));
    section->addRow(tr("Shadow lights"), shadowLights_);

    // Under the fields, so a refused change is read where it was made; it blocks nothing else.
    problem_ = new QLabel(section);
    problem_->setTextFormat(Qt::PlainText);
    problem_->setWordWrap(true);
    t.setText(problem_, TextRole::Small);
    Theme::setTone(problem_, Tone::Danger);
    problem_->setToolTip(tr("Why the last change was not saved"));
    problem_->hide();
    section->addWide(problem_);

    auto* row = new QWidget(section);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, t.unit(), 0, 0);
    reset_ = new QPushButton(tr("Use defaults"), row);
    Theme::setRole(reset_, Role::Secondary);
    reset_->setToolTip(tr("Put the numbers back to 16 materials, full size textures, 3 million building "
                          "triangles, 150 000 per item and no draw call, texture memory or light limits"));
    rowLayout->addWidget(reset_);
    rowLayout->addStretch(1);
    section->addWide(row);

    fillControls(shown_);
    connect(materials_, &QSpinBox::valueChanged, this, &ExportBudgetGroup::readControls);
    connect(buildingTriangles_, &QSpinBox::valueChanged, this, &ExportBudgetGroup::readControls);
    connect(itemTriangles_, &QSpinBox::valueChanged, this, &ExportBudgetGroup::readControls);
    for (QSpinBox* box : {drawCalls_, textureMemory_, lights_, shadowLights_})
        connect(box, &QSpinBox::valueChanged, this, &ExportBudgetGroup::readControls);
    connect(textureSize_, &QComboBox::activated, this, &ExportBudgetGroup::readControls);
    connect(smallTextureSize_, &QComboBox::activated, this, &ExportBudgetGroup::readControls);
    connect(reset_, &QPushButton::clicked, this, &ExportBudgetGroup::resetToDefaults);
    connect(target_, &QComboBox::activated, this, &ExportBudgetGroup::pickTarget);
}

// Shows the project's target and budget without announcing them as an edit.
void ExportBudgetGroup::setBudget(const plynth::ExportBudget& budget, const std::string& qualityTarget, bool editable)
{
    shown_ = budget;
    shownTarget_ = qualityTarget;
    problem_->hide();
    fillControls(budget);
    for (QWidget* control : std::initializer_list<QWidget*>{target_, materials_, textureSize_, smallTextureSize_,
                                                           buildingTriangles_, itemTriangles_, drawCalls_, textureMemory_,
                                                           lights_, shadowLights_})
        control->setEnabled(editable);
    reset_->setEnabled(editable && !(budget == plynth::ExportBudget{}));
}

// Announces a target picked from the list, unless it is the one the project has.
void ExportBudgetGroup::pickTarget()
{
    if (filling_)
        return;
    const QString id = target_->currentData().toString();
    if (id.isEmpty() || id.toStdString() == shownTarget_)
        return;
    emit qualityTargetPicked(id);
}

// Puts a budget into the controls.
void ExportBudgetGroup::fillControls(const plynth::ExportBudget& budget)
{
    filling_ = true;
    int targetIndex = target_->findData(fromCore(shownTarget_));
    if (targetIndex < 0) {
        // A target this Plynth does not know, from a file of a newer one: shown by its id.
        target_->addItem(fromCore(shownTarget_), fromCore(shownTarget_));
        targetIndex = target_->count() - 1;
    }
    target_->setCurrentIndex(targetIndex);
    const plynth::QualityTarget* known = plynth::findQualityTarget(shownTarget_);
    targetHint_->setText(known != nullptr ? fromCore(known->description)
                                          : tr("This Plynth does not know this target, so it exports at full quality."));
    materials_->setValue(budget.materials);
    selectSize(textureSize_, budget.textureSize);
    selectSize(smallTextureSize_, budget.smallItemTextureSize);
    buildingTriangles_->setValue(static_cast<int>(std::min<long long>(budget.buildingTriangles, 1000000000)));
    itemTriangles_->setValue(static_cast<int>(std::min<long long>(budget.itemTriangles, 1000000000)));
    drawCalls_->setValue(budget.drawCalls ? *budget.drawCalls : 0);
    textureMemory_->setValue(budget.textureMemory ? static_cast<int>(std::min<long long>(*budget.textureMemory / 1048576, textureMemory_->maximum())) : 0);
    lights_->setValue(budget.lights ? *budget.lights : -1);
    shadowLights_->setValue(budget.shadowLights ? *budget.shadowLights : -1);
    filling_ = false;
}

// Reads the controls after a change and announces the budget when core accepts it; says why when it does not.
void ExportBudgetGroup::readControls()
{
    if (filling_)
        return;
    plynth::ExportBudget budget = shown_;
    budget.materials = materials_->value();
    budget.textureSize = sizeOf(textureSize_);
    budget.smallItemTextureSize = sizeOf(smallTextureSize_);
    budget.buildingTriangles = buildingTriangles_->value();
    budget.itemTriangles = itemTriangles_->value();
    budget.drawCalls = drawCalls_->value() > 0 ? std::optional<int>(drawCalls_->value()) : std::nullopt;
    // A value saved in bytes that is not a whole number of megabytes is kept while the box still shows its rounding.
    const int shownMb = shown_.textureMemory ? static_cast<int>(std::min<long long>(*shown_.textureMemory / 1048576, textureMemory_->maximum())) : 0;
    if (textureMemory_->value() == shownMb)
        budget.textureMemory = shown_.textureMemory;
    else
        budget.textureMemory = textureMemory_->value() > 0 ? std::optional<long long>(static_cast<long long>(textureMemory_->value()) * 1048576)
                                                           : std::nullopt;
    budget.lights = lights_->value() >= 0 ? std::optional<int>(lights_->value()) : std::nullopt;
    budget.shadowLights = shadowLights_->value() >= 0 ? std::optional<int>(shadowLights_->value()) : std::nullopt;
    const plynth::Status status = plynth::checkExportBudget(budget);
    if (!status.ok()) {
        problem_->setText(fromCore(status.message));
        problem_->show();
        return;
    }
    problem_->hide();
    if (budget == shown_)
        return;
    shown_ = budget;
    emit budgetEdited(budget);
}

// Puts the numbers back to the defaults; the four limits go back to no limit.
void ExportBudgetGroup::resetToDefaults()
{
    const plynth::ExportBudget defaults;
    fillControls(defaults);
    problem_->hide();
    if (defaults == shown_)
        return;
    shown_ = defaults;
    emit budgetEdited(defaults);
}

ExportBudgetList::ExportBudgetList(QWidget* parent) : QWidget(parent)
{
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
}

// True when the measure holds anything, so an old report shows no empty section.
bool ExportBudgetList::worthShowing(const plynth::ExportBudgetReport& report)
{
    return report.materials > 0 || report.slotCount > 0 || report.drawnTriangles > 0 || !report.textures.empty() ||
           !report.items.empty() || report.instanceMeshes > 0;
}

// Shows one export's measure.
void ExportBudgetList::setReport(const plynth::ExportBudgetReport& report)
{
    report_ = report;
    hasContent_ = worthShowing(report);
    rebuild();
}

// Adds a section title.
void ExportBudgetList::addHeading(const QString& title, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* heading = new QLabel(title, content_);
    t.setText(heading, TextRole::Caption);
    heading->setContentsMargins(0, t.gapTight(), 0, 0);
    heading->setToolTip(tip);
    grid_->addWidget(heading, grid_->rowCount(), 0, 1, 2);
}

// Adds a name and a value. A value over its limit is amber.
void ExportBudgetList::addRow(const QString& name, const QString& value, const QString& tip, bool warn)
{
    const Theme& t = Theme::instance();
    const int row = grid_->rowCount();
    auto* label = mutedLabel(name, content_);
    label->setToolTip(tip);
    auto* shown = new ElideLabel(value, content_);
    t.setText(shown, TextRole::Mono);
    if (warn)
        Theme::setTone(shown, Tone::Warning);
    shown->setToolTip(plainToolTip(tip.isEmpty() ? value : value + QStringLiteral("\n") + tip));
    grid_->addWidget(label, row, 0);
    grid_->addWidget(shown, row, 1);
}

// Adds a row with a name that may be cut on the left and a value on the right.
void ExportBudgetList::addWideRow(const QString& left, const QString& right, const QString& tip, bool warn)
{
    const Theme& t = Theme::instance();
    auto* row = new QWidget(content_);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(t.gap());
    auto* name = new ElideLabel(left, row);
    t.setText(name, TextRole::Mono);
    name->setToolTip(plainToolTip(left + QStringLiteral("\n") + tip));
    auto* value = new QLabel(right, row);
    value->setTextFormat(Qt::PlainText);
    t.setText(value, TextRole::Mono);
    if (warn)
        Theme::setTone(value, Tone::Warning);
    else
        Theme::setRole(value, Role::Hint);
    value->setToolTip(plainToolTip(tip));
    layout->addWidget(name, 1);
    layout->addWidget(value, 0);
    grid_->addWidget(row, grid_->rowCount(), 0, 1, 2);
}

// Draws the whole list again from the report.
void ExportBudgetList::rebuild()
{
    // Deleted later, because the button that asked for a redraw lives in the old content.
    if (content_ != nullptr) {
        layout()->removeWidget(content_);
        content_->hide();
        content_->deleteLater();
    }
    content_ = nullptr;
    grid_ = nullptr;
    if (!hasContent_) {
        hide();
        return;
    }
    const Theme& t = Theme::instance();
    const QLocale locale;
    const plynth::ExportBudgetReport& r = report_;
    content_ = new QWidget(this);
    grid_ = new QGridLayout(content_);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(t.gap());
    grid_->setVerticalSpacing(t.unit());
    grid_->setColumnMinimumWidth(0, t.labelColumn());
    grid_->setColumnStretch(1, 1);
    layout()->addWidget(content_);

    addHeading(tr("Against the game budget"), tr("What the last export held, next to the limits above"));
    addRow(tr("Materials"), tr("%1 of %2").arg(r.materials).arg(r.budget.materials),
           tr("Different materials on the building's parts, against the limit"), r.materials > r.budget.materials);
    if (r.furnitureMaterials > 0)
        addRow(tr("Furniture"), tr("%1 materials, not counted").arg(r.furnitureMaterials),
               tr("Materials only furniture and items use. They do not count against the budget"), false);
    QString slotText = locale.toString(r.slotCount);
    if (r.maxMeshSlots > 0 && !r.maxSlotsMesh.empty())
        slotText += tr(", most on one mesh: %1 (%2)").arg(r.maxMeshSlots).arg(fromCore(r.maxSlotsMesh));
    addRow(tr("Slots"), slotText, tr("Material slots on every written mesh"), false);
    if (r.performance.measured) {
        const plynth::PerformanceCounts& b = r.performance.building;
        addHeading(tr("What it costs an engine"), tr("Whole building, then each floor. Set the limits in the Game budget above"));
        addRow(tr("Draw calls"), r.budget.drawCalls ? tr("%1 of %2").arg(locale.toString(b.drawCalls)).arg(*r.budget.drawCalls)
                                                    : locale.toString(b.drawCalls),
               tr("Meshes times material slots"), r.budget.drawCalls && b.drawCalls > *r.budget.drawCalls);
        addRow(tr("Texture memory"),
               r.budget.textureMemory ? tr("%1 of %2").arg(fromCore(plynth::memoryWords(b.textureMemory)))
                                            .arg(fromCore(plynth::memoryWords(*r.budget.textureMemory)))
                                      : fromCore(plynth::memoryWords(b.textureMemory)),
               tr("What the pictures take in the engine before compression, smaller copies included"),
               r.budget.textureMemory && b.textureMemory > *r.budget.textureMemory);
        addRow(tr("Lights"), r.budget.lights ? tr("%1 of %2").arg(b.lights).arg(*r.budget.lights) : QString::number(b.lights),
               tr("Lights in the export. The plain export has none"), r.budget.lights && b.lights > *r.budget.lights);
        addRow(tr("Shadow lights"),
               r.budget.shadowLights ? tr("%1 of %2").arg(b.shadowLights).arg(*r.budget.shadowLights) : QString::number(b.shadowLights),
               tr("Lights that cast shadows"), r.budget.shadowLights && b.shadowLights > *r.budget.shadowLights);
        for (const plynth::PerformanceFloor& floor : r.performance.floors) {
            const plynth::PerformanceCounts& c = floor.counts;
            addWideRow(fromCore(floor.name),
                       tr("%1 triangles, %2 draw calls, %3, %4 lights (%5 shadows)")
                           .arg(locale.toString(c.triangles)).arg(locale.toString(c.drawCalls))
                           .arg(fromCore(plynth::memoryWords(c.textureMemory))).arg(c.lights).arg(c.shadowLights),
                       tr("The meshes and lights built on this floor"), false);
        }
    }
    addRow(tr("Triangles"), tr("%1 of %2").arg(locale.toString(r.drawnTriangles)).arg(locale.toString(r.budget.buildingTriangles)),
           tr("Triangles drawn in the whole export. A repeated item counts for each place it stands"),
           r.drawnTriangles > r.budget.buildingTriangles);
    if (r.uniqueTriangles != r.drawnTriangles)
        addRow(tr("Stored once"), locale.toString(r.uniqueTriangles),
               tr("Triangles in the files when each repeated mesh is counted once"), false);
    if (r.hiddenFacesRemoved > 0)
        addRow(tr("Hidden faces"),
               tr("%1 removed, %2 triangles").arg(locale.toString(r.hiddenFacesRemoved)).arg(locale.toString(r.hiddenTrianglesRemoved)),
               tr("Faces nobody can see that the export took out, and the triangles they made"), false);
    if (r.instanceMeshes > 0)
        addRow(tr("Instances"), tr("%1 meshes, %2 placements").arg(r.instanceMeshes).arg(r.placements),
               tr("Repeated items written once and placed again and again by the placements file"), false);

    // Items over their limit first, in the order core gave them (largest first).
    std::vector<const plynth::ExportItemOutput*> over;
    for (const plynth::ExportItemOutput& item : r.items)
        if (item.triangles > r.budget.itemTriangles)
            over.push_back(&item);
    if (!over.empty()) {
        addHeading(tr("Items over budget"), tr("Items with more triangles than the item limit"));
        const int shown = std::min<int>(static_cast<int>(over.size()), kItemsShown);
        for (int i = 0; i < shown; ++i) {
            const plynth::ExportItemOutput& item = *over[static_cast<size_t>(i)];
            addWideRow(fromCore(item.name),
                       tr("%1 triangles, %2 placed").arg(locale.toString(item.triangles)).arg(item.placed),
                       tr("More than %1 triangles in one placement").arg(locale.toString(r.budget.itemTriangles)), true);
        }
        if (static_cast<int>(over.size()) > shown)
            addWideRow(tr("and %1 more").arg(static_cast<int>(over.size()) - shown), QString(), QString(), false);
    }

    if (!r.textures.empty()) {
        addHeading(tr("Textures"), tr("The picture files the export wrote into the Textures folder"));
        addRow(tr("Files"), tr("%1, %2").arg(r.textures.size()).arg(locale.formattedDataSize(r.textureBytes)),
               tr("Picture files written and their size on disk"), false);
        const size_t reducedCount = plynth::reducedTextures(r).size();
        addRow(tr("Reduced"), reducedCount == 0 ? tr("none, every texture at full size") : tr("%1 made smaller").arg(reducedCount),
               tr("Textures the texture sizes of the budget made smaller than their source"), false);
        if (std::any_of(r.textures.begin(), r.textures.end(), [](const plynth::ExportTextureOutput& tex) { return !tex.packed.empty(); }))
            addRow(tr("Packing saved"), locale.formattedDataSize(r.ormSavedBytes),
                   tr("Texture memory saved in the engine by packing occlusion, roughness and metallic into one "
                      "picture, at 4 bytes a pixel plus a third for the smaller copies"),
                   false);
        const int total = static_cast<int>(r.textures.size());
        const int shown = showAllTextures_ ? total : std::min(total, kTexturesShown);
        for (int i = 0; i < shown; ++i) {
            const plynth::ExportTextureOutput& tex = r.textures[static_cast<size_t>(i)];
            QString size = QStringLiteral("%1 x %2").arg(tex.width).arg(tex.height);
            QString tip = tr("Written at %1 by %2 pixels").arg(tex.width).arg(tex.height);
            const bool reduced = !tex.constant && tex.sourceWidth > 0 && (tex.width < tex.sourceWidth || tex.height < tex.sourceHeight);
            const bool resized = tex.sourceWidth > 0 && (tex.sourceWidth != tex.width || tex.sourceHeight != tex.height);
            if (reduced) {
                size += tr(", reduced from %1 x %2").arg(tex.sourceWidth).arg(tex.sourceHeight);
                tip = tr("Made smaller by the texture size of the budget. The picture it came from was %1 by %2 pixels")
                          .arg(tex.sourceWidth).arg(tex.sourceHeight);
            } else if (resized) {
                size += tr(", resized from %1 x %2").arg(tex.sourceWidth).arg(tex.sourceHeight);
                tip = tr("Brought to a power of two. The picture it came from was %1 by %2 pixels")
                          .arg(tex.sourceWidth).arg(tex.sourceHeight);
            }
            if (tex.packed.size() == 3) {
                size += tr(", packed");
                tip += tr(". Occlusion, roughness and metallic share this one picture, in the red, green and blue channels");
            }
            addWideRow(fromCore(tex.file), size, tip, false);
        }
        if (total > kTexturesShown) {
            auto* row = new QWidget(content_);
            auto* layout = new QHBoxLayout(row);
            layout->setContentsMargins(0, t.unit(), 0, 0);
            auto* more = new QPushButton(showAllTextures_ ? tr("Show fewer") : tr("Show all %1").arg(total), row);
            Theme::setRole(more, Role::Ghost);
            more->setToolTip(tr("Show every texture the export wrote, or only the first few"));
            layout->addWidget(more);
            layout->addStretch(1);
            connect(more, &QPushButton::clicked, this, [this]() {
                showAllTextures_ = !showAllTextures_;
                rebuild();
            });
            grid_->addWidget(row, grid_->rowCount(), 0, 1, 2);
        }
    }
    show();
}

}
