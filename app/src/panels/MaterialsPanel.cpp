#include "MaterialsPanel.h"

#include "catalog/CatalogLook.h"
#include "catalog/LibraryHost.h"
#include "materials/MaterialPreview.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PaneFit.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"

#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/MaterialClass.h>
#include <plynth/core/catalog/MaterialInfo.h>

#include <QComboBox>
#include <QEvent>
#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

namespace {

constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kPixmapRole = Qt::UserRole + 2;
constexpr int kStateRole = Qt::UserRole + 3;
constexpr int kStateColorRole = Qt::UserRole + 4;
constexpr int kTileRole = Qt::UserRole + 5;
constexpr int kSearchDelayMs = 200;

const QString kAllGroups = QStringLiteral("*");
const QString kUncategorized = QStringLiteral("-");
const QString kAnyClass = QStringLiteral("*");

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Turns a Qt text into a core text.
std::string toCore(const QString& text)
{
    return text.toStdString();
}

// Draws one grid tile: the thumbnail or the reason there is none, then the name and the tile size.
class TileDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    // The cell size: the picture square with room round it, plus the name and the tile size line.
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override
    {
        const Theme& t = Theme::instance();
        return QSize(t.materialGridThumb() + 2 * t.gapTight(),
                     t.materialGridThumb() + 3 * t.gapTight() + t.textStyle(TextRole::Label).lineHeight +
                         t.textStyle(TextRole::Mono).lineHeight);
    }

    // Paints the tile: a soft fill under the pointer, the selection fill and the amber outline on the chosen
    // one, the picture or the reason there is none, then the name and the tile size.
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const Theme& t = Theme::instance();
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        const int tile = t.materialGridThumb();
        const QRect cell = option.rect;
        const bool selected = option.state & QStyle::State_Selected;
        paintTileBack(p, cell, selected, option.state & QStyle::State_MouseOver);
        const QRect image(cell.left() + (cell.width() - tile) / 2, cell.top() + t.gapTight(), tile, tile);
        const QString state = index.data(kStateRole).toString();
        if (state.isEmpty()) {
            const QPixmap pixmap = index.data(kPixmapRole).value<QPixmap>();
            const QSizeF logical = QSizeF(pixmap.size()) / pixmap.devicePixelRatio();
            p->setPen(Qt::NoPen);
            p->setBrush(t.ground());
            p->drawRoundedRect(image, t.radiusControl(), t.radiusControl());
            p->drawPixmap(QPointF(image.left() + (tile - logical.width()) / 2.0,
                                  image.top() + (tile - logical.height()) / 2.0),
                          pixmap);
        } else {
            p->setPen(Qt::NoPen);
            p->setBrush(t.raised());
            p->drawRoundedRect(image, t.radiusControl(), t.radiusControl());
            p->setPen(index.data(kStateColorRole).value<QColor>());
            p->setFont(t.font(TextRole::Small));
            p->drawText(image, Qt::AlignCenter | Qt::TextWordWrap, state);
        }
        const qreal edge = selected ? qreal(t.focusRing()) : 1.0;
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(selected ? t.signalAmber() : t.divider(), edge));
        p->drawRoundedRect(QRectF(image).adjusted(edge / 2, edge / 2, -edge / 2, -edge / 2), t.radiusControl(),
                           t.radiusControl());

        const int nameHeight = t.textStyle(TextRole::Label).lineHeight;
        const QRect nameRect(image.left(), image.bottom() + 1 + t.gapTight(), tile, nameHeight);
        p->setPen(t.text());
        p->setFont(t.font(TextRole::Label));
        p->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                    p->fontMetrics().elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                                                nameRect.width()));
        p->setPen(t.muted());
        p->setFont(t.font(TextRole::Mono));
        p->drawText(QRect(nameRect.left(), nameRect.bottom() + 1, tile, t.textStyle(TextRole::Mono).lineHeight),
                    Qt::AlignLeft | Qt::AlignVCenter,
                    p->fontMetrics().elidedText(index.data(kTileRole).toString(), Qt::ElideRight, tile));
        p->restore();
    }
};

// The words for a map channel.
QString channelText(plynth::MapChannel channel)
{
    switch (channel) {
    case plynth::MapChannel::BaseColor: return QObject::tr("Base color");
    case plynth::MapChannel::Normal: return QObject::tr("Normal");
    case plynth::MapChannel::Roughness: return QObject::tr("Roughness");
    case plynth::MapChannel::Metallic: return QObject::tr("Metallic");
    case plynth::MapChannel::Opacity: return QObject::tr("Opacity");
    case plynth::MapChannel::Occlusion: return QObject::tr("Occlusion");
    case plynth::MapChannel::Emission: return QObject::tr("Glow");
    case plynth::MapChannel::Height: return QObject::tr("Height");
    case plynth::MapChannel::Specular: return QObject::tr("Specular");
    case plynth::MapChannel::SpecularTint: return QObject::tr("Specular tint");
    case plynth::MapChannel::Transmission: return QObject::tr("Transmission");
    case plynth::MapChannel::Subsurface: return QObject::tr("Subsurface");
    case plynth::MapChannel::SubsurfaceRadius: return QObject::tr("Subsurface radius");
    case plynth::MapChannel::Sheen: return QObject::tr("Sheen");
    case plynth::MapChannel::SheenTint: return QObject::tr("Sheen tint");
    case plynth::MapChannel::SheenRoughness: return QObject::tr("Sheen roughness");
    case plynth::MapChannel::Coat: return QObject::tr("Clear coat");
    case plynth::MapChannel::CoatRoughness: return QObject::tr("Clear coat roughness");
    case plynth::MapChannel::CoatNormal: return QObject::tr("Clear coat normal");
    }
    return QString();
}

// How a map was made, in plain words.
QString originText(const plynth::MaterialMap& map)
{
    switch (map.origin) {
    case plynth::MapOrigin::File: return QObject::tr("from %1").arg(fromCore(map.detail));
    case plynth::MapOrigin::Value: return QObject::tr("value %1").arg(fromCore(map.detail));
    case plynth::MapOrigin::Baked: return QObject::tr("baked");
    case plynth::MapOrigin::None: return QObject::tr("none");
    }
    return QString();
}

// A tile size spin box in metres.
QDoubleSpinBox* makeTileSpin(const QString& tip, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(parent);
    spin->setDecimals(3);
    spin->setRange(plynth::kMinTileSize, plynth::kMaxTileSize);
    spin->setSingleStep(0.05);
    spin->setSuffix(QObject::tr(" m"));
    spin->setFont(t.font(TextRole::Mono));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    return spin;
}

}

// Builds the controls, the grid and the details.
MaterialsPanel::MaterialsPanel(LibraryHost& host, QWidget* parent) : QWidget(parent), host_(host)
{
    const Theme& t = Theme::instance();

    auto* column = new QVBoxLayout(this);
    column_ = column;
    column->setContentsMargins(t.sectionGap(), t.gapWide(), t.sectionGap(), t.gapWide());
    column->setSpacing(t.gap());
    buildControls(column);

    pages_ = new QStackedWidget(this);
    noLibrary_ = new EmptyState("folder", tr("No library folder is set."), pages_);
    QPushButton* openSetup = noLibrary_->setAction(tr("Open setup check"), Role::Primary);
    openSetup->setToolTip(tr("Open the setup check to choose or create the library folder"));
    connect(openSetup, &QPushButton::clicked, this, &MaterialsPanel::setupRequested);
    pages_->addWidget(noLibrary_);
    noMaterials_ = new EmptyState("materials", tr("No materials yet. Materials you add to the library show up here, with their thumbnails."),
                                  pages_);
    samples_ = noMaterials_->setAction(tr("Add the sample materials"), Role::Secondary);
    samples_->setToolTip(tr("Import the sample materials that come with Plynth. New projects use them by default"));
    connect(samples_, &QPushButton::clicked, this, &MaterialsPanel::samplesRequested);
    pages_->addWidget(noMaterials_);

    // The grid takes the width of the window and grows with it; the details of the selected material sit on its right.
    splitter_ = new QSplitter(Qt::Horizontal, pages_);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(t.unit());

    model_ = new QStandardItemModel(this);
    gridPages_ = new QStackedWidget(splitter_);
    grid_ = new QListView(gridPages_);
    grid_->setModel(model_);
    grid_->setViewMode(QListView::IconMode);
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setUniformItemSizes(true);
    grid_->setWrapping(true);
    grid_->setSpacing(t.unit() / 2);
    grid_->setSelectionMode(QAbstractItemView::SingleSelection);
    grid_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    grid_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    grid_->setMouseTracking(true);
    grid_->viewport()->setAttribute(Qt::WA_Hover, true);
    grid_->setItemDelegate(new TileDelegate(grid_));
    grid_->setToolTip(tr("The materials in the library. Click one to see and edit its details"));
    grid_->setMinimumHeight(t.materialGridThumb() + t.unit() * 14);
    gridPages_->addWidget(grid_);
    gridEmpty_ = new EmptyState("search", tr("No material matches the search and the filters."), gridPages_);
    QPushButton* clear = gridEmpty_->setAction(tr("Clear filters"), Role::Secondary);
    clear->setToolTip(tr("Show every material again"));
    connect(clear, &QPushButton::clicked, this, &MaterialsPanel::clearFilters);
    gridPages_->addWidget(gridEmpty_);
    splitter_->addWidget(gridPages_);

    buildDetails();
    splitter_->addWidget(detailsScroll_);
    fitPaneWidth(detailsScroll_, t.detailsMinWidth(), t.detailsMaxWidth());
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 0);
    detailsScroll_->hide();
    grid_->installEventFilter(this);
    connect(splitter_, &QSplitter::splitterMoved, this, [this]() { QTimer::singleShot(0, this, [this]() { snapSplit(); }); });
    pages_->addWidget(splitter_);
    column->addWidget(pages_, 1);

    connect(grid_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this]() {
        if (refreshing_)
            return;
        const QModelIndex index = grid_->currentIndex();
        current_.reset();
        if (index.isValid() && host_.materialCatalog())
            current_ = host_.materialCatalog()->material(toCore(index.data(kIdRole).toString()));
        showDetails();
    });
    connect(&host_, &LibraryHost::materialsChanged, this, &MaterialsPanel::refresh);
    connect(&host_, &LibraryHost::libraryChanged, this, &MaterialsPanel::refresh);
    connect(&host_, &LibraryHost::rescanRunning, this, [this](bool materials, bool running) {
        if (materials == true)
            showRescan(running);
    });
    refresh();
}

// Builds the top of the window: the title with the count, Rescan and Import, then the search box, the group and
// class filters and the three group buttons on one row.
void MaterialsPanel::buildControls(QVBoxLayout* column)
{
    const Theme& t = Theme::instance();
    controls_ = new QWidget(this);
    auto* box = new QVBoxLayout(controls_);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(t.gap());

    auto* head = new QHBoxLayout();
    head->setSpacing(t.gap());
    head->addWidget(textLabel(tr("Materials"), TextRole::Title, controls_));
    countLabel_ = textLabel(QString(), TextRole::Small, controls_);
    countLabel_->setToolTip(tr("How many materials match the search and the group"));
    head->addWidget(countLabel_, 0, Qt::AlignBottom);
    // The rescan shows its progress in the free part of this row, so nothing below it moves.
    rescanLine_ = new ProgressLine(controls_);
    QSizePolicy keep = rescanLine_->sizePolicy();
    keep.setRetainSizeWhenHidden(true);
    rescanLine_->setSizePolicy(keep);
    rescanLine_->hide();
    head->addWidget(rescanLine_, 1);
    rescan_ = new QPushButton(tr("Rescan"), controls_);
    Theme::setRole(rescan_, Role::Ghost);
    rescan_->setToolTip(tr("Read the materials folder again and update the index"));
    connect(rescan_, &QPushButton::clicked, this, &MaterialsPanel::rescanRequested);
    import_ = new QPushButton(tr("Import"), controls_);
    Theme::setRole(import_, Role::Primary);
    import_->setToolTip(tr("Open the Import materials window"));
    import_->setEnabled(false);
    connect(import_, &QPushButton::clicked, this, &MaterialsPanel::importRequested);
    head->addWidget(rescan_);
    head->addWidget(import_);
    box->addLayout(head);

    auto* filters = new QHBoxLayout();
    filters->setSpacing(t.gapTight());
    search_ = new QLineEdit(controls_);
    search_->setPlaceholderText(tr("Search materials"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icon("search"), QLineEdit::LeadingPosition);
    search_->setToolTip(tr("Type part of a name, tag or group. The grid filters as you type"));
    filters->addWidget(search_, 2);
    searchTimer_ = new QTimer(this);
    searchTimer_->setSingleShot(true);
    searchTimer_->setInterval(kSearchDelayMs);
    connect(search_, &QLineEdit::textChanged, searchTimer_, qOverload<>(&QTimer::start));
    connect(searchTimer_, &QTimer::timeout, this, &MaterialsPanel::fillGrid);

    group_ = new QComboBox(controls_);
    group_->setStyle(t.controlStyle());
    group_->setToolTip(tr("Show only one group, or the materials that have no group yet"));
    group_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    filters->addWidget(group_, 1);
    connect(group_, &QComboBox::activated, this, &MaterialsPanel::fillGrid);
    connect(group_, &QComboBox::currentIndexChanged, this, &MaterialsPanel::updateGroupButtons);

    classFilter_ = new QComboBox(controls_);
    classFilter_->setStyle(t.controlStyle());
    classFilter_->setToolTip(tr("Show only materials of one class, such as metal or wood"));
    classFilter_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    fillClassFilter();
    filters->addWidget(classFilter_, 1);
    connect(classFilter_, &QComboBox::activated, this, &MaterialsPanel::fillGrid);

    addGroup_ = new QPushButton(tr("Add group"), controls_);
    Theme::setRole(addGroup_, Role::Ghost);
    addGroup_->setToolTip(tr("Make a new material group"));
    connect(addGroup_, &QPushButton::clicked, this, &MaterialsPanel::addGroup);
    renameGroup_ = new QPushButton(tr("Rename group"), controls_);
    Theme::setRole(renameGroup_, Role::Ghost);
    renameGroup_->setToolTip(tr("Change the name of the group shown in the filter"));
    connect(renameGroup_, &QPushButton::clicked, this, &MaterialsPanel::renameGroup);
    removeGroup_ = new QPushButton(tr("Remove group"), controls_);
    Theme::setRole(removeGroup_, Role::Danger);
    removeGroup_->setToolTip(tr("Delete the group shown in the filter. The materials stay but lose the group"));
    connect(removeGroup_, &QPushButton::clicked, this, &MaterialsPanel::removeGroup);
    filters->addWidget(addGroup_);
    filters->addWidget(renameGroup_);
    filters->addWidget(removeGroup_);
    box->addLayout(filters);
    column->addWidget(controls_);
}

// Builds the details area for the selected material: the picture, the name and the id, then the texture size
// and placement, the fields on one label grid, the groups, the maps in a folded section and the buttons in
// their fixed places.
void MaterialsPanel::buildDetails()
{
    const Theme& t = Theme::instance();
    detailsScroll_ = new QScrollArea(splitter_);
    detailsScroll_->setWidgetResizable(true);
    plainPane(detailsScroll_);
    auto* body = new QWidget();
    auto* box = new QVBoxLayout(body);
    box->setContentsMargins(t.gapWide(), 0, t.gapWide(), 0);
    box->setSpacing(t.gapTight());

    thumb_ = new QLabel(body);
    thumb_->setFixedSize(t.thumbnailLarge(), t.thumbnailLarge());
    thumb_->setAlignment(Qt::AlignCenter);
    thumb_->setToolTip(tr("The thumbnail from Blender: a sphere and a flat tile at real size. A missing one reads Rendering, a failed one Render failed"));
    box->addWidget(thumb_, 0, Qt::AlignHCenter);

    name_ = new QLineEdit(body);
    name_->setFont(t.font(TextRole::Heading));
    name_->setToolTip(tr("The name of the material. Press Enter to save a new name"));
    box->addWidget(name_);
    connect(name_, &QLineEdit::editingFinished, this, [this]() {
        if (refreshing_ || !current_ || name_->text().trimmed() == fromCore(current_->name))
            return;
        plynth::MaterialEdit edit;
        edit.name = toCore(name_->text().trimmed());
        applyEdit(edit);
    });

    idLabel_ = quietElided(TextRole::Mono, body);
    idLabel_->setToolTip(tr("The id of the material, used by the command line and the plan"));
    idLabel_->setTextInteractionFlags(Qt::NoTextInteraction);
    box->addWidget(idLabel_);
    sourceLabel_ = quietElided(TextRole::Mono, body);
    sourceLabel_->setToolTip(tr("Where the material came from"));
    box->addWidget(sourceLabel_);

    problems_ = new QLabel(body);
    problems_->setTextFormat(Qt::PlainText);
    problems_->setWordWrap(true);
    t.setText(problems_, TextRole::Small);
    Theme::setTone(problems_, Tone::Warning);
    problems_->setToolTip(tr("Warnings from the import and the last render"));
    box->addWidget(problems_);
    box->addSpacing(t.gapTight());

    auto* texture = new InspectorSection(tr("Texture"), body);
    auto* tileBox = new QWidget(body);
    auto* tileRow = new QHBoxLayout(tileBox);
    tileRow->setContentsMargins(0, 0, 0, 0);
    tileRow->setSpacing(t.gapTight());
    tileWidth_ = makeTileSpin(tr("Real width of one tile of the texture, along the wall or floor. Press Enter to save; the thumbnail is rendered again"),
                              tileBox);
    tileHeight_ = makeTileSpin(tr("Real height of one tile of the texture. Press Enter to save; the thumbnail is rendered again"),
                               tileBox);
    tileRow->addWidget(tileWidth_, 1);
    tileRow->addWidget(quietLabel(QStringLiteral("x"), TextRole::Mono, tileBox));
    tileRow->addWidget(tileHeight_, 1);
    texture->addRow(tr("Tile size"), tileBox);
    const auto tileEdited = [this]() {
        if (refreshing_ || !current_)
            return;
        const plynth::TileSize size{tileWidth_->value(), tileHeight_->value()};
        if (size == current_->tileSize)
            return;
        plynth::MaterialEdit edit;
        edit.tileSize = size;
        const QString id = fromCore(current_->id);
        applyEdit(edit);
        emit retryRequested(id);
    };
    connect(tileWidth_, &QDoubleSpinBox::editingFinished, this, tileEdited);
    connect(tileHeight_, &QDoubleSpinBox::editingFinished, this, tileEdited);

    const auto makePlaceSpin = [&](double limit, double step, const QString& suffix, const QString& tip) {
        auto* spin = new QDoubleSpinBox(body);
        spin->setDecimals(3);
        spin->setRange(-limit, limit);
        spin->setSingleStep(step);
        spin->setSuffix(suffix);
        spin->setFont(t.font(TextRole::Mono));
        spin->setKeyboardTracking(false);
        spin->setStyle(t.controlStyle());
        spin->setToolTip(tip);
        return spin;
    };
    offsetU_ = makePlaceSpin(plynth::kMaxUvOffset, 0.05, tr(" m"),
                             tr("Move the texture along every surface with this material, in metres. Press Enter to save; rebuild to see it"));
    offsetV_ = makePlaceSpin(plynth::kMaxUvOffset, 0.05, tr(" m"),
                             tr("Move the texture up every surface with this material, or across a floor, in metres"));
    rotation_ = makePlaceSpin(plynth::kMaxUvRotation, 5.0, tr(" deg"),
                              tr("Turn the texture on every surface with this material counter clockwise, in degrees"));
    texture->addRow(tr("Offset along"), offsetU_);
    texture->addRow(tr("Offset up"), offsetV_);
    texture->addRow(tr("Rotation"), rotation_);
    const auto placementEdited = [this]() {
        if (refreshing_ || !current_)
            return;
        const std::array<double, 2> offset{offsetU_->value(), offsetV_->value()};
        if (offset == shownOffset_ && rotation_->value() == shownRotation_)
            return;
        plynth::MaterialEdit edit;
        edit.uvOffset = offset;
        edit.uvRotation = rotation_->value();
        shownOffset_ = offset;
        shownRotation_ = rotation_->value();
        applyEdit(edit);
    };
    for (QDoubleSpinBox* spin : {offsetU_, offsetV_, rotation_})
        connect(spin, &QDoubleSpinBox::editingFinished, this, placementEdited);
    box->addWidget(texture);
    box->addSpacing(t.gapTight());

    auto* fields = new InspectorSection(tr("Details"), body);
    class_ = new QComboBox(body);
    class_->setStyle(t.controlStyle());
    class_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    class_->setToolTip(tr("What the material is made of. An engine link makes one parent material for each class, so one change there reaches every material of the class"));
    for (const plynth::MaterialClass value : plynth::allMaterialClasses())
        class_->addItem(fromCore(std::string(plynth::materialClassLabel(value))), fromCore(std::string(plynth::materialClassName(value))));
    fields->addRow(tr("Class"), class_);
    connect(class_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_ || !current_)
            return;
        plynth::MaterialEdit edit;
        edit.materialClass = plynth::materialClassFromName(toCore(class_->itemData(index).toString()));
        applyEdit(edit);
    });

    license_ = new QComboBox(body);
    license_->setStyle(t.controlStyle());
    license_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    license_->setToolTip(tr("The license the material came with"));
    fields->addRow(tr("License"), license_);
    connect(license_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_ || !current_)
            return;
        plynth::MaterialEdit edit;
        edit.license = toCore(license_->itemData(index).toString());
        applyEdit(edit);
    });

    author_ = new QLineEdit(body);
    author_->setMaxLength(static_cast<int>(plynth::kMaxAuthorLength));
    author_->setPlaceholderText(tr("Unknown"));
    author_->setToolTip(tr("Who made the material, shown in the license report. Press Enter to save"));
    fields->addRow(tr("Author"), author_);
    connect(author_, &QLineEdit::editingFinished, this, [this]() {
        if (refreshing_ || !current_ || author_->text().trimmed() == shownAuthor_)
            return;
        plynth::MaterialEdit edit;
        edit.author = toCore(author_->text().trimmed());
        applyEdit(edit);
    });

    tags_ = new QLineEdit(body);
    tags_->setPlaceholderText(tr("Separated by commas"));
    tags_->setToolTip(tr("Words that help find the material, separated by commas. Lower case letters, digits, _ and -. "
                         "Press Enter to save"));
    fields->addRow(tr("Tags"), tags_);
    connect(tags_, &QLineEdit::editingFinished, this, [this]() {
        if (refreshing_ || !current_)
            return;
        std::vector<std::string> tags;
        for (const QString& part : tags_->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString tag = part.trimmed().toLower();
            if (!tag.isEmpty())
                tags.push_back(toCore(tag));
        }
        std::sort(tags.begin(), tags.end());
        tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
        if (tags == current_->tags)
            return;
        plynth::MaterialEdit edit;
        edit.tags = tags;
        applyEdit(edit);
    });
    box->addWidget(fields);
    box->addSpacing(t.gapTight());

    groupsSection_ = new InspectorSection(tr("Groups"), body);
    groups_ = new QListWidget(body);
    groups_->setStyle(t.controlStyle());
    groups_->setFixedHeight(t.unit() * 40);
    groups_->setToolTip(tr("Tick every group the material belongs to"));
    groupsSection_->addWide(groups_);
    box->addWidget(groupsSection_);
    connect(groups_, &QListWidget::itemChanged, this, [this]() {
        if (refreshing_ || !current_)
            return;
        std::vector<std::string> ids;
        for (int i = 0; i < groups_->count(); ++i)
            if (groups_->item(i)->checkState() == Qt::Checked)
                ids.push_back(toCore(groups_->item(i)->data(kIdRole).toString()));
        plynth::MaterialEdit edit;
        edit.groups = ids;
        applyEdit(edit);
    });
    box->addSpacing(t.gapTight());

    // The list of maps is long and only read, so it stays folded until asked for.
    mapsSection_ = new InspectorSection(tr("Maps"), body);
    mapsSection_->setToolTip(tr("The images the material is made of and how each was made: from a file, a single value, baked from Blender nodes, or none"));
    textureLabel_ = quietLabel(QString(), TextRole::Mono, body);
    textureLabel_->setToolTip(tr("Size in pixels of the base color image"));
    mapsSection_->addWide(textureLabel_);
    mapsBox_ = new QWidget(body);
    mapsGrid_ = new QGridLayout(mapsBox_);
    mapsGrid_->setContentsMargins(0, 0, 0, 0);
    mapsGrid_->setHorizontalSpacing(t.gap());
    mapsGrid_->setVerticalSpacing(t.unit());
    mapsGrid_->setColumnStretch(1, 1);
    mapsSection_->addWide(mapsBox_);
    mapsSection_->setAdvanced(true);
    box->addWidget(mapsSection_);

    // Remove sits bottom left; the folder is a quiet button and the render job sits at the right.
    auto* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, t.gapTight(), 0, 0);
    buttons->setSpacing(t.gapTight());
    retry_ = new QPushButton(tr("Retry render"), body);
    Theme::setRole(retry_, Role::Secondary);
    retry_->setToolTip(tr("Clean the maps again and render a new thumbnail"));
    retry_->setEnabled(false);
    connect(retry_, &QPushButton::clicked, this, [this]() {
        if (current_)
            emit retryRequested(fromCore(current_->id));
    });
    openFolder_ = new QPushButton(tr("Open folder"), body);
    Theme::setRole(openFolder_, Role::Ghost);
    openFolder_->setToolTip(tr("Open the folder of the material in Explorer"));
    connect(openFolder_, &QPushButton::clicked, this, [this]() {
        if (current_)
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(current_->folder.wstring())));
    });
    remove_ = new QPushButton(tr("Remove"), body);
    Theme::setRole(remove_, Role::Danger);
    remove_->setToolTip(tr("Delete the material and its folder from the library. This cannot be undone"));
    connect(remove_, &QPushButton::clicked, this, &MaterialsPanel::removeSelected);
    buttons->addWidget(remove_);
    buttons->addStretch(1);
    buttons->addWidget(openFolder_);
    buttons->addWidget(retry_);
    box->addLayout(buttons);
    box->addSpacing(t.gapWide());
    box->addStretch(1);
    detailsScroll_->setWidget(body);
}

// Turns Import and the sample button on or off.
void MaterialsPanel::setImportEnabled(bool enabled, const QString& tip)
{
    import_->setEnabled(enabled);
    import_->setToolTip(plainToolTip(tip));
    samples_->setEnabled(enabled);
}

// Puts the import queue under the controls, so it shows over the empty state and over the grid alike.
void MaterialsPanel::setQueueView(QWidget* view)
{
    column_->insertWidget(1, view);
}

// Scrolls the details to the group list and puts the focus on it.
void MaterialsPanel::showGroups()
{
    if (!current_)
        return;
    groupsSection_->setFolded(false);
    detailsScroll_->ensureWidgetVisible(groups_);
    groups_->setFocus();
}

// Reads the catalog again and rebuilds the filter, the grid and the details.
void MaterialsPanel::refresh()
{
    const QString keep = current_ ? fromCore(current_->id) : QString();
    tileCache_.clear();
    const bool open = host_.hasLibrary() && host_.materialCatalog() != nullptr;
    controls_->setVisible(open);
    if (!open) {
        refreshing_ = true;
        noLibrary_->setLine(host_.libraryProblem().isEmpty() ? tr("No library folder is set.") : host_.libraryProblem());
        pages_->setCurrentWidget(noLibrary_);
        model_->clear();
        current_.reset();
        detailsScroll_->hide();
        refreshing_ = false;
        return;
    }
    if (host_.materialCatalog()->materialCount() == 0) {
        refreshing_ = true;
        pages_->setCurrentWidget(noMaterials_);
        model_->clear();
        current_.reset();
        detailsScroll_->hide();
        fillGroupFilter();
        refreshing_ = false;
        return;
    }
    pages_->setCurrentWidget(splitter_);
    fillGroupFilter();
    current_.reset();
    if (!keep.isEmpty() && host_.materialCatalog()->material(toCore(keep)))
        current_ = host_.materialCatalog()->material(toCore(keep));
    fillGrid();
}

// Fills the group filter with the groups and their counts, keeping what was chosen when it still exists.
void MaterialsPanel::fillGroupFilter()
{
    const QVariant keep = group_->currentData();
    group_->clear();
    group_->addItem(tr("All groups"), kAllGroups);
    if (!host_.materialCatalog())
        return;
    plynth::MaterialQuery loose;
    loose.uncategorizedOnly = true;
    group_->addItem(tr("Uncategorized (%1)").arg(host_.materialCatalog()->search(loose).size()), kUncategorized);
    for (const plynth::MaterialGroupEntry& entry : host_.materialCatalog()->groups())
        group_->addItem(QStringLiteral("%1 (%2)").arg(fromCore(entry.name)).arg(entry.materialCount), fromCore(entry.id));
    const int index = group_->findData(keep);
    group_->setCurrentIndex(index >= 0 ? index : 0);
    updateGroupButtons();
}

// Fills the class filter with Any class and every class.
void MaterialsPanel::fillClassFilter()
{
    const QVariant keep = classFilter_->currentData();
    classFilter_->clear();
    classFilter_->addItem(tr("Any class"), kAnyClass);
    for (const plynth::MaterialClass value : plynth::allMaterialClasses())
        classFilter_->addItem(fromCore(std::string(plynth::materialClassLabel(value))), fromCore(std::string(plynth::materialClassName(value))));
    const int index = classFilter_->findData(keep);
    classFilter_->setCurrentIndex(index >= 0 ? index : 0);
}

// Turns Rename and Remove on only while a real group that is not built in is chosen in the filter.
void MaterialsPanel::updateGroupButtons()
{
    if (!group_ || !renameGroup_)
        return;
    const QString id = group_->currentData().toString();
    const bool real = !id.isEmpty() && id != kAllGroups && id != kUncategorized;
    bool builtIn = false;
    if (real && host_.materialCatalog())
        for (const plynth::MaterialGroupEntry& entry : host_.materialCatalog()->groups())
            if (fromCore(entry.id) == id)
                builtIn = entry.builtIn;
    renameGroup_->setEnabled(real && !builtIn);
    removeGroup_->setEnabled(real && !builtIn);
    const QString why = tr("Built-in groups cannot be renamed or removed.");
    renameGroup_->setToolTip(builtIn ? why : tr("Change the name of the group shown in the filter"));
    removeGroup_->setToolTip(builtIn ? why : tr("Delete the group shown in the filter. The materials stay but lose the group"));
}

// Asks for a name and adds a group with an id made from it.
void MaterialsPanel::addGroup()
{
    plynth::MaterialCatalog* catalog = host_.materialCatalog();
    if (!catalog)
        return;
    const QString name = askText(this, tr("Add group"), tr("Name the new material group."), tr("Add"), QString(),
                                 tr("The name of the group, as the filter and the details show it"));
    if (name.isEmpty())
        return;
    const std::string id = plynth::uniqueCatalogId(plynth::catalogIdFromName(name.toStdString()),
                                                   [catalog](std::string_view candidate) {
                                                       for (const plynth::MaterialGroupEntry& entry : catalog->groups())
                                                           if (entry.id == candidate)
                                                               return true;
                                                       return false;
                                                   });
    const plynth::Status status = catalog->addGroup(id, name.toStdString());
    if (!status.ok())
        emit message(fromCore(status.message));
    host_.materialsEdited();
    if (status.ok()) {
        const int index = group_->findData(fromCore(id));
        if (index >= 0) {
            group_->setCurrentIndex(index);
            fillGrid();
        }
    }
}

// Asks for a new name for the group chosen in the filter.
void MaterialsPanel::renameGroup()
{
    plynth::MaterialCatalog* catalog = host_.materialCatalog();
    if (!catalog || !renameGroup_->isEnabled())
        return;
    const QString id = group_->currentData().toString();
    QString current = group_->currentText();
    for (const plynth::MaterialGroupEntry& entry : catalog->groups())
        if (fromCore(entry.id) == id)
            current = fromCore(entry.name);
    const QString name = askText(this, tr("Rename group"), tr("Give the group %1 a new name.").arg(current), tr("Rename"),
                                 current, tr("The new name of the group"));
    if (name.isEmpty())
        return;
    const plynth::Status status = catalog->renameGroup(id.toStdString(), name.toStdString());
    if (!status.ok())
        emit message(fromCore(status.message));
    host_.materialsEdited();
}

// Asks, then removes the group chosen in the filter, saying how many materials lose it.
void MaterialsPanel::removeGroup()
{
    plynth::MaterialCatalog* catalog = host_.materialCatalog();
    if (!catalog || !removeGroup_->isEnabled())
        return;
    const QString id = group_->currentData().toString();
    QString name = group_->currentText();
    int count = 0;
    for (const plynth::MaterialGroupEntry& entry : catalog->groups())
        if (fromCore(entry.id) == id) {
            name = fromCore(entry.name);
            count = entry.materialCount;
        }
    if (!confirmDelete(this, tr("Remove group"),
                       tr("Remove the group %1? %n material(s) lose it. The materials stay in the library.", nullptr, count).arg(name),
                       tr("Remove"), tr("Delete the group"), tr("Keep the group")))
        return;
    const plynth::Status status = catalog->removeGroup(id.toStdString());
    if (!status.ok())
        emit message(fromCore(status.message));
    host_.materialsEdited();
}

// The tile picture of a material, from disk and kept until the next refresh.
QPixmap MaterialsPanel::tilePixmap(const plynth::MaterialRecord& record)
{
    const QString file = QString::fromStdWString(record.thumbFile.wstring());
    const auto found = tileCache_.constFind(file);
    if (found != tileCache_.constEnd())
        return found.value();
    QImageReader reader(file);
    const qreal ratio = devicePixelRatioF();
    const int pixels = qRound(Theme::instance().materialGridThumb() * ratio);
    if (reader.size().isValid())
        reader.setScaledSize(reader.size().scaled(pixels, pixels, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    QPixmap pixmap;
    if (!image.isNull()) {
        pixmap = QPixmap::fromImage(image);
        pixmap.setDevicePixelRatio(ratio);
    }
    tileCache_.insert(file, pixmap);
    return pixmap;
}

// Runs the search with the text and the group, fills the grid and keeps the selected material selected.
void MaterialsPanel::fillGrid()
{
    if (!host_.materialCatalog())
        return;
    const Theme& t = Theme::instance();
    plynth::MaterialQuery query;
    query.text = toCore(search_->text().trimmed());
    const QString groupId = group_->currentData().toString();
    if (groupId == kUncategorized)
        query.uncategorizedOnly = true;
    else if (!groupId.isEmpty() && groupId != kAllGroups)
        query.group = toCore(groupId);
    if (classFilter_ && classFilter_->currentData().toString() != kAnyClass)
        query.materialClass = plynth::materialClassFromName(toCore(classFilter_->currentData().toString()));

    const QString keep = current_ ? fromCore(current_->id) : QString();
    refreshing_ = true;
    model_->clear();
    const std::vector<plynth::MaterialRecord> found = host_.materialCatalog()->search(query);
    for (const plynth::MaterialRecord& record : found) {
        auto* item = new QStandardItem(fromCore(record.name));
        item->setData(fromCore(record.id), kIdRole);
        item->setData(MaterialPreview::tileText(record.tileSize), kTileRole);
        item->setToolTip(plainToolTip(tr("%1. Click to see and edit its details").arg(fromCore(record.name))));
        QString state;
        QColor color = t.muted();
        if (record.state == plynth::MaterialState::Broken) {
            state = tr("Broken");
            color = t.danger();
        } else if (record.thumbnail == plynth::ThumbnailState::Failed) {
            state = tr("Render failed");
            color = t.danger();
        } else if (record.thumbnail == plynth::ThumbnailState::Missing) {
            state = tr("Rendering");
        } else {
            const QPixmap pixmap = tilePixmap(record);
            if (pixmap.isNull()) {
                state = tr("Render failed");
                color = t.danger();
            } else {
                item->setData(pixmap, kPixmapRole);
            }
        }
        item->setData(state, kStateRole);
        item->setData(color, kStateColorRole);
        model_->appendRow(item);
    }
    countLabel_->setText(found.size() == 1 ? tr("1 material") : tr("%1 materials").arg(found.size()));
    // The library has materials here, so an empty grid means the search and the filters match none.
    gridPages_->setCurrentWidget(found.empty() ? static_cast<QWidget*>(gridEmpty_) : static_cast<QWidget*>(grid_));
    current_.reset();
    for (int row = 0; row < model_->rowCount() && !keep.isEmpty(); ++row) {
        const QModelIndex index = model_->index(row, 0);
        if (index.data(kIdRole).toString() == keep) {
            grid_->setCurrentIndex(index);
            current_ = host_.materialCatalog()->material(toCore(keep));
        }
    }
    refreshing_ = false;
    showDetails();
}

// Shows or ends the progress of a rescan in the top row. Core reports no steps for a rescan, so the line names
// the work and shows a moving bar and the time it has run.
void MaterialsPanel::showRescan(bool running)
{
    if (running && rescanLine_->isHidden()) {
        rescanLine_->start();
        rescanLine_->setStep(tr("Reading the library folder"));
    } else if (!running && !rescanLine_->isHidden()) {
        rescanLine_->finish();
    }
    rescanLine_->setVisible(running);
}

// Empties the search box and sets both filters back to everything, then fills the grid again.
void MaterialsPanel::clearFilters()
{
    searchTimer_->stop();
    search_->blockSignals(true);
    search_->clear();
    search_->blockSignals(false);
    group_->setCurrentIndex(0);
    classFilter_->setCurrentIndex(0);
    fillGrid();
}

// Selects a material by id. Returns false when it is not in the grid.
bool MaterialsPanel::selectMaterial(const QString& id)
{
    for (int row = 0; row < model_->rowCount(); ++row) {
        const QModelIndex index = model_->index(row, 0);
        if (index.data(kIdRole).toString() != id)
            continue;
        refreshing_ = true;
        grid_->setCurrentIndex(index);
        grid_->scrollTo(index);
        refreshing_ = false;
        current_ = host_.materialCatalog() ? host_.materialCatalog()->material(toCore(id)) : std::nullopt;
        showDetails();
        return true;
    }
    return false;
}

// The id of the selected material, empty when none is.
QString MaterialsPanel::selectedId() const
{
    return current_ ? fromCore(current_->id) : QString();
}

// Redraws the split when the grid is resized or shown, so only whole rows of tiles are visible.
bool MaterialsPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == grid_ && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        QTimer::singleShot(0, this, [this]() { snapSplit(); });
    return QWidget::eventFilter(watched, event);
}

// Moves the split so the grid ends on a whole row of tiles, when the details sit under the grid. The spare
// pixels go to the details.
void MaterialsPanel::snapSplit()
{
    if (splitter_->orientation() == Qt::Horizontal || !detailsScroll_->isVisible() || model_->rowCount() == 0)
        return;
    const QRect first = grid_->visualRect(model_->index(0, 0));
    int pitch = 0;
    for (int i = 1; i < model_->rowCount(); ++i) {
        const QRect r = grid_->visualRect(model_->index(i, 0));
        if (r.top() > first.top()) {
            pitch = r.top() - first.top();
            break;
        }
    }
    if (pitch <= 0)
        pitch = first.height() + Theme::instance().unit();
    const int height = grid_->viewport()->height();
    const int rows = std::max(1, height / pitch);
    const int spare = height - rows * pitch;
    QList<int> sizes = splitter_->sizes();
    if (spare <= 0 || sizes.size() < 2 || sizes[0] - spare < grid_->minimumHeight())
        return;
    sizes[0] -= spare;
    sizes[1] += spare;
    splitter_->setSizes(sizes);
}

// Fills the details from the selected material, or hides them.
void MaterialsPanel::showDetails()
{
    if (!current_ || !host_.materialCatalog()) {
        detailsScroll_->hide();
        return;
    }
    const Theme& t = Theme::instance();
    const bool was = refreshing_;
    refreshing_ = true;
    const plynth::MaterialRecord& record = *current_;
    detailsScroll_->show();

    MaterialPreview::showThumbnail(thumb_, record, t.thumbnailLarge(), devicePixelRatioF());
    name_->setText(fromCore(record.name));
    idLabel_->setText(fromCore(record.id));
    idLabel_->setToolTip(plainToolTip(tr("The id of the material, used by the command line and the plan: %1").arg(fromCore(record.id))));
    tileWidth_->setValue(record.tileSize.width);
    tileHeight_->setValue(record.tileSize.height);

    const plynth::MaterialInfoRead info = host_.materialCatalog()->info(record.id);
    shownOffset_ = info.status.ok() && info.info.uvOffset ? *info.info.uvOffset : std::array<double, 2>{0.0, 0.0};
    shownRotation_ = info.status.ok() && info.info.uvRotation ? *info.info.uvRotation : 0.0;
    offsetU_->setValue(shownOffset_[0]);
    offsetV_->setValue(shownOffset_[1]);
    rotation_->setValue(shownRotation_);
    if (info.status.ok()) {
        textureLabel_->setText(QStringLiteral("%1 x %2 px").arg(info.info.textureSize.width).arg(info.info.textureSize.height));
        textureLabel_->show();
    } else {
        textureLabel_->hide();
    }

    while (QLayoutItem* item = mapsGrid_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (info.status.ok()) {
        int row = 0;
        for (const plynth::MapChannel channel : plynth::allMapChannels()) {
            auto* name = quietLabel(channelText(channel), TextRole::Small, mapsBox_);
            auto* how = new ElideLabel(mapsBox_);
            how->setText(originText(plynth::materialMap(info.info.maps, channel)));
            how->setToolTip(plainToolTip(how->text()));
            t.setText(how, TextRole::Mono);
            mapsGrid_->addWidget(name, row, 0, Qt::AlignTop);
            mapsGrid_->addWidget(how, row, 1, Qt::AlignTop);
            ++row;
        }
    }
    mapsSection_->setVisible(info.status.ok());

    sourceLabel_->setText(fromCore(record.sourceKind) +
                          (record.sourceReference.empty() ? QString() : QStringLiteral(": ") + fromCore(record.sourceReference)));
    sourceLabel_->setToolTip(plainToolTip(tr("Where the material came from: %1").arg(sourceLabel_->text())));

    license_->clear();
    for (const plynth::LicenseEntry& entry : host_.materialCatalog()->licenses())
        license_->addItem(fromCore(entry.name), fromCore(entry.id));
    license_->setCurrentIndex(std::max(0, license_->findData(fromCore(record.license))));
    class_->setCurrentIndex(std::max(0, class_->findData(fromCore(std::string(plynth::materialClassName(record.materialClass))))));
    shownAuthor_ = info.status.ok() ? fromCore(info.info.author) : QString();
    author_->setText(shownAuthor_);

    groups_->clear();
    for (const plynth::MaterialGroupEntry& entry : host_.materialCatalog()->groups()) {
        auto* item = new QListWidgetItem(fromCore(entry.name), groups_);
        item->setData(kIdRole, fromCore(entry.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool on = std::find(record.groups.begin(), record.groups.end(), entry.id) != record.groups.end();
        item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    if (groups_->count() > 8 && groups_->sizeHintForRow(0) > 0)
        groups_->setFixedHeight(static_cast<int>(groups_->sizeHintForRow(0) * 8.5) + 4);
    QStringList tags;
    for (const std::string& tag : record.tags)
        tags << fromCore(tag);
    tags_->setText(tags.join(QStringLiteral(", ")));

    QStringList problems;
    if (record.state == plynth::MaterialState::NeedsRefresh && record.problem.empty())
        problems << tr("Needs a refresh. Use Retry render.");
    if (!record.problem.empty())
        problems << fromCore(record.problem);
    if (!record.thumbnailError.empty())
        problems << fromCore(record.thumbnailError);
    if (info.status.ok())
        for (const plynth::BlenderWarning& warning : info.info.warnings)
            problems << fromCore(warning.message);
    problems_->setText(breakable(problems.join(QLatin1Char('\n'))));
    problems_->setVisible(!problems.isEmpty());

    const bool busy = busy_.contains(fromCore(record.id));
    retry_->setEnabled(renderEnabled_ && !busy);
    retry_->setToolTip(!renderEnabled_ ? tr("A render needs a library and Blender")
                       : busy          ? tr("This material is already being cleaned and rendered")
                                       : tr("Clean the maps again and render a new thumbnail"));
    refreshing_ = was;
    fitDetails();
}

// Widens the details to fit what they show now, at once and again once the new rows are laid out.
void MaterialsPanel::fitDetails()
{
    const Theme& t = Theme::instance();
    fitPaneWidth(detailsScroll_, t.detailsMinWidth(), t.detailsMaxWidth());
    QTimer::singleShot(0, this, [this]() {
        const Theme& theme = Theme::instance();
        fitPaneWidth(detailsScroll_, theme.detailsMinWidth(), theme.detailsMaxWidth());
    });
}

// Remembers which materials are being rendered, so Retry waits for them.
void MaterialsPanel::setBusyMaterials(const QStringList& ids)
{
    busy_ = ids;
    if (current_)
        showDetails();
}

// Turns Retry on or off.
void MaterialsPanel::setRenderEnabled(bool enabled)
{
    renderEnabled_ = enabled;
    if (current_)
        showDetails();
}

// Saves an edit of the selected material and shows the result. A refusal goes to the status bar.
void MaterialsPanel::applyEdit(const plynth::MaterialEdit& edit)
{
    if (!current_ || !host_.materialCatalog())
        return;
    const plynth::Status status = host_.materialCatalog()->editMaterial(current_->id, edit);
    if (!status.ok())
        emit message(fromCore(status.message));
    QTimer::singleShot(0, this, [this]() { host_.materialsEdited(); });
}

// Asks, then deletes the selected material with its folder. A plan that names it keeps the name and shows it as
// missing.
void MaterialsPanel::removeSelected()
{
    if (!current_ || !host_.materialCatalog())
        return;
    if (!confirmDelete(this, tr("Remove material"),
                       tr("Remove %1 and its folder from the library? This cannot be undone. Plans that use it keep its "
                          "name and show it as missing.")
                           .arg(fromCore(current_->name)),
                       tr("Remove"), tr("Delete the material and its folder"), tr("Keep the material")))
        return;
    const plynth::Status status = host_.materialCatalog()->removeMaterial(current_->id);
    if (!status.ok())
        emit message(fromCore(status.message));
    current_.reset();
    host_.materialsEdited();
}

}
