#include "RuinGroup.h"

#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Ruins.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/RuinCommands.h>

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace plynth::app {

namespace {

// The catalog category the rubble picker lists first.
constexpr const char* kRubbleCategory = "rubble";

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted title that spans the page, above a group of rows.
void addTitle(QGridLayout* grid, const QString& title)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(title, grid->parentWidget());
    label->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int row = grid->rowCount();
    grid->addWidget(label, row, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(row, t.unit() * 6);
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    rows.push_back(name);
    return row;
}

// Adds a check box in the right column of a new row.
QCheckBox* addCheck(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(text, grid->parentWidget());
    box->setFont(t.uiFont(t.sizeNormal()));
    box->setStyle(t.controlStyle());
    box->setToolTip(tip);
    grid->addWidget(box, grid->rowCount(), 1);
    return box;
}

// Says whether an asset record is in the rubble category.
bool isRubble(const plynth::AssetRecord& record)
{
    return std::find(record.categories.begin(), record.categories.end(), std::string(kRubbleCategory)) !=
           record.categories.end();
}

}

// Builds the rows of the group and connects each one to SetRuinCommand.
RuinGroup::RuinGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    QWidget* page = grid->parentWidget();
    addTitle(grid, tr("Ruin"));
    on_ = addCheck(grid, tr("Build as a ruin"),
                   tr("Build a ruined version of the building: broken wall tops and openings, holes in the roofs and "
                      "slabs, no glass or doors and rubble at the breaks. The same seed gives the same ruin."));

    const QString seedTip = tr("The seed of the ruin. Another seed breaks the building another way.");
    int row = addName(grid, tr("Seed"), seedTip, valueRows_);
    seed_ = new QSpinBox(page);
    seed_->setRange(-(std::numeric_limits<int>::max)(), (std::numeric_limits<int>::max)());
    seed_->setFont(t.monoFont(t.sizeNormal()));
    seed_->setKeyboardTracking(false);
    seed_->setStyle(t.controlStyle());
    seed_->setToolTip(seedTip);
    grid->addWidget(seed_, row, 1);
    valueRows_.push_back(seed_);

    const QString amountTip = tr("How ruined it is, from 0.05 (a few breaks) to 1 (a shell).");
    row = addName(grid, tr("Amount"), amountTip, valueRows_);
    amount_ = new QDoubleSpinBox(page);
    amount_->setDecimals(2);
    amount_->setRange(plynth::kMinRuinAmount, plynth::kMaxRuinAmount);
    amount_->setSingleStep(0.05);
    amount_->setFont(t.monoFont(t.sizeNormal()));
    amount_->setKeyboardTracking(false);
    amount_->setStyle(t.controlStyle());
    amount_->setToolTip(amountTip);
    grid->addWidget(amount_, row, 1);
    valueRows_.push_back(amount_);

    roofs_ = addCheck(grid, tr("Break roofs and slabs"),
                      tr("Break holes in the roofs and slabs too, and the tops of the walls under a roof."));
    glass_ = addCheck(grid, tr("Leave out glass and doors"),
                      tr("Leave the glass and doors out of most openings. An opening a break reaches always loses them."));
    rubble_ = addCheck(grid, tr("Rubble"), tr("Put heaps of rubble at the foot of the breaks and under the holes."));
    valueRows_.push_back(roofs_);
    valueRows_.push_back(glass_);
    valueRows_.push_back(rubble_);

    const QString assetTip = tr("A library asset placed at every rubble heap instead of Plynth's heaps. Plynth's heaps "
                                "are built when it is not set or does not fit.");
    row = addName(grid, tr("Rubble asset"), assetTip, valueRows_);
    asset_ = new QPushButton(page);
    asset_->setFont(t.uiFont(t.sizeNormal()));
    asset_->setStyle(t.controlStyle());
    asset_->setToolTip(assetTip);
    grid->addWidget(asset_, row, 1);
    valueRows_.push_back(asset_);

    note_ = new QLabel(page);
    note_->setTextFormat(Qt::PlainText);
    note_->setFont(t.uiFont(t.sizeSmall()));
    note_->setWordWrap(true);
    note_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    note_->setToolTip(tr("Why the ruin cannot be set to these values"));
    note_->setVisible(false);
    grid->addWidget(note_, grid->rowCount(), 0, 1, 2);

    editors_ = {on_, seed_, amount_, roofs_, glass_, rubble_, asset_};
    connect(on_, &QCheckBox::clicked, this, [this](bool on) { setOn(on); });
    connect(seed_, &QSpinBox::valueChanged, this, [this](int value) { edit([value](plynth::Ruin& r) { r.seed = value; }); });
    connect(amount_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { edit([value](plynth::Ruin& r) { r.amount = value; }); });
    connect(roofs_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::Ruin& r) { r.roofs = on; }); });
    connect(glass_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::Ruin& r) { r.glass = on; }); });
    connect(rubble_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::Ruin& r) { r.rubble = on; }); });
    connect(asset_, &QPushButton::clicked, this, [this]() { chooseAsset(); });
}

// Turns the ruin on with its last values, or off.
void RuinGroup::setOn(bool on)
{
    if (refreshing_)
        return;
    if (document_.plan().ruin)
        last_ = *document_.plan().ruin;
    const std::optional<plynth::Ruin> wanted = on ? std::optional<plynth::Ruin>(last_) : std::nullopt;
    const plynth::Status status = controller_.run(std::make_unique<plynth::SetRuinCommand>(wanted));
    note_->setText(status.ok() ? QString() : fromCore(status.message));
    note_->setVisible(!status.ok());
    refresh();
}

// Runs SetRuinCommand after a change. The rows go back to the real values on a refusal.
void RuinGroup::edit(const std::function<void(plynth::Ruin&)>& change)
{
    if (refreshing_ || !document_.plan().ruin)
        return;
    plynth::Ruin values = *document_.plan().ruin;
    change(values);
    if (values == *document_.plan().ruin)
        return;
    const plynth::Status status = controller_.run(std::make_unique<plynth::SetRuinCommand>(values));
    note_->setText(status.ok() ? QString() : fromCore(status.message));
    note_->setVisible(!status.ok());
    if (!status.ok())
        refresh();
}

// Lets the user pick the rubble asset: Plynth's heaps first, then the library's assets with the rubble category
// first. An asset without a size yet is refused with the reason.
void RuinGroup::chooseAsset()
{
    if (!document_.plan().ruin)
        return;
    plynth::AssetCatalog* catalog = controller_.catalog();
    if (catalog == nullptr) {
        QMessageBox::information(asset_->window(), tr("Rubble asset"),
                                 tr("There is no library open. Open the Assets window and set up a library first."));
        return;
    }
    std::vector<plynth::AssetRecord> records;
    for (const plynth::AssetRecord& record : catalog->search(plynth::AssetQuery{}))
        if (record.state != plynth::AssetState::Broken)
            records.push_back(record);
    std::stable_partition(records.begin(), records.end(), isRubble);

    QDialog dialog(asset_->window());
    dialog.setWindowTitle(tr("Choose a rubble asset"));
    auto* column = new QVBoxLayout(&dialog);
    auto* list = new QListWidget(&dialog);
    column->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    column->addWidget(buttons);
    auto* plain = new QListWidgetItem(tr("Plynth's heaps"), list);
    plain->setData(Qt::UserRole, QString());
    for (const plynth::AssetRecord& record : records) {
        auto* item = new QListWidgetItem(fromCore(record.name), list);
        item->setData(Qt::UserRole, fromCore(record.id));
        item->setToolTip(fromCore(record.id));
    }
    list->setCurrentRow(0);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted || list->currentItem() == nullptr)
        return;
    const std::string id = list->currentItem()->data(Qt::UserRole).toString().toStdString();
    if (id.empty()) {
        edit([](plynth::Ruin& r) { r.rubbleAsset.reset(); });
        return;
    }
    const std::optional<plynth::AssetRecord> record = catalog->asset(id);
    if (!record)
        return;
    const plynth::AssetInfoRead read = plynth::readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        QMessageBox::warning(asset_->window(), tr("Rubble asset"), fromCore(read.status.message));
        return;
    }
    const std::optional<plynth::PartAsset> chosen = plynth::partAssetFor(read.info);
    if (!chosen) {
        QMessageBox::warning(asset_->window(), tr("Rubble asset"),
                             tr("The asset %1 has no size yet. Measure it in Blender first.").arg(fromCore(id)));
        return;
    }
    // The same asset again keeps its look; another one starts with none.
    edit([&chosen](plynth::Ruin& r) {
        if (!r.rubbleAsset || r.rubbleAsset->id != chosen->id)
            r.rubbleAsset = chosen;
    });
}

// Fills the rows from the plan's ruin.
void RuinGroup::refresh()
{
    refreshing_ = true;
    const std::optional<plynth::Ruin>& ruin = document_.plan().ruin;
    if (ruin)
        last_ = *ruin;
    const plynth::Ruin& shown = ruin ? *ruin : last_;
    {
        const QSignalBlocker blocker(on_);
        on_->setChecked(ruin.has_value());
    }
    {
        const QSignalBlocker blocker(seed_);
        seed_->setValue(shown.seed);
    }
    if (std::abs(amount_->value() - shown.amount) > 1e-9) {
        const QSignalBlocker blocker(amount_);
        amount_->setValue(shown.amount);
    }
    for (QCheckBox* box : {roofs_, glass_, rubble_}) {
        const QSignalBlocker blocker(box);
        box->setChecked(box == roofs_ ? shown.roofs : box == glass_ ? shown.glass : shown.rubble);
    }
    asset_->setText(shown.rubbleAsset ? fromCore(shown.rubbleAsset->id) : tr("Plynth's heaps"));
    for (QWidget* row : valueRows_)
        row->setVisible(ruin.has_value());
    if (note_->text().isEmpty())
        note_->setVisible(false);
    refreshing_ = false;
}

}
