#include "MaterialImportScreen.h"

#include "catalog/CatalogLook.h"
#include "catalog/LibraryHost.h"
#include "materials/MaterialImportQueue.h"
#include "panels/ImportQueueView.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "theme/WheelGuard.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/catalog/MaterialClass.h>
#include <plynth/core/catalog/MaterialImporter.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

namespace {

constexpr int kIdRole = Qt::UserRole + 1;

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Turns Qt text into the UTF-8 text core uses.
std::string toCore(const QString& text)
{
    return text.toUtf8().toStdString();
}

// Turns a Qt path into a standard path without losing non English letters.
std::filesystem::path toPath(const QString& text)
{
    return std::filesystem::path(text.toStdWString());
}

// The file dialog's patterns for the pictures a texture set may hold, from core's one list.
QString imageFilterPatterns()
{
    QStringList patterns;
    for (const std::string_view suffix : plynth::textureImageSuffixes())
        patterns << QStringLiteral("*") + QString::fromUtf8(suffix.data(), static_cast<qsizetype>(suffix.size()));
    return patterns.join(QLatin1Char(' '));
}

// The name a channel has on screen.
QString channelTitle(plynth::MapChannel channel)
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

// A tile size spin box in metres.
QDoubleSpinBox* tileSpin(const QString& tip, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(parent);
    spin->setDecimals(3);
    spin->setRange(plynth::kMinTileSize, plynth::kMaxTileSize);
    spin->setSingleStep(0.05);
    spin->setValue(plynth::kDefaultTileSize);
    spin->setSuffix(QObject::tr(" m"));
    spin->setFont(t.font(TextRole::Mono));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    return spin;
}

}

// Builds the screen: the title with its line, the sources and the queue on the left, the fields on the right,
// and Close and Import in the bottom row.
MaterialImportScreen::MaterialImportScreen(LibraryHost& host, MaterialImportQueue& queue, QWidget* parent)
    : QWidget(parent), host_(host), queue_(queue)
{
    const Theme& t = Theme::instance();
    setAcceptDrops(true);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(t.pagePadding(), t.sectionGap(), t.pagePadding(), t.sectionGap());
    column->setSpacing(t.gapWide());

    auto* titles = new QVBoxLayout();
    titles->setSpacing(t.unit());
    titles->addWidget(textLabel(tr("Import materials"), TextRole::Title, this));
    QLabel* about = quietLabel(tr("Add texture folders, zip files, images or a .blend file, set what you know and import. "
                                  "Empty fields are taken from the source."),
                               TextRole::Body, this);
    about->setWordWrap(true);
    titles->addWidget(about);
    column->addLayout(titles);

    auto* body = new QHBoxLayout();
    body->setSpacing(t.pagePadding());
    body->addWidget(buildSources(), 1);
    body->addWidget(buildForm(), 1);
    column->addLayout(body, 1);

    // The main action sits bottom right with Close to its left.
    auto* actions = new QHBoxLayout();
    actions->setSpacing(t.gapTight());
    actions->addStretch(1);
    auto* back = new QPushButton(tr("Close"), this);
    Theme::setRole(back, Role::Secondary);
    back->setToolTip(tr("Close the Import materials window. Imports that are queued go on"));
    connect(back, &QPushButton::clicked, this, &MaterialImportScreen::backRequested);
    actions->addWidget(back);
    import_ = new QPushButton(tr("Import"), this);
    Theme::setRole(import_, Role::Primary);
    import_->setToolTip(tr("Add every line of the list to the import queue"));
    connect(import_, &QPushButton::clicked, this, &MaterialImportScreen::importAll);
    actions->addWidget(import_);
    column->addLayout(actions);
    updateState();
}

// Paints the ground color, like the home screen.
void MaterialImportScreen::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::instance().ground());
}

// The left column: the source list with its buttons, a note, and the queue with the progress of each import.
QWidget* MaterialImportScreen::buildSources()
{
    const Theme& t = Theme::instance();
    auto* page = new QWidget(this);
    auto* box = new QVBoxLayout(page);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(t.gapTight());
    box->addWidget(textLabel(tr("What to import"), TextRole::Caption, page));

    sources_ = new QListWidget(page);
    sources_->setFont(t.font(TextRole::Mono));
    sources_->setStyle(t.controlStyle());
    sources_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    sources_->setTextElideMode(Qt::ElideMiddle);
    sources_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sources_->setMinimumHeight(t.unit() * 40);
    sources_->setToolTip(tr("Folders and zip files of textures, single images, or a .blend file. Drop them here or use the buttons"));
    box->addWidget(sources_, 1);
    sourcesHint_ = quietLabel(tr("Drop folders, zip files, images or .blend files here, or use Add folder or Add files."),
                              TextRole::Body, sources_->viewport());
    sourcesHint_->setWordWrap(true);
    sourcesHint_->setAlignment(Qt::AlignCenter);
    sourcesHint_->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* hintLayout = new QVBoxLayout(sources_->viewport());
    hintLayout->setContentsMargins(t.pagePadding(), t.gapWide(), t.pagePadding(), t.gapWide());
    hintLayout->addWidget(sourcesHint_);
    connect(sources_, &QListWidget::itemSelectionChanged, this, &MaterialImportScreen::updateState);

    // The note keeps its line, so the buttons under it do not move when something is left out.
    note_ = textLabel(QString(), TextRole::Small, page);
    note_->setWordWrap(true);
    Theme::setTone(note_, Tone::Warning);
    note_->setToolTip(tr("Why something was left out of the list"));
    QSizePolicy keep = note_->sizePolicy();
    keep.setRetainSizeWhenHidden(true);
    note_->setSizePolicy(keep);
    note_->hide();
    box->addWidget(note_);

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(t.gapTight());
    auto* folder = new QPushButton(tr("Add folder..."), page);
    Theme::setRole(folder, Role::Secondary);
    folder->setToolTip(tr("Pick a folder that holds the texture images of one material"));
    connect(folder, &QPushButton::clicked, this, &MaterialImportScreen::chooseFolder);
    auto* files = new QPushButton(tr("Add files..."), page);
    Theme::setRole(files, Role::Secondary);
    files->setToolTip(tr("Pick zip files, image files or a .blend file"));
    connect(files, &QPushButton::clicked, this, &MaterialImportScreen::chooseFiles);
    remove_ = new QPushButton(tr("Remove"), page);
    Theme::setRole(remove_, Role::Ghost);
    remove_->setToolTip(tr("Take the selected lines off the list. Nothing on disk is deleted"));
    connect(remove_, &QPushButton::clicked, this, [this]() {
        qDeleteAll(sources_->selectedItems());
        updateState();
    });
    clear_ = new QPushButton(tr("Clear"), page);
    Theme::setRole(clear_, Role::Ghost);
    clear_->setToolTip(tr("Empty the list. Nothing on disk is deleted"));
    connect(clear_, &QPushButton::clicked, this, [this]() {
        sources_->clear();
        note_->hide();
        updateState();
    });
    buttons->addWidget(folder);
    buttons->addWidget(files);
    buttons->addStretch(1);
    buttons->addWidget(remove_);
    buttons->addWidget(clear_);
    box->addLayout(buttons);

    queueView_ = new ImportQueueView(queue_, page);
    box->addWidget(queueView_);
    return page;
}

// The right column: every field of the material on one label grid, in a part that scrolls. What most imports
// need comes first; the .blend options and the image file for each channel are folded until asked for.
QWidget* MaterialImportScreen::buildForm()
{
    const Theme& t = Theme::instance();
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    plainPane(scroll);
    auto* body = new QWidget();
    auto* box = new QVBoxLayout(body);
    box->setContentsMargins(0, 0, t.gap(), 0);
    box->setSpacing(t.gapWide());

    auto* material = new InspectorSection(tr("Material"), body);
    name_ = new QLineEdit(body);
    name_->setPlaceholderText(tr("From material.json or the folder or file name"));
    name_->setToolTip(tr("The name shown in the catalog, for one source only. Leave empty to take it from the source"));
    material->addRow(tr("Name"), name_);

    tags_ = new QLineEdit(body);
    tags_->setPlaceholderText(tr("Separated by commas"));
    tags_->setToolTip(tr("Words that help find the material, separated by commas. Lower case letters, digits, _ and -"));
    material->addRow(tr("Tags"), tags_);

    license_ = new QComboBox(body);
    license_->setStyle(t.controlStyle());
    license_->setToolTip(tr("The license the material came with. The first entry takes it from the source"));
    WheelGuard::guard(license_);
    material->addRow(tr("License"), license_);

    class_ = new QComboBox(body);
    class_->setStyle(t.controlStyle());
    class_->setToolTip(tr("What the material is made of. Guess takes it from material.json, else from the name, tags and groups"));
    class_->addItem(tr("Guess"), QString());
    for (const plynth::MaterialClass value : plynth::allMaterialClasses())
        class_->addItem(fromCore(std::string(plynth::materialClassLabel(value))), fromCore(std::string(plynth::materialClassName(value))));
    WheelGuard::guard(class_);
    material->addRow(tr("Class"), class_);
    box->addWidget(material);

    auto* groupSection = new InspectorSection(tr("Groups"), body);
    groups_ = new QListWidget(body);
    groups_->setStyle(t.controlStyle());
    groups_->setFixedHeight(t.unit() * 34);
    groups_->setToolTip(tr("Tick the groups the material goes in. With none ticked, the app asks after the import"));
    groupSection->addWide(groups_);
    box->addWidget(groupSection);

    auto* texture = new InspectorSection(tr("Texture"), body);
    setTile_ = new QCheckBox(tr("Set the tile size"), body);
    setTile_->setToolTip(tr("How far one repeat of the texture reaches on a wall or floor. Off takes it from material.json, else 1 m"));
    texture->addWide(setTile_);
    auto* tileBox = new QWidget(body);
    auto* tile = new QHBoxLayout(tileBox);
    tile->setContentsMargins(0, 0, 0, 0);
    tile->setSpacing(t.gapTight());
    tileWidth_ = tileSpin(tr("Width of one tile in metres"), tileBox);
    tileHeight_ = tileSpin(tr("Height of one tile in metres"), tileBox);
    WheelGuard::guard(tileWidth_);
    WheelGuard::guard(tileHeight_);
    tile->addWidget(tileWidth_, 1);
    tile->addWidget(quietLabel(QStringLiteral("x"), TextRole::Mono, tileBox));
    tile->addWidget(tileHeight_, 1);
    texture->addRow(tr("Tile size"), tileBox);
    const auto syncTile = [this]() {
        tileWidth_->setEnabled(setTile_->isChecked());
        tileHeight_->setEnabled(setTile_->isChecked());
    };
    connect(setTile_, &QCheckBox::toggled, this, syncTile);
    syncTile();

    normal_ = new QComboBox(body);
    normal_->setStyle(t.controlStyle());
    normal_->addItem(tr("Automatic (from the file name)"), QStringLiteral("auto"));
    normal_->addItem(tr("OpenGL"), QStringLiteral("opengl"));
    normal_->addItem(tr("DirectX (flips green)"), QStringLiteral("directx"));
    normal_->setToolTip(tr("The type of the normal map. Pick DirectX when bumps look inverted. A map with dx in its name is found by itself"));
    WheelGuard::guard(normal_);
    texture->addRow(tr("Normal map"), normal_);
    box->addWidget(texture);

    auto* blend = new InspectorSection(tr("From a .blend file"), body);
    blendMaterial_ = new QLineEdit(body);
    blendMaterial_->setPlaceholderText(tr("Needed when the file holds several materials"));
    blendMaterial_->setToolTip(tr("Which material of a .blend file to take, for one source only. Ignored for textures"));
    blend->addRow(tr("Material name"), blendMaterial_);
    bake_ = new QComboBox(body);
    bake_->setFont(t.font(TextRole::Mono));
    bake_->setStyle(t.controlStyle());
    bake_->addItem(tr("Match the source"), plynth::kAutoBakeSize);
    for (int size = plynth::kMinBakeSize; size <= plynth::kMaxBakeSize; size *= 2)
        bake_->addItem(QStringLiteral("%1 x %1 px").arg(size), size);
    bake_->setCurrentIndex(std::max(0, bake_->findData(plynth::kDefaultBakeSize)));
    bake_->setToolTip(tr("Size of the images made from a .blend material that is not plain image textures"));
    WheelGuard::guard(bake_);
    blend->addRow(tr("Bake size"), bake_);
    blend->setAdvanced(true);
    box->addWidget(blend);

    auto* images = new InspectorSection(tr("Image files"), body);
    QLabel* imagesNote = textLabel(tr("For one source only. An empty line matches the image by its file name."), TextRole::Small, body);
    imagesNote->setWordWrap(true);
    images->addWide(imagesNote);
    int row = 0;
    for (const plynth::MapChannel channel : plynth::allMapChannels()) {
        auto* lineBox = new QWidget(body);
        auto* line = new QHBoxLayout(lineBox);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(t.gapTight());
        auto* edit = new QLineEdit(lineBox);
        edit->setFont(t.font(TextRole::Mono));
        edit->setPlaceholderText(tr("Match by file name"));
        edit->setToolTip(tr("The image to use for %1. Leave empty to match by file name").arg(channelTitle(channel).toLower()));
        auto* browse = new QPushButton(tr("Browse..."), lineBox);
        Theme::setRole(browse, Role::Ghost);
        browse->setToolTip(tr("Pick the image file for %1").arg(channelTitle(channel).toLower()));
        connect(browse, &QPushButton::clicked, this, [this, edit]() {
            const QString file = QFileDialog::getOpenFileName(this, tr("Pick an image"), lastFolder_,
                                                              tr("Images (%1)").arg(imageFilterPatterns()));
            if (!file.isEmpty()) {
                lastFolder_ = QFileInfo(file).absolutePath();
                edit->setText(QDir::toNativeSeparators(file));
            }
        });
        line->addWidget(edit, 1);
        line->addWidget(browse);
        images->addRow(channelTitle(channel), lineBox);
        channelFiles_[static_cast<size_t>(row)] = edit;
        channelBrowse_[static_cast<size_t>(row)] = browse;
        ++row;
    }
    images->setAdvanced(true);
    box->addWidget(images);
    box->addStretch(1);
    scroll->setWidget(body);
    refreshLists();
    return scroll;
}

// Fills the group and license lists from the open library, keeping what was ticked.
void MaterialImportScreen::refreshLists()
{
    QStringList ticked;
    for (int i = 0; i < groups_->count(); ++i)
        if (groups_->item(i)->checkState() == Qt::Checked)
            ticked << groups_->item(i)->data(kIdRole).toString();
    const QVariant keepLicense = license_->currentData();
    groups_->clear();
    license_->clear();
    license_->addItem(tr("From the source"), QString());
    plynth::MaterialCatalog* catalog = host_.materialCatalog();
    if (catalog == nullptr)
        return;
    for (const plynth::MaterialGroupEntry& entry : catalog->groups()) {
        auto* item = new QListWidgetItem(fromCore(entry.name), groups_);
        item->setData(kIdRole, fromCore(entry.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(ticked.contains(fromCore(entry.id)) ? Qt::Checked : Qt::Unchecked);
    }
    for (const plynth::LicenseEntry& entry : catalog->licenses())
        license_->addItem(fromCore(entry.name), fromCore(entry.id));
    license_->setCurrentIndex(std::max(0, license_->findData(keepLicense)));
}

// Turns Import on or off with the library.
void MaterialImportScreen::setLibraryOpen(bool open)
{
    libraryOpen_ = open;
    updateState();
}

// Enables the buttons that need a library or a list, and the fields that only fit one source.
void MaterialImportScreen::updateState()
{
    const int count = sources_->count();
    sourcesHint_->setVisible(count == 0);
    import_->setEnabled(libraryOpen_ && count > 0);
    import_->setToolTip(!libraryOpen_ ? tr("Set a library folder first")
                        : count == 0  ? tr("Add something to import first")
                                      : tr("Add every line of the list to the import queue"));
    remove_->setEnabled(!sources_->selectedItems().isEmpty());
    clear_->setEnabled(count > 0);
    const bool single = count <= 1;
    name_->setEnabled(single);
    for (size_t i = 0; i < channelFiles_.size(); ++i) {
        channelFiles_[i]->setEnabled(single);
        channelBrowse_[i]->setEnabled(single);
    }
    blendMaterial_->setEnabled(single);
}

// Adds sources no importer refuses.
void MaterialImportScreen::addSources(const QStringList& paths)
{
    QStringList refused;
    for (const QString& path : paths) {
        const QString clean = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
        plynth::ImportSource source;
        source.file = toPath(clean);
        if (plynth::pickMaterialImporter(source) == nullptr) {
            refused << QFileInfo(path).fileName();
            continue;
        }
        if (!sources_->findItems(clean, Qt::MatchExactly).isEmpty())
            continue;
        auto* item = new QListWidgetItem(clean, sources_);
        item->setToolTip(plainToolTip(tr("%1\nTaken by: %2").arg(clean, fromCore(std::string(plynth::pickMaterialImporter(source)->name())))));
    }
    note_->setVisible(!refused.isEmpty());
    if (!refused.isEmpty())
        note_->setText(tr("Not a texture folder, zip, image or .blend file: %1").arg(refused.join(QStringLiteral(", "))));
    updateState();
}

// Asks for a folder of textures.
void MaterialImportScreen::chooseFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Pick a texture folder"), lastFolder_);
    if (folder.isEmpty())
        return;
    lastFolder_ = QFileInfo(folder).absolutePath();
    addSources({folder});
}

// Asks for zips, images or a .blend file.
void MaterialImportScreen::chooseFiles()
{
    QStringList patterns;
    for (const std::string& suffix : plynth::importableMaterialSuffixes())
        patterns << QStringLiteral("*") + fromCore(suffix);
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Pick materials"), lastFolder_,
                                                            tr("Materials (%1)").arg(patterns.join(QLatin1Char(' '))));
    if (files.isEmpty())
        return;
    lastFolder_ = QFileInfo(files.first()).absolutePath();
    addSources(files);
}

// Builds the request for one source from the fields.
plynth::MaterialImportRequest MaterialImportScreen::makeRequest(const QString& path) const
{
    plynth::MaterialImportRequest request;
    request.source.file = toPath(path);
    const bool single = sources_->count() <= 1;
    if (single && !name_->text().trimmed().isEmpty())
        request.name = toCore(name_->text().trimmed());
    for (int i = 0; i < groups_->count(); ++i)
        if (groups_->item(i)->checkState() == Qt::Checked)
            request.groups.push_back(toCore(groups_->item(i)->data(kIdRole).toString()));
    std::vector<std::string> tags;
    for (const QString& part : tags_->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString tag = part.trimmed().toLower();
        if (!tag.isEmpty())
            tags.push_back(toCore(tag));
    }
    std::sort(tags.begin(), tags.end());
    tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
    request.tags = tags;
    request.license = toCore(license_->currentData().toString());
    request.materialClass = plynth::materialClassFromName(toCore(class_->currentData().toString()));
    if (setTile_->isChecked())
        request.tileSize = plynth::TileSize{tileWidth_->value(), tileHeight_->value()};
    request.normal = plynth::normalConventionFromName(toCore(normal_->currentData().toString()))
                         .value_or(plynth::NormalConvention::Auto);
    request.bakeSize = bake_->currentData().toInt();
    if (single) {
        request.blendMaterial = toCore(blendMaterial_->text().trimmed());
        size_t i = 0;
        for (const plynth::MapChannel channel : plynth::allMapChannels()) {
            const QString file = channelFiles_[i++]->text().trimmed();
            if (!file.isEmpty())
                request.maps.emplace_back(channel, toPath(file));
        }
    }
    return request;
}

// Queues every source, then empties the list and the fields that belong to one source.
void MaterialImportScreen::importAll()
{
    if (!libraryOpen_)
        return;
    QStringList paths;
    for (int i = 0; i < sources_->count(); ++i)
        paths << sources_->item(i)->text();
    for (const QString& path : paths)
        queue_.enqueueImport(makeRequest(path));
    sources_->clear();
    note_->hide();
    name_->clear();
    blendMaterial_->clear();
    for (QLineEdit* edit : channelFiles_)
        edit->clear();
    updateState();
}

// Accepts files and folders dragged from Explorer.
void MaterialImportScreen::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

// Adds the dropped files and folders.
void MaterialImportScreen::dropEvent(QDropEvent* event)
{
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls())
        if (url.isLocalFile())
            paths << url.toLocalFile();
    if (!paths.isEmpty())
        addSources(paths);
}

}
