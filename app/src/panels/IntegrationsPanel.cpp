#include "IntegrationsPanel.h"

#include "catalog/LibraryHost.h"
#include "theme/Icons.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "theme/WheelGuard.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"
#include "widgets/StateChip.h"

#include <plynth/core/catalog/FabZip.h>
#include <plynth/core/catalog/Integrations.h>

#include <QComboBox>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>

namespace plynth::app {

namespace {

// Marks a drop down entry that only shows a saved value the list does not have.
constexpr int kExtraRole = Qt::UserRole + 1;

// Turns core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Turns a piece of core text into Qt text.
QString fromView(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Turns Qt text into core text.
std::string toCore(const QString& text)
{
    const QByteArray bytes = text.toUtf8();
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

// The text a drop down keeps for a value, so any value can be found again.
QString valueKey(const plynth::Json& value)
{
    return fromCore(value.dump());
}

// The words shown for a saved value that is not one of the choices.
QString shownValue(const plynth::Json& value)
{
    if (value.is_string())
        return fromCore(value.get<std::string>());
    if (value.is_null())
        return QObject::tr("None");
    if (value.is_array()) {
        QStringList parts;
        for (const plynth::Json& item : value)
            parts << (item.is_string() ? fromCore(item.get<std::string>()) : fromCore(item.dump()));
        return parts.join(QStringLiteral(", "));
    }
    return fromCore(value.dump());
}

// A small quiet line that wraps.
QLabel* caption(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    Theme::instance().setText(label, TextRole::Small);
    label->setWordWrap(true);
    return label;
}

// A small note line in a tone, hidden until it has text: yellow for something to know, red for a value that
// cannot be used.
QLabel* noteLabel(QWidget* parent, Tone tone = Tone::Warning)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    Theme::instance().setText(label, TextRole::Small);
    Theme::setTone(label, tone);
    label->setWordWrap(true);
    label->setVisible(false);
    return label;
}

// The words on the import buttons, by what the integration takes.
struct ButtonWords {
    QString asset;
    QString material;
    QString assetTip;
    QString materialTip;
};

// Picks the button words for an integration: addresses, Fab zips, own files or files of another source.
ButtonWords wordsFor(const plynth::Integration& integration)
{
    if (integration.takesAddresses())
        return {QObject::tr("Import as asset"), QObject::tr("Import as material"),
                QObject::tr("Download the item at this address and add it to the asset catalog"),
                QObject::tr("Download the item at this address and add it to the materials catalog")};
    if (isFabIntegration(integration))
        return {QObject::tr("Import model zips..."), QObject::tr("Import material zips..."),
                QObject::tr("Pick one or more Fab model zips and add them to the asset catalog"),
                QObject::tr("Pick one or more Fab material zips and add them to the materials catalog")};
    if (isOwnFilesIntegration(integration))
        return {QObject::tr("Import asset..."), QObject::tr("Import material..."),
                QObject::tr("Pick model files and add them to the asset catalog"),
                QObject::tr("Pick texture files or a folder and add them to the materials catalog")};
    return {QObject::tr("Import assets..."), QObject::tr("Import materials..."),
            QObject::tr("Pick files and add them to the asset catalog"),
            QObject::tr("Pick files and add them to the materials catalog")};
}

}

// True for a source of the user's own files: it takes files and lists no store kinds.
bool isOwnFilesIntegration(const plynth::Integration& integration)
{
    return !integration.takesAddresses() && integration.storeSourceKinds().empty();
}

// True for the source that brings the Fab zip importer, which has its own check dialog.
bool isFabIntegration(const plynth::Integration& integration)
{
    const std::string fab(plynth::kFabImporterId);
    const auto has = [&fab](const std::vector<std::string>& ids) { return std::find(ids.begin(), ids.end(), fab) != ids.end(); };
    return has(integration.assetImporters()) || has(integration.materialImporters());
}

// Builds the cards from the integration registry.
IntegrationsPanel::IntegrationsPanel(LibraryHost& host, QWidget* parent) : QWidget(parent), host_(host)
{
    const Theme& t = Theme::instance();

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // The cards sit on the window's own Panel background, so a wide window shows one surface, not a darker strip.
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setFocusPolicy(Qt::NoFocus);
    auto* body = new QWidget(scroll);
    cards_ = new QVBoxLayout(body);
    cards_->setContentsMargins(t.sectionGap(), t.sectionGap(), t.sectionGap(), t.sectionGap());
    cards_->setSpacing(t.gapWide());
    auto* heading = new QLabel(tr("Sources"), body);
    t.setText(heading, TextRole::Title);
    cards_->addWidget(heading);
    QLabel* about = caption(tr("Where assets and materials come from. An import shows its progress on its card."), body);
    t.setText(about, TextRole::Body);
    Theme::setRole(about, Role::Hint);
    cards_->addWidget(about);
    noLibrary_ = new QWidget(body);
    auto* noLibraryRow = new QHBoxLayout(noLibrary_);
    noLibraryRow->setContentsMargins(0, 0, 0, 0);
    noLibraryRow->setSpacing(t.gap());
    auto* noLibraryText = new QLabel(LibraryHost::noLibraryTitle(), noLibrary_);
    t.setText(noLibraryText, TextRole::Body);
    Theme::setTone(noLibraryText, Tone::Warning);
    noLibraryRow->addWidget(noLibraryText);
    auto* chooseLibrary = new QPushButton(tr("Open Settings"), noLibrary_);
    Theme::setRole(chooseLibrary, Role::Primary);
    chooseLibrary->setAutoDefault(false);
    chooseLibrary->setToolTip(tr("Open Settings to choose or create the library folder"));
    connect(chooseLibrary, &QPushButton::clicked, &host_, &LibraryHost::requestChooseLibrary);
    noLibraryRow->addWidget(chooseLibrary);
    noLibraryRow->addStretch(1);
    cards_->addWidget(noLibrary_);
    scroll->setWidget(body);
    outer->addWidget(scroll);

    const auto integrations = plynth::allIntegrations();
    list_.reserve(integrations.size());
    for (const plynth::Integration* integration : integrations)
        buildCard(*integration);
    cards_->addStretch(1);

    connect(&host_, &LibraryHost::libraryChanged, this, &IntegrationsPanel::refresh);
    refresh();
}

// Stops a running check before the panel goes away.
IntegrationsPanel::~IntegrationsPanel()
{
    stop_.request_stop();
    workers_.joinAll();
}

// Sets where the import buttons send their requests.
void IntegrationsPanel::setActions(IntegrationActions* actions)
{
    actions_ = actions;
    updateImportButtons();
}

// The card of the integration with this id, or null.
IntegrationsPanel::Card* IntegrationsPanel::cardFor(const QString& id)
{
    for (Card& card : list_)
        if (fromView(card.integration->id()) == id)
            return &card;
    return nullptr;
}

// Builds one card: the title with its state chip, what the source is, the setup line, the folded options, the
// address field and, in the bottom row, the site link at the left and the import buttons at the right.
void IntegrationsPanel::buildCard(const plynth::Integration& integration)
{
    const Theme& t = Theme::instance();
    const QString id = fromView(integration.id());
    const QString name = fromView(integration.name());
    // Only the first source that takes an address gets the one main button of the window.
    bool mainTaken = false;
    for (const Card& other : list_)
        mainTaken = mainTaken || other.integration->takesAddresses();
    list_.emplace_back();
    Card& card = list_.back();
    card.integration = &integration;

    auto* frame = new QFrame(cards_->parentWidget());
    Theme::setRole(frame, Role::Card);
    frame->setToolTip(plainToolTip(tr("%1: %2").arg(name, fromView(integration.description()))));
    auto* box = new QVBoxLayout(frame);
    box->setContentsMargins(t.panelPadding(), t.panelPadding(), t.panelPadding(), t.panelPadding());
    box->setSpacing(t.gapTight());

    auto* top = new QHBoxLayout();
    top->setSpacing(t.gapTight());
    auto* title = new QLabel(frame);
    title->setTextFormat(Qt::PlainText);
    title->setText(name);
    t.setText(title, TextRole::Heading);
    title->setToolTip(tr("The name of this source"));
    top->addWidget(title, 1);
    card.state = new StateChip(frame);
    card.state->setFocusPolicy(Qt::NoFocus);
    card.state->setToolTip(tr("Whether this source is ready to use"));
    top->addWidget(card.state);
    box->addLayout(top);

    auto* description = new QLabel(frame);
    description->setTextFormat(Qt::PlainText);
    description->setText(fromView(integration.description()));
    t.setText(description, TextRole::Body);
    description->setWordWrap(true);
    description->setToolTip(tr("What this source does and what it needs"));
    box->addWidget(description);

    if (!integration.setupItem().empty()) {
        card.detail = caption(QString(), frame);
        card.detail->setToolTip(tr("What the setup check found and what to do next"));
        box->addWidget(card.detail);
        card.check = new QPushButton(tr("Check again"), frame);
        Theme::setRole(card.check, Role::Ghost);
        card.check->setToolTip(tr("Run the setup check again, including Blender and its add-ons"));
        connect(card.check, &QPushButton::clicked, this, &IntegrationsPanel::checkAgain);
        // The progress of the check shows in the same row, so the card keeps its height while it runs.
        card.progress = new ProgressLine(frame);
        QSizePolicy keep = card.progress->sizePolicy();
        keep.setRetainSizeWhenHidden(true);
        card.progress->setSizePolicy(keep);
        card.progress->hide();
        auto* row = new QHBoxLayout();
        row->setSpacing(t.gap());
        row->addWidget(card.check);
        row->addWidget(card.progress, 1);
        box->addLayout(row);
    }

    if (!integration.note().empty()) {
        QLabel* note = noteLabel(frame);
        note->setText(fromView(integration.note()));
        note->setToolTip(tr("What to know before using this source"));
        note->setVisible(true);
        box->addWidget(note);
    }

    if (!integration.optionFields().empty()) {
        card.options = new InspectorSection(tr("Options"), frame);
        for (const plynth::OptionField& field : integration.optionFields())
            addField(card, field);
        card.optionNote = noteLabel(frame);
        card.optionNote->setToolTip(tr("Why the options cannot be changed now"));
        card.options->addWide(card.optionNote);
        card.options->setAdvanced(true);
        box->addWidget(card.options);
    }

    const ButtonWords words = wordsFor(integration);

    if (integration.takesAddresses()) {
        card.address = new QLineEdit(frame);
        card.address->setFont(t.font(TextRole::Mono));
        card.address->setPlaceholderText(tr("Paste a %1 address").arg(name));
        card.address->setClearButtonEnabled(true);
        if (!integration.addressHelp().empty()) {
            card.address->setToolTip(plainToolTip(fromView(integration.addressHelp())));
        } else {
            card.address->setToolTip(plainToolTip(tr("One item: its gallery page address from your browser "
                                                     "(asset-gallery-detail/<id>/), the asset ID text copied inside "
                                                     "Blender, such as asset_base_id:<id> asset_type:model, or the id "
                                                     "alone. A Get link does not work.")));
        }
        box->addWidget(card.address);
        // The line under the field keeps its room, so the card does not grow when an address is refused.
        card.addressNote = noteLabel(frame, Tone::Danger);
        QSizePolicy keep = card.addressNote->sizePolicy();
        keep.setRetainSizeWhenHidden(true);
        card.addressNote->setSizePolicy(keep);
        card.addressNote->setToolTip(tr("Why this address cannot be used"));
        box->addWidget(card.addressNote);
        connect(card.address, &QLineEdit::textChanged, this, [this, id]() {
            if (Card* c = cardFor(id))
                updateAddress(*c);
        });
    }

    auto* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, t.unit(), 0, 0);
    buttons->setSpacing(t.gapTight());
    if (!integration.site().empty()) {
        auto* link = new QPushButton(tr("Open the %1 website").arg(name), frame);
        Theme::setRole(link, Role::Link);
        link->setCursor(Qt::PointingHandCursor);
        link->setToolTip(tr("Open the official site in your browser"));
        const QString site = fromView(integration.site());
        connect(link, &QPushButton::clicked, this, [site]() { QDesktopServices::openUrl(QUrl(site)); });
        buttons->addWidget(link);
    }
    buttons->addStretch(1);
    if (!integration.materialImporters().empty()) {
        card.importMaterial = new QPushButton(words.material, frame);
        Theme::setRole(card.importMaterial, Role::Secondary);
        card.importMaterial->setToolTip(words.materialTip);
        buttons->addWidget(card.importMaterial);
    }
    if (!integration.assetImporters().empty()) {
        card.importAsset = new QPushButton(words.asset, frame);
        Theme::setRole(card.importAsset, integration.takesAddresses() && !mainTaken ? Role::Primary : Role::Secondary);
        card.importAsset->setToolTip(words.assetTip);
        buttons->addWidget(card.importAsset);
    }
    box->addLayout(buttons);
    if (card.importAsset != nullptr || card.importMaterial != nullptr) {
        card.notice = noteLabel(frame);
        card.notice->setToolTip(tr("Why the last import from this source did not start"));
        box->addWidget(card.notice);
        card.activity = new QVBoxLayout();
        card.activity->setContentsMargins(0, 0, 0, 0);
        card.activity->setSpacing(t.gapTight());
        card.added = new QVBoxLayout();
        card.added->setContentsMargins(0, 0, 0, 0);
        card.added->setSpacing(t.gapTight());
        card.activity->addLayout(card.added);
        box->addLayout(card.activity);
    }
    const auto send = [this, id](bool material) {
        Card* c = cardFor(id);
        if (actions_ == nullptr || c == nullptr)
            return;
        showNotice(id, QString());
        if (c->address != nullptr)
            actions_->importAddress(id, c->address->text().trimmed(), material);
        else
            actions_->importFiles(id, material);
    };
    if (card.importAsset != nullptr)
        connect(card.importAsset, &QPushButton::clicked, this, [send]() { send(false); });
    if (card.importMaterial != nullptr)
        connect(card.importMaterial, &QPushButton::clicked, this, [send]() { send(true); });
    // Enter in the address field runs the card's first import button, when the address can be used.
    if (card.address != nullptr)
        connect(card.address, &QLineEdit::returnPressed, this, [this, id]() {
            Card* c = cardFor(id);
            QPushButton* first = c == nullptr ? nullptr : c->importAsset != nullptr ? c->importAsset : c->importMaterial;
            if (first != nullptr && first->isEnabled())
                first->click();
        });

    cards_->addWidget(frame);
}

// The ids of the cards with import buttons, in the order they are shown.
QStringList IntegrationsPanel::importCardIds() const
{
    QStringList ids;
    for (const Card& card : list_)
        if (card.activity != nullptr)
            ids << fromView(card.integration->id());
    return ids;
}

// Puts the widget under the import buttons of the card, above the lines of finished imports.
void IntegrationsPanel::addActivity(const QString& integrationId, QWidget* widget)
{
    Card* card = cardFor(integrationId);
    if (card == nullptr || card->activity == nullptr)
        return;
    card->activity->insertWidget(card->activity->count() - 1, widget);
}

// Shows or hides the sentence under the import buttons of the card.
void IntegrationsPanel::showNotice(const QString& integrationId, const QString& text)
{
    Card* card = cardFor(integrationId);
    if (card == nullptr || card->notice == nullptr)
        return;
    card->notice->setText(text);
    card->notice->setVisible(!text.isEmpty());
}

// Adds a line for a finished import at the top of the card's list, keeping the last few.
void IntegrationsPanel::showAdded(const QString& integrationId, const QString& text, const QString& showText,
                                  const QString& showTip, std::function<void()> show, std::function<void()> compare,
                                  std::function<void()> standUp, std::function<void()> turnMount, const QString& nowPicture,
                                  const QString& turnedPicture)
{
    constexpr int kKeptLines = 5;
    Card* card = cardFor(integrationId);
    if (card == nullptr || card->added == nullptr)
        return;
    const Theme& t = Theme::instance();
    QWidget* parent = card->notice->parentWidget();
    auto* row = new QFrame(parent);
    Theme::setRole(row, Role::Card);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(t.gap(), t.gapTight(), t.gapTight(), t.gapTight());
    line->setSpacing(t.gapTight());
    auto* mark = new QLabel(row);
    mark->setPixmap(iconPixmap("check", t.iconSizeSmall(), t.success(), devicePixelRatioF()));
    line->addWidget(mark);
    if (!nowPicture.isEmpty() && !turnedPicture.isEmpty()) {
        const int side = t.controlHeight() * 3;
        const std::pair<QString, QString> pictures[] = {{nowPicture, tr("As imported")}, {turnedPicture, tr("Turned as proposed")}};
        for (const auto& [file, tip] : pictures) {
            auto* picture = new QLabel(row);
            const QPixmap pixmap(file);
            picture->setPixmap(pixmap.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            picture->setFixedSize(side, side);
            picture->setToolTip(tip);
            line->addWidget(picture);
        }
    }
    auto* label = new QLabel(row);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    t.setText(label, TextRole::Body);
    label->setToolTip(tr("What the import added"));
    line->addWidget(label, 1);
    auto* dismiss = new QPushButton(tr("Dismiss"), row);
    Theme::setRole(dismiss, Role::Ghost);
    dismiss->setToolTip(tr("Remove this line"));
    connect(dismiss, &QPushButton::clicked, row, &QObject::deleteLater);
    line->addWidget(dismiss);
    if (compare) {
        auto* look = new QPushButton(tr("Compare"), row);
        Theme::setRole(look, Role::Ghost);
        look->setToolTip(tr("Show the original look next to the imported one"));
        connect(look, &QPushButton::clicked, this, [compare]() { compare(); });
        line->addWidget(look);
    }
    if (standUp) {
        auto* stand = new QPushButton(tr("Stand it up"), row);
        Theme::setRole(stand, Role::Secondary);
        stand->setToolTip(tr("Turn the model a quarter about X, as Turn upright with Turn X 90 does"));
        connect(stand, &QPushButton::clicked, this, [standUp, stand]() {
            stand->setEnabled(false);
            standUp();
        });
        line->addWidget(stand);
    }
    if (turnMount) {
        auto* turn = new QPushButton(tr("Turn it"), row);
        Theme::setRole(turn, Role::Secondary);
        turn->setToolTip(tr("Turn the model as the right picture shows, so it hangs by its mounting face"));
        connect(turn, &QPushButton::clicked, this, [turnMount, turn]() {
            turn->setEnabled(false);
            turnMount();
        });
        line->addWidget(turn);
    }
    if (show) {
        auto* open = new QPushButton(showText, row);
        Theme::setRole(open, Role::Secondary);
        open->setToolTip(showTip);
        connect(open, &QPushButton::clicked, this, [show]() { show(); });
        line->addWidget(open);
    }
    card->added->insertWidget(0, row);
    while (card->added->count() > kKeptLines) {
        QLayoutItem* item = card->added->takeAt(card->added->count() - 1);
        if (QWidget* w = item->widget())
            w->deleteLater();
        delete item;
    }
}

// Adds a labelled control for one saved option to the card's options section, drawn from what core says the
// option allows.
void IntegrationsPanel::addField(Card& card, const plynth::OptionField& option)
{
    const Theme& t = Theme::instance();
    const QString id = fromView(card.integration->id());
    const QString key = fromCore(option.key);
    const QString tip = plainToolTip(fromCore(option.help));
    QWidget* parent = card.options;

    Field field;
    field.key = key;
    field.license = option.kind == plynth::OptionKind::License;
    field.minimum = option.minimum;
    field.maximum = option.maximum;
    if (option.kind == plynth::OptionKind::WholeNumber) {
        auto* number = new QSpinBox(parent);
        number->setFont(t.font(TextRole::Mono));
        number->setStyle(t.controlStyle());
        number->setRange(option.minimum, option.maximum);
        // Saves when the user is done typing, not at every digit.
        number->setKeyboardTracking(false);
        number->setToolTip(tip);
        WheelGuard::guard(number);
        connect(number, &QSpinBox::valueChanged, this, [this, id, key](int value) {
            if (refreshing_)
                return;
            if (Card* c = cardFor(id))
                saveOption(*c, key, QString::number(value));
        });
        card.options->addRow(fromCore(option.label), number);
        field.number = number;
    } else {
        auto* combo = new QComboBox(parent);
        combo->setStyle(t.controlStyle());
        combo->setToolTip(tip);
        WheelGuard::guard(combo);
        if (field.license)
            fillLicenses(combo);
        else
            for (const plynth::OptionChoice& choice : option.choices)
                combo->addItem(fromCore(choice.label), valueKey(choice.value));
        connect(combo, &QComboBox::activated, this, [this, id, key, combo](int index) {
            if (refreshing_ || combo->itemData(index, kExtraRole).toBool())
                return;
            if (Card* c = cardFor(id))
                saveOption(*c, key, combo->itemData(index).toString());
        });
        card.options->addRow(fromCore(option.label), combo);
        field.combo = combo;
    }
    card.fields.push_back(field);
}

// Fills a license drop down from the catalog's license list.
void IntegrationsPanel::fillLicenses(QComboBox* combo)
{
    combo->clear();
    if (host_.catalog() == nullptr)
        return;
    for (const plynth::LicenseEntry& entry : host_.catalog()->licenses())
        combo->addItem(fromCore(entry.name), valueKey(plynth::Json(entry.id)));
}

// Saves one changed option at once and shows the refusal in amber when core says no.
void IntegrationsPanel::saveOption(Card& card, const QString& key, const QString& valueJson)
{
    const plynth::Json value = plynth::Json::parse(toCore(valueJson), nullptr, false);
    if (value.is_discarded())
        return;
    plynth::Json changes = plynth::Json::object();
    changes[toCore(key)] = value;
    const plynth::Status status = plynth::setIntegrationOptions(host_.paths(), card.integration->id(), changes);
    if (status.ok())
        return;
    refresh();
    if (card.optionNote != nullptr) {
        card.optionNote->setText(fromCore(status.message));
        card.optionNote->setVisible(true);
        card.options->setFolded(false);
    }
}

// Shows a saved value in its control. A value the list lacks gets an entry of its own, and nothing is saved.
void IntegrationsPanel::showValue(Field& field, const QString& valueJson)
{
    const plynth::Json value = plynth::Json::parse(toCore(valueJson), nullptr, false);
    if (field.number != nullptr) {
        if (!value.is_number_integer())
            return;
        const long long whole = value.get<long long>();
        const int shown = static_cast<int>(std::clamp<long long>(whole, INT_MIN, INT_MAX));
        field.number->setRange(std::min(field.minimum, shown), std::max(field.maximum, shown));
        field.number->setValue(shown);
        return;
    }
    QComboBox* combo = field.combo;
    for (int i = combo->count() - 1; i >= 0; --i)
        if (combo->itemData(i, kExtraRole).toBool())
            combo->removeItem(i);
    if (value.is_discarded()) {
        combo->setCurrentIndex(-1);
        return;
    }
    const QString wanted = valueKey(value);
    int index = combo->findData(wanted);
    if (index < 0) {
        combo->addItem(shownValue(value), wanted);
        index = combo->count() - 1;
        combo->setItemData(index, true, kExtraRole);
        combo->setItemData(index, tr("The saved value. It is not one of the usual choices."), Qt::ToolTipRole);
    }
    combo->setCurrentIndex(index);
}

// Shows the saved values in the controls and turns them on or off with the library.
void IntegrationsPanel::refresh()
{
    refreshing_ = true;
    const bool library = host_.hasLibrary();
    noLibrary_->setVisible(!library);
    const plynth::IntegrationOptionsRead read = library ? plynth::readIntegrationOptions(host_.paths())
                                                         : plynth::IntegrationOptionsRead{};
    const bool readable = library && read.status.ok();
    const plynth::Json saved = readable ? read.saved : plynth::Json::object();
    for (Card& card : list_) {
        const plynth::Json options = plynth::integrationOptions(*card.integration, saved);
        for (Field& field : card.fields) {
            QWidget* control = field.combo != nullptr ? static_cast<QWidget*>(field.combo) : field.number;
            control->setEnabled(readable);
            if (field.license)
                fillLicenses(field.combo);
            const auto it = options.find(toCore(field.key));
            showValue(field, it != options.end() ? fromCore(it->dump()) : QString());
        }
        if (card.optionNote != nullptr) {
            QString note;
            if (!library)
                note = LibraryHost::noLibraryReason();
            else if (!read.status.ok())
                note = fromCore(read.status.message);
            card.optionNote->setText(note);
            card.optionNote->setVisible(!note.isEmpty());
            // A reason the options cannot be used is never hidden in the fold.
            if (library && !read.status.ok())
                card.options->setFolded(false);
        }
    }
    refreshing_ = false;
    updateStates();
    updateImportButtons();
}

// Turns each import button on when its card has what it needs.
void IntegrationsPanel::updateImportButtons()
{
    const bool ready = actions_ != nullptr && host_.hasLibrary();
    const QString why = actions_ == nullptr ? tr("Importing arrives with the import queue") : LibraryHost::noLibraryReason();
    for (Card& card : list_) {
        const bool addressOk = card.address == nullptr || card.addressOk;
        const bool on = ready && addressOk;
        const ButtonWords words = wordsFor(*card.integration);
        const auto set = [&](QPushButton* button, const QString& tip) {
            if (button == nullptr)
                return;
            button->setEnabled(on);
            button->setToolTip(ready ? tip : why);
        };
        set(card.importAsset, words.assetTip);
        set(card.importMaterial, words.materialTip);
    }
}

// Checks the address field as it changes. The integration itself says what it can use.
void IntegrationsPanel::updateAddress(Card& card)
{
    const QString text = card.address->text().trimmed();
    QString problem;
    if (!text.isEmpty()) {
        const plynth::Status status = card.integration->checkAddress(toCore(text));
        if (!status.ok())
            problem = fromCore(status.message);
    }
    card.addressOk = !text.isEmpty() && problem.isEmpty();
    card.addressNote->setText(problem);
    card.addressNote->setVisible(!problem.isEmpty());
    updateImportButtons();
}

// Sets the state chip of every card from the last report, and shows the progress line while a check runs.
void IntegrationsPanel::updateStates()
{
    for (Card& card : list_) {
        QString text;
        Tone tone = Tone::Neutral;
        bool busy = false;
        QString detail;
        if (card.integration->setupItem().empty()) {
            text = tr("Ready");
            tone = Tone::Success;
        } else if (checking_ && !report_) {
            text = tr("Checking...");
            tone = Tone::Working;
            busy = true;
        } else {
            const plynth::IntegrationStatus status =
                plynth::integrationStatus(*card.integration, report_ ? &*report_ : nullptr);
            switch (status.state) {
            case plynth::IntegrationState::Ready:
                text = tr("Ready");
                tone = Tone::Success;
                break;
            case plynth::IntegrationState::NeedsSetup:
                text = tr("Needs setup");
                tone = Tone::Warning;
                break;
            case plynth::IntegrationState::NotChecked:
                text = tr("Not checked");
                break;
            }
            detail = fromCore(status.detail);
            if (!status.action.empty())
                detail += QStringLiteral(" ") + fromCore(status.action);
        }
        card.state->setState(tone, text, busy);
        if (card.detail != nullptr) {
            card.detail->setText(detail);
            card.detail->setVisible(!detail.isEmpty());
        }
        if (card.check != nullptr)
            card.check->setEnabled(!checking_);
        if (card.progress != nullptr) {
            // The check reports no steps, so the line names what runs and shows a moving bar and the time.
            if (checking_ && card.progress->isHidden()) {
                card.progress->start();
                card.progress->setStep(tr("Checking Blender and its add-ons"));
            } else if (!checking_ && !card.progress->isHidden()) {
                card.progress->finish();
            }
            card.progress->setVisible(checking_);
        }
    }
}

// Runs the setup check on a worker thread. An older run is stopped and its answer ignored.
void IntegrationsPanel::checkAgain()
{
    stop_.request_stop();
    stop_ = std::stop_source();
    const int generation = ++generation_;
    checking_ = true;
    checkedOnce_ = true;
    updateStates();
    const plynth::MachineSettings settings = host_.settings();
    plynth::SetupCheckOptions options;
    options.settingsExist = host_.settingsExisted();
    const std::stop_token token = stop_.get_token();
    // The older check was asked to stop above and is not waited for here.
    workers_.start([this, generation, settings, options, token]() {
        plynth::SetupReport report = plynth::runSetupCheck(settings, options, token);
        QMetaObject::invokeMethod(
            this,
            [this, generation, report]() {
                if (generation == generation_)
                    showReport(report);
            },
            Qt::QueuedConnection);
    });
}

// Keeps a finished report and shows it.
void IntegrationsPanel::showReport(const plynth::SetupReport& report)
{
    report_ = report;
    checking_ = false;
    updateStates();
}

// Fills the address field of the first card that takes addresses.
void IntegrationsPanel::setAddress(const QString& text)
{
    for (Card& card : list_)
        if (card.address != nullptr) {
            card.address->setText(text);
            card.address->setFocus();
            return;
        }
}

// Puts the focus in the address field.
void IntegrationsPanel::focusAddress()
{
    for (Card& card : list_)
        if (card.address != nullptr) {
            card.address->setFocus();
            return;
        }
}

// Runs the first check when the window is first shown.
void IntegrationsPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (checkedOnce_)
        return;
    for (const Card& card : list_)
        if (card.check != nullptr) {
            checkAgain();
            return;
        }
}

}
