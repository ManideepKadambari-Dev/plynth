#include "AssetsPanel.h"

#include "catalog/CatalogLook.h"
#include "catalog/LibraryHost.h"
#include "furniture/AssetPreview.h"
#include "optimize/LighterCompare.h"
#include "optimize/LighterDetail.h"
#include "preview/AssetStage.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/PaneFit.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "theme/WheelGuard.h"
#include "widgets/DialogFrame.h"
#include "widgets/EmptyState.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"
#include "widgets/SideCube.h"

#include <plynth/core/RoomTypes.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/AssetJobs.h>
#include <plynth/core/catalog/AssetMount.h>
#include <plynth/core/ProjectFiles.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <system_error>

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QLocale>
#include <QMimeData>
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
constexpr int kSizeRole = Qt::UserRole + 5;
constexpr int kMarkRole = Qt::UserRole + 6;
constexpr int kMarkColorRole = Qt::UserRole + 7;
constexpr int kSearchDelayMs = 200;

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

// The MIME type of a dragged asset tile. It holds the asset id as plain bytes.
const QString kAssetMime = QStringLiteral("application/x-plynth-asset");

// A model that hands the asset id to a drag, so the plan and the wall view can place it.
class AssetModel : public QStandardItemModel {
public:
    using QStandardItemModel::QStandardItemModel;

    // The one type a tile drag carries.
    QStringList mimeTypes() const override { return {kAssetMime}; }

    // Packs the id of the first dragged tile.
    QMimeData* mimeData(const QModelIndexList& indexes) const override
    {
        if (indexes.isEmpty())
            return nullptr;
        auto* data = new QMimeData();
        data->setData(kAssetMime, indexes.first().data(kIdRole).toString().toUtf8());
        return data;
    }
};

// Loads an image file scaled to fit a square, keeping its shape. Null when the file cannot be read.
QPixmap loadScaled(const QString& file, int side, qreal ratio)
{
    QImageReader reader(file);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    const int pixels = qRound(side * ratio);
    if (original.isValid())
        reader.setScaledSize(original.scaled(pixels, pixels, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (image.isNull())
        return QPixmap();
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}

// Draws one grid tile: the thumbnail or the reason there is none, then the name and the size.
class TileDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    // The cell size: the picture square with room round it, plus the name and the size line.
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override
    {
        const Theme& t = Theme::instance();
        return QSize(t.thumbnailTile() + 2 * t.gapTight(),
                     t.thumbnailTile() + 3 * t.gapTight() + t.textStyle(TextRole::Label).lineHeight +
                         t.textStyle(TextRole::Mono).lineHeight);
    }

    // Paints the tile: a soft fill under the pointer, the selection fill and the amber outline on the chosen
    // one, the picture or the reason there is none, then the name and the size.
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const Theme& t = Theme::instance();
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        const int tile = t.thumbnailTile();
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
            p->setFont(t.font(TextRole::Label));
            p->drawText(image, Qt::AlignCenter | Qt::TextWordWrap, state);
        }
        // The triangle count of a heavy asset, or of the lighter copy in use, on a small pill in the corner.
        const QString mark = index.data(kMarkRole).toString();
        if (!mark.isEmpty()) {
            p->setFont(t.font(TextRole::Small));
            const QFontMetrics metrics = p->fontMetrics();
            const int height = t.textStyle(TextRole::Small).lineHeight;
            const int width = std::min(tile - 2 * t.unit(), metrics.horizontalAdvance(mark) + 2 * t.gapTight());
            const QRect pill(image.right() + 1 - t.unit() - width, image.top() + t.unit(), width, height);
            p->setPen(Qt::NoPen);
            p->setBrush(t.overlay());
            p->drawRoundedRect(pill, t.radiusControl(), t.radiusControl());
            p->setPen(index.data(kMarkColorRole).value<QColor>());
            p->drawText(pill, Qt::AlignCenter, metrics.elidedText(mark, Qt::ElideRight, width - t.gapTight()));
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
                    p->fontMetrics().elidedText(index.data(kSizeRole).toString(), Qt::ElideRight, tile));
        p->restore();
    }
};

}

// Builds the controls, the grid and the details.
AssetsPanel::AssetsPanel(LibraryHost& host, QWidget* parent) : QWidget(parent), host_(host)
{
    const Theme& t = Theme::instance();
    setAcceptDrops(true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(t.sectionGap(), t.gapWide(), t.sectionGap(), t.gapWide());
    column->setSpacing(t.gap());
    buildControls(column);

    pages_ = new QStackedWidget(this);
    empty_ = new EmptyState("folder", LibraryHost::noLibraryTitle(), pages_);
    QPushButton* setup = empty_->setAction(tr("Open Settings"), Role::Primary);
    setup->setToolTip(tr("Open Settings to choose or create the library folder"));
    connect(setup, &QPushButton::clicked, &host_, &LibraryHost::requestChooseLibrary);
    pages_->addWidget(empty_);

    // The grid takes the width of the window and grows with it; the details of the selected asset sit on its right.
    splitter_ = new QSplitter(Qt::Horizontal, pages_);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(t.unit());
    top_ = new QWidget(splitter_);
    topLayout_ = new QVBoxLayout(top_);
    topLayout_->setContentsMargins(0, 0, 0, 0);
    topLayout_->setSpacing(t.gapTight());

    model_ = new AssetModel(this);
    gridPages_ = new QStackedWidget(top_);
    grid_ = new QListView(gridPages_);
    grid_->setModel(model_);
    grid_->setViewMode(QListView::IconMode);
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setUniformItemSizes(true);
    grid_->setWrapping(true);
    grid_->setSpacing(t.unit());
    grid_->setSelectionMode(QAbstractItemView::SingleSelection);
    grid_->setDragEnabled(true);
    grid_->setDragDropMode(QAbstractItemView::DragOnly);
    grid_->setDefaultDropAction(Qt::CopyAction);
    grid_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    grid_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    grid_->setMouseTracking(true);
    grid_->viewport()->setAttribute(Qt::WA_Hover, true);
    grid_->setItemDelegate(new TileDelegate(grid_));
    grid_->setToolTip(tr("The assets in the library. Click one to see and edit its details"));
    grid_->setMinimumHeight(t.thumbnailTile() + t.unit() * 14);
    gridPages_->addWidget(grid_);
    gridEmpty_ = new EmptyState("assets", tr("No assets yet. Import a model, or drop model files on this window."), gridPages_);
    gridEmptyAction_ = gridEmpty_->setAction(tr("Import"), Role::Secondary);
    connect(gridEmptyAction_, &QPushButton::clicked, this, [this]() {
        if (gridEmptyFiltered_)
            clearFilters();
        else
            emit importRequested();
    });
    gridPages_->addWidget(gridEmpty_);
    topLayout_->addWidget(gridPages_, 1);
    splitter_->addWidget(top_);

    buildDetails();
    splitter_->addWidget(detailsScroll_);
    fitPaneWidth(detailsScroll_, t.detailsMinWidth(), t.detailsMaxWidth());
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 0);
    detailsScroll_->hide();
    pages_->addWidget(splitter_);
    column->addWidget(pages_, 1);

    connect(grid_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this]() {
        if (refreshing_)
            return;
        const QModelIndex index = grid_->currentIndex();
        current_.reset();
        if (index.isValid() && host_.catalog())
            current_ = host_.catalog()->asset(toCore(index.data(kIdRole).toString()));
        showDetails();
    });
    connect(&host_, &LibraryHost::assetsChanged, this, &AssetsPanel::refresh);
    connect(&host_, &LibraryHost::libraryChanged, this, [this]() {
        // The window works on an asset of the library that was open before.
        if (lighter_ && !lighter_->isHidden())
            lighter_->closeNow();
        refresh();
    });
    connect(&host_, &LibraryHost::rescanRunning, this, [this](bool materials, bool running) {
        if (materials == false)
            showRescan(running);
    });
    connect(&host_, &LibraryHost::roomTypesChanged, this, &AssetsPanel::refresh);
    refresh();
}

// Builds the top of the window: the title with the count, Rescan and Import, then the search box and the two
// filters on one row.
void AssetsPanel::buildControls(QVBoxLayout* column)
{
    const Theme& t = Theme::instance();
    controls_ = new QWidget(this);
    auto* box = new QVBoxLayout(controls_);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(t.gap());

    auto* head = new QHBoxLayout();
    head->setSpacing(t.gap());
    head->addWidget(textLabel(tr("Assets"), TextRole::Title, controls_));
    countLabel_ = textLabel(QString(), TextRole::Small, controls_);
    countLabel_->setToolTip(tr("How many assets match the search and the filters"));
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
    rescan_->setToolTip(tr("Read the library folder again and update the index"));
    connect(rescan_, &QPushButton::clicked, this, &AssetsPanel::rescanRequested);
    import_ = new QPushButton(tr("Import"), controls_);
    Theme::setRole(import_, Role::Primary);
    import_->setToolTip(tr("Import arrives with the import queue"));
    import_->setEnabled(false);
    connect(import_, &QPushButton::clicked, this, &AssetsPanel::importRequested);
    head->addWidget(rescan_);
    head->addWidget(import_);
    box->addLayout(head);

    auto* filters = new QHBoxLayout();
    filters->setSpacing(t.gapTight());
    search_ = new QLineEdit(controls_);
    search_->setPlaceholderText(tr("Search assets"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icon("search"), QLineEdit::LeadingPosition);
    search_->setToolTip(tr("Type part of a name, tag or category. The grid filters as you type"));
    filters->addWidget(search_, 2);
    searchTimer_ = new QTimer(this);
    searchTimer_->setSingleShot(true);
    searchTimer_->setInterval(kSearchDelayMs);
    connect(search_, &QLineEdit::textChanged, searchTimer_, qOverload<>(&QTimer::start));
    connect(searchTimer_, &QTimer::timeout, this, &AssetsPanel::fillGrid);

    room_ = new QComboBox(controls_);
    room_->setStyle(t.controlStyle());
    room_->setToolTip(tr("Show only the assets that belong in this kind of room"));
    category_ = new QComboBox(controls_);
    category_->setStyle(t.controlStyle());
    category_->setToolTip(tr("Show only one category, or the assets that have no category yet"));
    room_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    category_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    filters->addWidget(room_, 1);
    filters->addWidget(category_, 1);
    box->addLayout(filters);
    connect(room_, &QComboBox::activated, this, [this]() {
        fillCategoryFilter();
        fillGrid();
    });
    connect(category_, &QComboBox::activated, this, &AssetsPanel::fillGrid);
    column->addWidget(controls_);
}

// Builds the details area for the selected asset: the picture, the name, the facts in mono, then the fields on
// one label grid, the categories, the materials and the buttons in their fixed places.
void AssetsPanel::buildDetails()
{
    const Theme& t = Theme::instance();
    detailsScroll_ = new QScrollArea(splitter_);
    detailsScroll_->setWidgetResizable(true);
    plainPane(detailsScroll_);
    auto* body = new QWidget();
    auto* box = new QVBoxLayout(body);
    box->setContentsMargins(t.gapWide(), 0, t.gapWide(), 0);
    box->setSpacing(t.gapTight());

    stage_ = new AssetStage(true, t.thumbnailLarge(), body);
    stage_->setToolTip(tr("The asset in 3D. Drag to orbit, wheel to zoom. Until it is drawn, the thumbnail from Blender shows"));
    thumb_ = stage_->thumbnail();
    box->addWidget(stage_, 0, Qt::AlignHCenter);

    name_ = new QLineEdit(body);
    name_->setFont(t.font(TextRole::Heading));
    name_->setToolTip(tr("The name of the asset. Press Enter to save a new name"));
    box->addWidget(name_);
    connect(name_, &QLineEdit::editingFinished, this, [this]() {
        if (refreshing_ || !current_ || name_->text().trimmed() == fromCore(current_->name))
            return;
        plynth::AssetEdit edit;
        edit.name = toCore(name_->text().trimmed());
        applyEdit(edit);
    });

    // Ids and file names have no spaces to wrap at, so they are cut in the middle and shown whole in the tooltip.
    auto addMono = [&](const QString& tip, bool elide) {
        QLabel* label = elide ? static_cast<QLabel*>(quietElided(TextRole::Mono, body))
                              : quietLabel(QString(), TextRole::Mono, body);
        label->setToolTip(tip);
        label->setWordWrap(!elide);
        label->setTextInteractionFlags(Qt::NoTextInteraction);
        box->addWidget(label);
        return label;
    };
    idLabel_ = addMono(tr("The id of the asset, used by the command line"), true);
    sizeLabel_ = addMono(tr("Width, depth and height in metres"), false);
    trianglesLabel_ = addMono(tr("How many triangles the model has"), false);
    sourceLabel_ = addMono(tr("Where the asset came from"), true);

    problems_ = new QLabel(body);
    problems_->setTextFormat(Qt::PlainText);
    problems_->setWordWrap(true);
    t.setText(problems_, TextRole::Small);
    Theme::setTone(problems_, Tone::Warning);
    problems_->setToolTip(tr("Warnings from the import and the last render"));
    box->addWidget(problems_);

    sourceNotes_ = new QLabel(body);
    sourceNotes_->setTextFormat(Qt::PlainText);
    sourceNotes_->setWordWrap(true);
    sourceNotes_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    t.setText(sourceNotes_, TextRole::Small);
    sourceNotes_->setToolTip(tr("What the model's own files say about its title, author and license, word for word. "
                                "The license report of an export prints it"));
    box->addWidget(sourceNotes_);
    box->addSpacing(t.gapTight());

    auto* fields = new InspectorSection(tr("Details"), body);
    license_ = new QComboBox(body);
    license_->setStyle(t.controlStyle());
    license_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    license_->setToolTip(tr("The license the asset came with"));
    fields->addRow(tr("License"), license_);
    connect(license_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_ || !current_)
            return;
        plynth::AssetEdit edit;
        edit.license = toCore(license_->itemData(index).toString());
        applyEdit(edit);
    });

    author_ = new QLineEdit(body);
    author_->setMaxLength(static_cast<int>(plynth::kMaxAuthorLength));
    author_->setPlaceholderText(tr("Unknown"));
    author_->setToolTip(tr("Who made the asset, shown in the license report. Press Enter to save"));
    fields->addRow(tr("Author"), author_);
    connect(author_, &QLineEdit::editingFinished, this, [this]() {
        if (refreshing_ || !current_ || author_->text().trimmed() == shownAuthor_)
            return;
        plynth::AssetEdit edit;
        edit.author = toCore(author_->text().trimmed());
        applyEdit(edit);
    });

    tags_ = new QLineEdit(body);
    tags_->setPlaceholderText(tr("Separated by commas"));
    tags_->setToolTip(tr("Words that help find the asset, separated by commas. Lower case letters, digits, _ and -. "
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
        plynth::AssetEdit edit;
        edit.tags = tags;
        applyEdit(edit);
    });
    box->addWidget(fields);
    box->addSpacing(t.gapTight());

    lightSection_ = new InspectorSection(tr("Light"), body);
    lightSection_->setToolTip(tr("A real light the asset carries, at its bulb. Every item of the asset gets it, and the "
                                 "bulb materials glow with it"));
    const auto spin = [&](double min, double max, double step, const QString& tip) {
        auto* box = new QDoubleSpinBox(body);
        box->setStyle(t.controlStyle());
        box->setRange(min, max);
        box->setSingleStep(step);
        box->setDecimals(3);
        box->setToolTip(tip);
        box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        connect(box, &QDoubleSpinBox::editingFinished, this, [this]() { saveLight(); });
        return box;
    };
    lightOn_ = new QCheckBox(tr("Carries a light"), body);
    lightOn_->setToolTip(tr("Switch on to give every item of this asset a light"));
    lightSection_->addWide(lightOn_);
    connect(lightOn_, &QCheckBox::toggled, this, [this]() { saveLight(); });
    lightPick_ = new QComboBox(body);
    lightPick_->setStyle(t.controlStyle());
    lightPick_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    lightPick_->setToolTip(tr("The asset carries several lights; pick the one to show and change"));
    lightSection_->addRow(tr("Light"), lightPick_);
    connect(lightPick_, &QComboBox::activated, this, [this](int index) {
        shownLight_ = index;
        showDetails();
    });
    lightType_ = new QComboBox(body);
    lightType_->setStyle(t.controlStyle());
    lightType_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    lightType_->setToolTip(tr("Point shines all round, spot in a cone, rect from a panel"));
    for (const std::string_view type : plynth::kAssetLightTypes)
        lightType_->addItem(fromCore(std::string(type)), fromCore(std::string(type)));
    lightSection_->addRow(tr("Type"), lightType_);
    connect(lightType_, &QComboBox::activated, this, [this]() { saveLight(); });
    lightColour_ = new QPushButton(body);
    lightColour_->setToolTip(tr("The colour of the light and of the glowing bulb"));
    lightSection_->addRow(tr("Colour"), lightColour_);
    connect(lightColour_, &QPushButton::clicked, this, [this]() {
        const QColor start = QColor::fromRgbF(shownColour_[0], shownColour_[1], shownColour_[2]);
        const QColor picked = QColorDialog::getColor(start, this, tr("Light colour"));
        if (!picked.isValid())
            return;
        shownColour_ = {picked.redF(), picked.greenF(), picked.blueF()};
        saveLight();
    });
    lightPower_ = spin(0.0, 100000.0, 1.0, tr("Power in LED watts, the same as light strips and fixtures"));
    lightSection_->addRow(tr("Power (LED W)"), lightPower_);
    lightAngle_ = spin(1.0, 180.0, 5.0, tr("Spot: the full cone in degrees"));
    lightSection_->addRow(tr("Angle"), lightAngle_);
    lightWidth_ = spin(0.01, 100.0, 0.05, tr("Rect: width in metres"));
    lightSection_->addRow(tr("Rect width"), lightWidth_);
    lightHeight_ = spin(0.01, 100.0, 0.05, tr("Rect: height in metres"));
    lightSection_->addRow(tr("Rect height"), lightHeight_);
    lightRadius_ = spin(0.0, 10.0, 0.01, tr("Point and spot: the bulb's radius in metres, for soft shadows; 0 is a point"));
    lightSection_->addRow(tr("Bulb radius"), lightRadius_);
    const char* axes[3] = {"Bulb x", "Bulb y", "Bulb z"};
    for (int i = 0; i < 3; ++i) {
        lightOffset_[i] = spin(-100.0, 100.0, 0.01,
                               tr("Where the bulb is from the asset's pivot (bottom centre), in metres in the asset's own "
                                  "frame: x right, y back, z up"));
        lightSection_->addRow(tr(axes[i]), lightOffset_[i]);
    }
    lightBulbs_ = new QListWidget(body);
    lightBulbs_->setStyle(t.controlStyle());
    lightBulbs_->setFixedHeight(t.unit() * 24);
    lightBulbs_->setToolTip(tr("Tick the materials of the asset that glow with the light: the bulb, tube or diffuser"));
    lightSection_->addWide(lightBulbs_);
    connect(lightBulbs_, &QListWidget::itemChanged, this, [this]() { saveLight(); });
    lightAtBulbs_ = new QPushButton(tr("Light at bulbs"), body);
    lightAtBulbs_->setToolTip(tr("Put a light inside each piece of the ticked materials, shaped like it: a bulb, a tube or "
                                 "a panel"));
    lightSection_->addWide(lightAtBulbs_);
    connect(lightAtBulbs_, &QPushButton::clicked, this, [this]() { placeAtBulbs(); });
    box->addWidget(lightSection_);
    box->addSpacing(t.gapTight());

    categoriesSection_ = new InspectorSection(tr("Categories"), body);
    categories_ = new QListWidget(body);
    categories_->setStyle(t.controlStyle());
    categories_->setFixedHeight(t.unit() * 40);
    categories_->setToolTip(tr("Tick every category the asset belongs to"));
    categoriesSection_->addWide(categories_);
    box->addWidget(categoriesSection_);
    connect(categories_, &QListWidget::itemChanged, this, [this]() {
        if (refreshing_ || !current_)
            return;
        std::vector<std::string> ids;
        for (int i = 0; i < categories_->count(); ++i)
            if (categories_->item(i)->checkState() == Qt::Checked)
                ids.push_back(toCore(categories_->item(i)->data(kIdRole).toString()));
        plynth::AssetEdit edit;
        edit.categories = ids;
        applyEdit(edit);
    });
    box->addSpacing(t.gapTight());

    materialsSection_ = new InspectorSection(tr("Materials"), body);
    materialsSection_->setToolTip(tr("The materials inside the asset. Each can be added to the materials catalog"));
    materialsBox_ = new QWidget(body);
    materialsColumn_ = new QVBoxLayout(materialsBox_);
    materialsColumn_->setContentsMargins(0, 0, 0, 0);
    materialsColumn_->setSpacing(t.unit());
    materialsSection_->addWide(materialsBox_);
    box->addWidget(materialsSection_);

    // Remove sits bottom left; the folder and the comparison are quiet buttons and the two jobs sit at the right.
    auto* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, t.gapTight(), 0, 0);
    buttons->setSpacing(t.gapTight());
    retry_ = new QPushButton(tr("Retry render"), body);
    Theme::setRole(retry_, Role::Secondary);
    retry_->setToolTip(tr("Measure the asset again and render a new thumbnail"));
    retry_->setEnabled(false);
    connect(retry_, &QPushButton::clicked, this, [this]() {
        if (current_)
            emit retryRequested(fromCore(current_->id));
    });
    turnUpright_ = new QPushButton(tr("Front and top"), body);
    Theme::setRole(turnUpright_, Role::Secondary);
    turnUpright_->setToolTip(tr("Set which side of the model is its front and its top, clean it again and render a new thumbnail"));
    turnUpright_->setEnabled(false);
    connect(turnUpright_, &QPushButton::clicked, this, &AssetsPanel::askTurnUpright);
    openFolder_ = new QPushButton(tr("Open folder"), body);
    Theme::setRole(openFolder_, Role::Ghost);
    openFolder_->setToolTip(tr("Open the folder of the asset in Explorer"));
    connect(openFolder_, &QPushButton::clicked, this, [this]() {
        if (current_)
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(current_->folder.wstring())));
    });
    compare_ = new QPushButton(tr("Compare"), body);
    Theme::setRole(compare_, Role::Ghost);
    compare_->setToolTip(tr("Show the original look next to the imported one"));
    compare_->setVisible(false);
    connect(compare_, &QPushButton::clicked, this, [this]() {
        if (current_)
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(
                (current_->folder / plynth::pathFromUtf8(plynth::kComparePictureName)).wstring())));
    });
    remove_ = new QPushButton(tr("Remove"), body);
    Theme::setRole(remove_, Role::Danger);
    remove_->setToolTip(tr("Delete the asset and its folder from the library. This cannot be undone"));
    connect(remove_, &QPushButton::clicked, this, &AssetsPanel::removeSelected);
    buttons->addWidget(openFolder_);
    buttons->addWidget(compare_);
    buttons->addStretch(1);
    buttons->addWidget(turnUpright_);
    buttons->addWidget(retry_);
    box->addLayout(buttons);
    auto* last = new QHBoxLayout();
    last->setContentsMargins(0, 0, 0, t.gapWide());
    optimize_ = new QPushButton(tr("Optimize"), body);
    Theme::setRole(optimize_, Role::Secondary);
    connect(optimize_, &QPushButton::clicked, this, &AssetsPanel::showLighter);
    last->addWidget(remove_);
    last->addStretch(1);
    last->addWidget(optimize_);
    box->addLayout(last);
    box->addStretch(1);
    detailsScroll_->setWidget(body);
}

// Reads the catalog again and rebuilds the filters, the grid and the details.
void AssetsPanel::refresh()
{
    const QString keep = current_ ? fromCore(current_->id) : QString();
    tileCache_.clear();
    lighterCache_.clear();
    const bool open = host_.hasLibrary();
    controls_->setVisible(open);
    if (!open) {
        refreshing_ = true;
        empty_->setLine(host_.libraryMessage());
        pages_->setCurrentIndex(0);
        model_->clear();
        current_.reset();
        detailsScroll_->hide();
        refreshing_ = false;
        return;
    }
    pages_->setCurrentIndex(1);
    fillFilters();
    current_.reset();
    if (!keep.isEmpty() && host_.catalog()->asset(toCore(keep)))
        current_ = host_.catalog()->asset(toCore(keep));
    fillGrid();
}

// Fills the room and category filters, keeping what was chosen when it still exists.
void AssetsPanel::fillFilters()
{
    const QVariant roomKeep = room_->currentData();
    room_->clear();
    room_->addItem(tr("All rooms"), QString());
    for (const plynth::RoomType& type : plynth::roomTypes())
        room_->addItem(fromCore(type.name), fromCore(type.id));
    const int roomIndex = room_->findData(roomKeep);
    room_->setCurrentIndex(roomIndex >= 0 ? roomIndex : 0);
    fillCategoryFilter();
}

// Fills the category filter with the categories of the chosen room, or all of them.
void AssetsPanel::fillCategoryFilter()
{
    const QVariant keep = category_->currentData();
    category_->clear();
    category_->addItem(tr("All categories"), QStringLiteral("*"));
    category_->addItem(tr("Uncategorized"), QStringLiteral("-"));
    if (!host_.catalog())
        return;
    const std::string roomId = toCore(room_->currentData().toString());
    const std::vector<plynth::CategoryEntry> list =
        roomId.empty() ? host_.catalog()->categories() : host_.catalog()->categoriesFor(roomId);
    for (const plynth::CategoryEntry& entry : list)
        category_->addItem(fromCore(entry.name), fromCore(entry.id));
    const int index = category_->findData(keep);
    category_->setCurrentIndex(index >= 0 ? index : 0);
}

// The tile picture of an asset, from disk and kept until the next refresh.
QPixmap AssetsPanel::tilePixmap(const plynth::AssetRecord& record)
{
    const QString file = QString::fromStdWString(record.thumbFile.wstring());
    const auto found = tileCache_.constFind(file);
    if (found != tileCache_.constEnd())
        return found.value();
    const QPixmap pixmap = loadScaled(file, Theme::instance().thumbnailTile(), devicePixelRatioF());
    tileCache_.insert(file, pixmap);
    return pixmap;
}

// The big picture of the details.
QPixmap AssetsPanel::largePixmap(const plynth::AssetRecord& record)
{
    return loadScaled(QString::fromStdWString(record.thumbFile.wstring()), Theme::instance().thumbnailLarge(),
                      devicePixelRatioF());
}

// Runs the search with the text and the filters, fills the grid and keeps the selected asset selected.
void AssetsPanel::fillGrid()
{
    if (!host_.catalog())
        return;
    const Theme& t = Theme::instance();
    plynth::AssetQuery query;
    query.text = toCore(search_->text().trimmed());
    const QString roomId = room_->currentData().toString();
    if (!roomId.isEmpty())
        query.roomType = toCore(roomId);
    const QString categoryId = category_->currentData().toString();
    if (categoryId == QStringLiteral("-"))
        query.uncategorizedOnly = true;
    else if (!categoryId.isEmpty() && categoryId != QStringLiteral("*"))
        query.category = toCore(categoryId);

    const QString keep = current_ ? fromCore(current_->id) : QString();
    refreshing_ = true;
    model_->clear();
    const std::vector<plynth::AssetRecord> found = host_.catalog()->search(query);
    for (const plynth::AssetRecord& record : found) {
        auto* item = new QStandardItem(fromCore(record.name));
        item->setData(fromCore(record.id), kIdRole);
        item->setData(AssetPreview::sizeText(record.size), kSizeRole);
        item->setToolTip(plainToolTip(tr("%1. Click to see and edit its details").arg(fromCore(record.name))));
        QString state;
        QColor color = t.muted();
        if (record.state == plynth::AssetState::Broken) {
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
        QString weight;
        if (const plynth::LighterInfo* lighter = lighterOf(record)) {
            const QLocale locale;
            if (lighter->state == plynth::LighterState::Accepted) {
                item->setData(tr("Lighter, %1").arg(fromCore(shortCount(lighter->lighterTriangles))), kMarkRole);
                item->setData(t.success(), kMarkColorRole);
                weight = tr("Uses a lighter copy with %1 of %2 triangles.")
                             .arg(locale.toString(lighter->lighterTriangles), locale.toString(lighter->originalTriangles));
            } else if (lighter->heavy) {
                item->setData(tr("Heavy, %1").arg(fromCore(shortCount(lighter->originalTriangles))), kMarkRole);
                item->setData(t.warning(), kMarkColorRole);
                weight = tr("Heavy: %1 triangles. Optimize in the details makes a lighter copy.")
                             .arg(locale.toString(lighter->originalTriangles));
            }
        }
        item->setData(state, kStateRole);
        item->setData(color, kStateColorRole);
        const bool placeable = record.state != plynth::AssetState::Broken && plynth::isMeasured(record.size);
        if (placeable) {
            item->setFlags(item->flags() | Qt::ItemIsDragEnabled);
            item->setToolTip(plainToolTip(tr("%1. Click to see and edit its details. Drag it onto the plan to place it")
                                              .arg(fromCore(record.name))));
        } else {
            item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
            if (record.state != plynth::AssetState::Broken)
                item->setToolTip(plainToolTip(tr("%1 is not measured yet, so it cannot be placed. Use Retry render in the details")
                                                  .arg(fromCore(record.name))));
        }
        if (!weight.isEmpty())
            item->setToolTip(item->toolTip() + plainToolTip(weight));
        model_->appendRow(item);
    }
    countLabel_->setText(found.size() == 1 ? tr("1 asset") : tr("%1 assets").arg(found.size()));
    // An empty grid says why it is empty and offers the one thing that fills it.
    gridEmptyFiltered_ = !query.text.empty() || !roomId.isEmpty() || categoryId != QStringLiteral("*");
    if (found.empty()) {
        gridEmpty_->setLine(gridEmptyFiltered_ ? tr("No asset matches the search and the filters.")
                                               : tr("No assets yet. Import a model, or drop model files on this window."));
        gridEmptyAction_->setText(gridEmptyFiltered_ ? tr("Clear filters") : tr("Import"));
        gridEmptyAction_->setEnabled(gridEmptyFiltered_ || import_->isEnabled());
        gridEmptyAction_->setToolTip(gridEmptyFiltered_ ? tr("Show every asset again") : import_->toolTip());
    }
    gridPages_->setCurrentWidget(found.empty() ? static_cast<QWidget*>(gridEmpty_) : static_cast<QWidget*>(grid_));
    current_.reset();
    for (int row = 0; row < model_->rowCount() && !keep.isEmpty(); ++row) {
        const QModelIndex index = model_->index(row, 0);
        if (index.data(kIdRole).toString() == keep) {
            grid_->setCurrentIndex(index);
            current_ = host_.catalog()->asset(toCore(keep));
        }
    }
    refreshing_ = false;
    showDetails();
}

// Shows or ends the progress of a rescan in the top row. Core reports no steps for a rescan, so the line names
// the work and shows a moving bar and the time it has run.
void AssetsPanel::showRescan(bool running)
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
void AssetsPanel::clearFilters()
{
    searchTimer_->stop();
    search_->blockSignals(true);
    search_->clear();
    search_->blockSignals(false);
    room_->setCurrentIndex(0);
    fillCategoryFilter();
    category_->setCurrentIndex(0);
    fillGrid();
}

// Selects an asset by id. Returns false when it is not in the grid.
bool AssetsPanel::selectAsset(const QString& id)
{
    for (int row = 0; row < model_->rowCount(); ++row) {
        const QModelIndex index = model_->index(row, 0);
        if (index.data(kIdRole).toString() != id)
            continue;
        refreshing_ = true;
        grid_->setCurrentIndex(index);
        grid_->scrollTo(index);
        refreshing_ = false;
        current_ = host_.catalog() ? host_.catalog()->asset(toCore(id)) : std::nullopt;
        showDetails();
        return true;
    }
    return false;
}

// True when the details hold no model or the model is drawn.
bool AssetsPanel::pictureReady() const
{
    return detailsScroll_ == nullptr || detailsScroll_->isHidden() || stage_->pictureReady();
}

// The id of the selected asset, empty when none is.
QString AssetsPanel::selectedId() const
{
    return current_ ? fromCore(current_->id) : QString();
}

// Fills the details from the selected asset, or hides them.
void AssetsPanel::showDetails()
{
    if (!current_ || !host_.catalog()) {
        stage_->clearModel();
        detailsScroll_->hide();
        return;
    }
    const bool was = refreshing_;
    refreshing_ = true;
    const plynth::AssetRecord& record = *current_;
    detailsScroll_->show();

    const QPixmap pixmap = record.thumbnail == plynth::ThumbnailState::Ok ? largePixmap(record) : QPixmap();
    if (!pixmap.isNull()) {
        showPictureState(thumb_, QString(), Tone::Neutral);
        thumb_->setPixmap(pixmap);
    } else {
        const bool failed = record.state == plynth::AssetState::Broken || record.thumbnail != plynth::ThumbnailState::Missing;
        showPictureState(thumb_,
                         !failed ? tr("Rendering") : record.state == plynth::AssetState::Broken ? tr("Broken") : tr("Render failed"),
                         failed ? Tone::Danger : Tone::Neutral);
    }
    stage_->showModel(record);
    name_->setText(fromCore(record.name));
    idLabel_->setText(fromCore(record.id));
    idLabel_->setToolTip(plainToolTip(tr("The id of the asset, used by the command line: %1").arg(fromCore(record.id))));
    sizeLabel_->setText(AssetPreview::sizeText(record.size));
    const plynth::LighterInfo* lighter = lighterOf(record);
    const bool light = lighter != nullptr && lighter->state == plynth::LighterState::Accepted;
    const bool heavy = lighter != nullptr && lighter->heavy && !light;
    trianglesLabel_->setText(light   ? tr("%1 triangles, lighter copy of %2").arg(lighter->lighterTriangles).arg(lighter->originalTriangles)
                             : heavy ? tr("%1 triangles, heavy").arg(lighter->originalTriangles)
                                     : tr("%1 triangles").arg(record.triangles));
    sourceLabel_->setText(fromCore(record.sourceKind) +
                          (record.sourceReference.empty() ? QString() : QStringLiteral(": ") + fromCore(record.sourceReference)));
    sourceLabel_->setToolTip(plainToolTip(tr("Where the asset came from: %1").arg(sourceLabel_->text())));

    license_->clear();
    for (const plynth::LicenseEntry& entry : host_.catalog()->licenses())
        license_->addItem(fromCore(entry.name), fromCore(entry.id));
    license_->setCurrentIndex(std::max(0, license_->findData(fromCore(record.license))));
    const plynth::AssetInfoRead info = plynth::readAssetInfo(record.folder / plynth::pathFromUtf8(plynth::kAssetInfoFileName), record.id);
    shownAuthor_ = info.status.ok() ? fromCore(info.info.author) : QString();
    author_->setText(shownAuthor_);

    categories_->clear();
    for (const plynth::CategoryEntry& entry : host_.catalog()->categories()) {
        auto* item = new QListWidgetItem(fromCore(entry.name), categories_);
        item->setData(kIdRole, fromCore(entry.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool on = std::find(record.categories.begin(), record.categories.end(), entry.id) != record.categories.end();
        item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    // Ending on half a row tells the user that the list scrolls.
    if (categories_->count() > 9 && categories_->sizeHintForRow(0) > 0)
        categories_->setFixedHeight(static_cast<int>(categories_->sizeHintForRow(0) * 9.5) + 4);
    QStringList tags;
    for (const std::string& tag : record.tags)
        tags << fromCore(tag);
    tags_->setText(tags.join(QStringLiteral(", ")));

    QStringList problems;
    if (!record.problem.empty())
        problems << fromCore(record.problem);
    if (!record.thumbnailError.empty())
        problems << fromCore(record.thumbnailError);
    if (info.status.ok())
        for (const plynth::BlenderWarning& warning : info.info.warnings)
            problems << fromCore(warning.message);
    problems_->setText(breakable(problems.join(QLatin1Char('\n'))));
    problems_->setVisible(!problems.isEmpty());
    QStringList notes;
    if (info.status.ok() && info.info.sourceNotes) {
        const plynth::AssetSourceNotes& said = *info.info.sourceNotes;
        const auto add = [&](const QString& label, const std::string& text) {
            if (!text.empty())
                notes << label + QStringLiteral(": ") + fromCore(text);
        };
        add(tr("Title in the source"), said.title);
        add(tr("Author in the source"), said.author);
        add(tr("License in the source"), said.licenseText);
        add(tr("License address"), said.licenseUrl);
        add(tr("Source address"), said.sourceUrl);
        add(tr("Copyright"), said.copyright);
        add(tr("Read from"), said.file);
    }
    sourceNotes_->setText(breakable(notes.join(QLatin1Char('\n'))));
    sourceNotes_->setVisible(!notes.isEmpty());
    std::error_code compareError;
    compare_->setVisible(std::filesystem::is_regular_file(
        record.folder / plynth::pathFromUtf8(plynth::kComparePictureName), compareError));
    fillMaterials(record, info.status.ok() ? info.info.materials : std::vector<std::string>());
    showLight(info.status.ok() ? &info.info : nullptr);

    const bool busy = busy_.contains(fromCore(record.id));
    turnUpright_->setEnabled(retryEnabled_ && !busy);
    turnUpright_->setToolTip(!retryEnabled_ ? tr("Changing the front and top arrives with the import queue")
                             : busy         ? tr("A render or turn of this asset is already running")
                                            : tr("Set which side of the model is its front and its top, clean it again and render a new thumbnail"));
    const bool broken = record.state == plynth::AssetState::Broken;
    optimize_->setEnabled(!busy && !broken);
    optimize_->setToolTip(broken ? tr("The asset cannot be read, so no lighter copy can be made")
                          : busy ? tr("A render or turn of this asset is already running")
                          : light ? tr("The asset uses its lighter copy. Compare it with the original again, or go back to the original")
                                  : tr("Make a copy with fewer triangles, compare it with the original and choose which one to use. "
                                       "The original always stays"));
    retry_->setEnabled(retryEnabled_ && !busy);
    retry_->setToolTip(!retryEnabled_ ? tr("Retry arrives with the import queue")
                       : busy         ? tr("A render of this asset is already running")
                                      : tr("Measure the asset again and render a new thumbnail"));
    refreshing_ = was;
    fitDetails();
}

// Widens the details to fit what they show now, at once and again once the new rows are laid out.
void AssetsPanel::fitDetails()
{
    const Theme& t = Theme::instance();
    fitPaneWidth(detailsScroll_, t.detailsMinWidth(), t.detailsMaxWidth());
    QTimer::singleShot(0, this, [this]() {
        const Theme& theme = Theme::instance();
        fitPaneWidth(detailsScroll_, theme.detailsMinWidth(), theme.detailsMaxWidth());
    });
}

// Lists the materials inside the asset, each with a button that adds it to the materials catalog.
void AssetsPanel::fillMaterials(const plynth::AssetRecord& record, const std::vector<std::string>& names)
{
    const Theme& t = Theme::instance();
    while (QLayoutItem* item = materialsColumn_->takeAt(0)) {
        if (QWidget* w = item->widget())
            w->deleteLater();
        delete item;
    }
    materialsSection_->setVisible(!names.empty());
    const QString assetId = fromCore(record.id);
    for (const std::string& raw : names) {
        const QString name = fromCore(raw);
        auto* row = new QWidget(materialsBox_);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(t.gapTight());
        auto* label = new ElideLabel(name, row);
        t.setText(label, TextRole::Mono);
        label->setToolTip(plainToolTip(name));
        line->addWidget(label, 1);
        auto* add = new QPushButton(tr("Add to materials catalog"), row);
        Theme::setRole(add, Role::Ghost);
        add->setEnabled(importMaterialsEnabled_);
        add->setToolTip(importMaterialsEnabled_ ? tr("Copy this material into the materials catalog as its own material. The asset keeps its own")
                                                : tr("Set a library folder first"));
        connect(add, &QPushButton::clicked, this, [this, assetId, name]() { emit addMaterialRequested(assetId, name); });
        line->addWidget(add);
        materialsColumn_->addWidget(row);
    }
}

// Turns the Add to materials catalog buttons on or off.
void AssetsPanel::setMaterialImportEnabled(bool enabled)
{
    importMaterialsEnabled_ = enabled;
    if (current_)
        showDetails();
}

// Scrolls the details to the category list and puts the focus on it.
void AssetsPanel::showCategories()
{
    if (!current_)
        return;
    categoriesSection_->setFolded(false);
    detailsScroll_->ensureWidgetVisible(categories_);
    categories_->setFocus();
}

// Puts the import queue between the grid and the details.
void AssetsPanel::setQueueView(QWidget* view)
{
    topLayout_->addWidget(view);
}

// Remembers which assets are being measured, so Retry waits for them.
void AssetsPanel::setBusyAssets(const QStringList& ids)
{
    busy_ = ids;
    if (current_)
        showDetails();
}

// Turns Import and Retry on or off, with the Import tooltip.
void AssetsPanel::setImportEnabled(bool enabled, const QString& tip)
{
    import_->setEnabled(enabled);
    import_->setToolTip(plainToolTip(tip));
    if (!gridEmptyFiltered_) {
        gridEmptyAction_->setEnabled(enabled);
        gridEmptyAction_->setToolTip(plainToolTip(tip));
    }
    retryEnabled_ = enabled;
    if (current_)
        showDetails();
}

// Writes the Light section into the asset: the shown light as the boxes show it, the others as they are, or none when
// "Carries a light" is off.
void AssetsPanel::saveLight()
{
    if (refreshing_ || !current_)
        return;
    plynth::AssetEdit edit;
    if (!lightOn_->isChecked()) {
        edit.clearLight = true;
    } else {
        std::vector<plynth::AssetLight> lights = shownLights_;
        if (lights.empty())
            lights.emplace_back();
        const std::size_t index = static_cast<std::size_t>(std::clamp(shownLight_, 0, static_cast<int>(lights.size()) - 1));
        plynth::AssetLight light = lights[index];
        light.type = toCore(lightType_->currentData().toString());
        light.colour = shownColour_;
        light.facing = shownFacing_;
        light.power = lightPower_->value();
        light.angle = lightAngle_->value();
        light.width = lightWidth_->value();
        light.height = lightHeight_->value();
        light.radius = lightRadius_->value();
        for (int i = 0; i < 3; ++i)
            light.offset[static_cast<std::size_t>(i)] = lightOffset_[i]->value();
        light.bulbSlots.clear();
        for (int i = 0; i < lightBulbs_->count(); ++i)
            if (lightBulbs_->item(i)->checkState() == Qt::Checked)
                light.bulbSlots.push_back(toCore(lightBulbs_->item(i)->text()));
        std::sort(light.bulbSlots.begin(), light.bulbSlots.end());
        lights[index] = light;
        edit.lights = lights;
    }
    applyEdit(edit);
}

// Puts a light at each measured piece of the shown light's ticked materials, shaped by the piece (issue 294), the same as
// plynth assets light --at-bulbs. An asset not measured for its pieces says how to measure it.
void AssetsPanel::placeAtBulbs()
{
    if (!current_ || shownLights_.empty())
        return;
    if (!shownPieces_) {
        emit message(tr("This asset's pieces are not measured yet. Use Retry render to measure it, then try again."));
        return;
    }
    const std::size_t index = static_cast<std::size_t>(std::clamp(shownLight_, 0, static_cast<int>(shownLights_.size()) - 1));
    const plynth::AssetLight& light = shownLights_[index];
    if (plynth::bulbPieces(*shownPieces_, light.bulbSlots).empty()) {
        emit message(tr("Tick the materials of the bulb first; they have no measured piece yet."));
        return;
    }
    std::vector<plynth::AssetLight> lights;
    for (std::size_t i = 0; i < shownLights_.size(); ++i) {
        if (i != index) {
            lights.push_back(shownLights_[i]);
            continue;
        }
        for (const plynth::AssetLight& placed : plynth::lightsAtBulbs(light, *shownPieces_, true))
            lights.push_back(placed);
    }
    plynth::AssetEdit edit;
    edit.lights = lights;
    applyEdit(edit);
}

// Fills the Light section from the light of the shown asset, or shows it switched off with the defaults.
void AssetsPanel::showLight(const plynth::AssetInfo* info)
{
    const bool was = refreshing_;
    refreshing_ = true;
    if (info == nullptr || info->id != shownAsset_)
        shownLight_ = 0;
    shownAsset_ = info != nullptr ? info->id : std::string();
    shownLights_ = info != nullptr ? info->lights : std::vector<plynth::AssetLight>();
    shownPieces_.reset();
    if (info != nullptr)
        shownPieces_ = info->pieces;
    shownLight_ = std::clamp(shownLight_, 0, std::max(0, static_cast<int>(shownLights_.size()) - 1));
    const plynth::AssetLight light = shownLights_.empty() ? plynth::AssetLight{}
                                                          : shownLights_[static_cast<std::size_t>(shownLight_)];
    lightOn_->setChecked(!shownLights_.empty());
    lightPick_->clear();
    for (std::size_t i = 0; i < shownLights_.size(); ++i)
        lightPick_->addItem(tr("Light %1 of %2").arg(static_cast<int>(i) + 1).arg(static_cast<int>(shownLights_.size())));
    lightPick_->setCurrentIndex(shownLights_.empty() ? -1 : shownLight_);
    lightPick_->setEnabled(shownLights_.size() > 1);
    lightRadius_->setValue(light.radius);
    lightType_->setCurrentIndex(std::max(0, lightType_->findData(fromCore(light.type))));
    shownColour_ = light.colour;
    shownFacing_ = light.facing;
    lightColour_->setText(QColor::fromRgbF(light.colour[0], light.colour[1], light.colour[2]).name());
    lightColour_->setStyleSheet(QStringLiteral("border-left: 14px solid %1;")
                                    .arg(QColor::fromRgbF(light.colour[0], light.colour[1], light.colour[2]).name()));
    lightPower_->setValue(light.power);
    lightAngle_->setValue(light.angle);
    lightWidth_->setValue(light.width);
    lightHeight_->setValue(light.height);
    for (int i = 0; i < 3; ++i)
        lightOffset_[i]->setValue(light.offset[static_cast<std::size_t>(i)]);
    lightBulbs_->clear();
    if (info != nullptr) {
        for (const std::string& name : info->materials) {
            auto* item = new QListWidgetItem(fromCore(name), lightBulbs_);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            const bool on = std::find(light.bulbSlots.begin(), light.bulbSlots.end(), name) != light.bulbSlots.end();
            item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
    }
    const bool shown = lightOn_->isChecked();
    for (QWidget* widget : std::initializer_list<QWidget*>{lightType_, lightColour_, lightPower_, lightAngle_, lightWidth_,
                                                           lightHeight_, lightRadius_, lightOffset_[0], lightOffset_[1],
                                                           lightOffset_[2], lightBulbs_, lightAtBulbs_})
        widget->setEnabled(shown);
    refreshing_ = was;
}

// Saves an edit of the selected asset and shows the result. A refusal goes to the status bar.
void AssetsPanel::applyEdit(const plynth::AssetEdit& edit)
{
    if (!current_ || !host_.catalog())
        return;
    const std::string id = current_->id;
    const plynth::Status status = host_.catalog()->editAsset(id, edit);
    if (!status.ok())
        emit message(fromCore(status.message));
    QTimer::singleShot(0, this, [this]() { host_.assetsEdited(); });
}

// What is known about the lighter copy of an asset. Null for one that is neither heavy nor has a copy, so filling the
// grid reads no more files than it must.
const plynth::LighterInfo* AssetsPanel::lighterOf(const plynth::AssetRecord& record)
{
    std::error_code ignored;
    if (record.state == plynth::AssetState::Broken ||
        (record.triangles < plynth::kHeavyAssetTriangles &&
         !std::filesystem::exists(record.folder / plynth::kLighterInfoFileName, ignored)))
        return nullptr;
    const QString id = fromCore(record.id);
    auto found = lighterCache_.find(id);
    if (found == lighterCache_.end())
        found = lighterCache_.insert(id, plynth::lighterInfo(host_.paths().root, record.id));
    return found->status.ok() ? &found.value() : nullptr;
}

LighterCompare* AssetsPanel::lighterWindow() const
{
    return lighter_;
}

// Opens the Lighter copy window beside the Assets window, which stays usable. One is open at a time: a copy that is
// still being made keeps its window, any other window gives way.
LighterCompare* AssetsPanel::showLighter()
{
    if (!current_)
        return nullptr;
    if (lighter_ && !lighter_->isHidden()) {
        const bool same = lighter_->assetId() == fromCore(current_->id);
        if (same || lighter_->making()) {
            if (!same)
                emit message(tr("A lighter copy of another asset is being made. Wait for it or cancel it first."));
            lighter_->raise();
            lighter_->activateWindow();
            return lighter_;
        }
        lighter_->closeNow();
    }
    lighter_ = new LighterCompare(host_.paths(), *current_, this);
    connect(lighter_, &LighterCompare::modelChanged, this, [this](const QString& id, bool lighter) {
        QTimer::singleShot(0, this, [this, id, lighter]() {
            host_.assetsEdited();
            emit assetModelChanged(id, lighter);
        });
    });
    lighter_->show();
    return lighter_;
}

// Asks which side of the model is its front and which is its top, shows both on the model, and sends the quarter
// turns that make it so. Placed items keep their size until the question after the job.
void AssetsPanel::askTurnUpright()
{
    if (!current_)
        return;
    const Theme& t = Theme::instance();
    const plynth::AssetRecord record = *current_;
    DialogFrame dialog(tr("Front and top"),
                       tr("Pick the side of %1 that is its front and the side that is its top, as the model is "
                          "now. Plynth turns the model once so those sides face the way every item faces. Each "
                          "project still sets its own turn, tilt and size per item.")
                           .arg(fromCore(record.name)),
                       this, true);
    dialog.setModal(true);

    auto* row = new QHBoxLayout();
    row->setSpacing(t.gap());
    auto* stage = new AssetStage(true, 220, &dialog);
    stage->thumbnail()->setToolTip(tr("The model as it is stored now. Drag to look around it"));
    const QPixmap pixmap = record.state != plynth::AssetState::Broken && record.thumbnail == plynth::ThumbnailState::Ok
                               ? AssetPreview::loadPixmap(QString::fromStdWString(record.thumbFile.wstring()), 220,
                                                          devicePixelRatioF())
                               : QPixmap();
    if (!pixmap.isNull())
        stage->thumbnail()->setPixmap(pixmap);
    stage->showModel(record);
    stage->setToolTip(tr("The model as it is stored now. Drag to look around it"));
    auto* cube = new SideCube(&dialog);
    cube->setSize(record.size.width, record.size.depth, record.size.height);
    cube->setToolTip(tr("The sides of the model as it is stored now. The side you pick as the front is blue and has an "
                        "arrow, the side you pick as the top is amber"));
    row->addWidget(stage, 0, Qt::AlignTop);
    row->addWidget(cube, 1);
    dialog.content()->addLayout(row);

    auto* sides = new InspectorSection(tr("Sides"), &dialog);
    struct SideName {
        plynth::MountFace face;
        QString text;
    };
    const SideName names[] = {{plynth::MountFace::Front, tr("Front")},   {plynth::MountFace::Back, tr("Back")},
                              {plynth::MountFace::Left, tr("Left")},     {plynth::MountFace::Right, tr("Right")},
                              {plynth::MountFace::Top, tr("Top")},       {plynth::MountFace::Bottom, tr("Bottom")}};
    QComboBox* frontBox = new QComboBox(&dialog);
    QComboBox* topBox = new QComboBox(&dialog);
    for (QComboBox* box : {frontBox, topBox}) {
        box->setStyle(t.controlStyle());
        for (const SideName& name : names)
            box->addItem(name.text, static_cast<int>(name.face));
        WheelGuard::guard(box);
    }
    frontBox->setToolTip(tr("The side of the model, as it is now, that must face forward. At 0 degrees an item's front "
                            "faces down the plan"));
    topBox->setToolTip(tr("The side of the model, as it is now, that must point up. It must be at a right angle to the "
                          "front, so the sides that lie along the front or opposite it are greyed out"));
    frontBox->setCurrentIndex(frontBox->findData(static_cast<int>(plynth::MountFace::Front)));
    topBox->setCurrentIndex(topBox->findData(static_cast<int>(plynth::MountFace::Top)));
    sides->addRow(tr("Front is"), frontBox);
    sides->addRow(tr("Top is"), topBox);
    auto* result = new QLabel(&dialog);
    result->setWordWrap(true);
    result->setFont(t.font(TextRole::Small));
    result->setToolTip(tr("What the turn does to the model"));
    sides->addWide(result);
    dialog.content()->addWidget(sides);
    dialog.content()->addStretch(1);

    QPushButton* go = dialog.setMainAction(tr("Apply"));
    QPushButton* cancel = dialog.setCancel();
    go->setToolTip(tr("Turn the model once, clean it again and render a new thumbnail. Every project that uses it "
                      "shows it this way on its next build"));
    cancel->setToolTip(tr("Close without changing the model"));

    const auto face = [](QComboBox* box) { return static_cast<plynth::MountFace>(box->currentData().toInt()); };
    const auto refresh = [&]() {
        const plynth::MountFace front = face(frontBox);
        // A top beside the front only: grey out the same side and the opposite one.
        auto* model = qobject_cast<QStandardItemModel*>(topBox->model());
        for (int i = 0; i < topBox->count(); ++i) {
            const bool ok = plynth::turnsForFrontAndTop(front, static_cast<plynth::MountFace>(topBox->itemData(i).toInt())).has_value();
            if (model != nullptr && model->item(i) != nullptr)
                model->item(i)->setEnabled(ok);
        }
        if (!plynth::turnsForFrontAndTop(front, face(topBox)).has_value()) {
            for (int i = 0; i < topBox->count(); ++i)
                if (plynth::turnsForFrontAndTop(front, static_cast<plynth::MountFace>(topBox->itemData(i).toInt()))) {
                    QSignalBlocker block(topBox);
                    topBox->setCurrentIndex(i);
                    break;
                }
        }
        const auto turns = plynth::turnsForFrontAndTop(front, face(topBox));
        cube->setSides(front, face(topBox));
        const bool turn = turns && (*turns)[0] + (*turns)[1] + (*turns)[2] != 0;
        go->setEnabled(turn);
        if (!turn) {
            result->setText(tr("The model already faces this way, so nothing needs to change."));
            return;
        }
        const std::array<double, 3> turned = plynth::turnVector({record.size.width, record.size.depth, record.size.height}, *turns);
        result->setText(tr("The model turns %1, %2 and %3 degrees about X, Y and Z. Its new size is %4 x %5 x %6 m.")
                            .arg((*turns)[0]).arg((*turns)[1]).arg((*turns)[2])
                            .arg(std::abs(turned[0]), 0, 'f', 2).arg(std::abs(turned[1]), 0, 'f', 2).arg(std::abs(turned[2]), 0, 'f', 2));
    };
    connect(frontBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(topBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    refresh();
    frontBox->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto turns = plynth::turnsForFrontAndTop(face(frontBox), face(topBox));
    if (!turns)
        return;
    emit turnUprightRequested(fromCore(record.id), (*turns)[0], (*turns)[1], (*turns)[2]);
}

// Asks, then deletes the selected asset with its folder.
void AssetsPanel::removeSelected()
{
    if (!current_ || !host_.catalog())
        return;
    if (stage_->reading() || (lighter_ && lighter_->assetId() == fromCore(current_->id))) {
        emit message(tr("The model of this asset is in use. Close its Lighter copy window, wait a moment and remove it then."));
        return;
    }
    if (!confirmDelete(this, tr("Remove asset"),
                       tr("Remove %1 and its folder from the library? This cannot be undone.").arg(fromCore(current_->name)),
                       tr("Remove"), tr("Delete the asset and its folder"), tr("Keep the asset")))
        return;
    const plynth::Status status = host_.catalog()->removeAsset(current_->id);
    if (!status.ok())
        emit message(fromCore(status.message));
    current_.reset();
    host_.assetsEdited();
}

// Accepts files and folders dragged onto the window.
void AssetsPanel::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls() && host_.hasLibrary() && retryEnabled_)
        event->acceptProposedAction();
    else
        event->ignore();
}

// Hands the dropped files and folders to the window to import.
void AssetsPanel::dropEvent(QDropEvent* event)
{
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls())
        if (url.isLocalFile())
            paths << url.toLocalFile();
    if (paths.isEmpty())
        return;
    event->acceptProposedAction();
    emit filesDropped(paths);
}

}
