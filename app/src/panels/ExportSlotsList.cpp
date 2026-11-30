#include "ExportSlotsList.h"

#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"

#include <QClipboard>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace plynth::app {

namespace {

constexpr int kFirstRows = 40;

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// One naming rule: a name that starts with prefix reads as text, where %1 is the rest of the name.
struct Rule {
    const char* prefix;
    const char* text;
};

// The longer prefixes come first so WallTop_ is not taken for Wall_.
const Rule kRules[] = {
    {"WallTop_", QT_TR_NOOP("Tops and bottoms of the walls of floor %1")},
    {"Threshold_", QT_TR_NOOP("Threshold of opening %1")},
    {"Floor_", QT_TR_NOOP("Floor of room %1")},
    {"Ceiling_", QT_TR_NOOP("Ceiling of room %1")},
    {"SlabEdge_", QT_TR_NOOP("Slab edge of floor %1")},
    {"StairWell_", QT_TR_NOOP("Stair well of floor %1")},
    {"SlabSoffit_", QT_TR_NOOP("Slab underside of floor %1")},
    {"Stair_", QT_TR_NOOP("Stair %1")},
    {"Railing_", QT_TR_NOOP("Railing %1")},
    {"Guard_", QT_TR_NOOP("Guard of stair %1")},
    {"RoofSoffit_", QT_TR_NOOP("Roof underside %1")},
    {"Roof_", QT_TR_NOOP("Roof covering %1")},
    {"Fascia_", QT_TR_NOOP("Roof edge %1")},
    {"Gable_", QT_TR_NOOP("Gable %1")},
    {"Glazing_", QT_TR_NOOP("Roof glazing %1")},
    {"Skirting_", QT_TR_NOOP("Skirting of floor %1")},
    {"Cornice_", QT_TR_NOOP("Cornice of floor %1")},
    {"Casing_", QT_TR_NOOP("Door and window casing of floor %1")},
    {"Sill_", QT_TR_NOOP("Window sills of floor %1")},
    {"Door_", QT_TR_NOOP("Door leaf of opening %1")},
    {"Frame_", QT_TR_NOOP("Frame of opening %1")},
    {"Glass_", QT_TR_NOOP("Glass of opening %1")},
    {"Handle_", QT_TR_NOOP("Handle of opening %1")},
};

}

// Makes the list with its filter box and an empty body.
ExportSlotsList::ExportSlotsList(QWidget* parent)
    : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(t.unit());

    filterEdit_ = new QLineEdit(this);
    filterEdit_->setFont(t.uiFont(t.sizeNormal()));
    filterEdit_->setPlaceholderText(tr("Find a slot"));
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setToolTip(tr("Show only the slots whose name or description holds this text"));
    column->addWidget(filterEdit_);
    connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        filter_ = text.trimmed();
        rebuild();
    });

    rows_ = new QWidget(this);
    rowsLayout_ = new QVBoxLayout(rows_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(t.unit());
    column->addWidget(rows_);
}

// Keeps the slots and draws them.
void ExportSlotsList::setSlots(const std::vector<plynth::UsedPartSlot>& slots,
                               const std::map<std::string, std::string>& labels)
{
    slots_ = slots;
    labels_ = labels;
    rebuild();
}

// Says in plain words what a slot name stands for. Names that follow no rule come back as they are.
QString ExportSlotsList::labelFromName(const QString& name)
{
    if (name.startsWith(QLatin1String("Wall_"))) {
        const QString rest = name.mid(5);
        const qsizetype cut = rest.lastIndexOf(QLatin1Char('_'));
        if (cut > 0) {
            const QString side = rest.mid(cut + 1);
            if (side == QLatin1String("Left"))
                return tr("Wall %1, left side, seen from the wall's start").arg(rest.left(cut));
            if (side == QLatin1String("Right"))
                return tr("Wall %1, right side, seen from the wall's start").arg(rest.left(cut));
        }
    }
    for (const Rule& rule : kRules) {
        const QString prefix = QString::fromLatin1(rule.prefix);
        if (name.startsWith(prefix) && name.size() > prefix.size())
            return tr(rule.text).arg(name.mid(prefix.size()));
    }
    return name;
}

// Draws one row for each slot that passes the filter, the first few unless all were asked for.
void ExportSlotsList::rebuild()
{
    const Theme& t = Theme::instance();
    while (QLayoutItem* item = rowsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget())
            w->deleteLater();
        delete item;
    }
    filterEdit_->setVisible(slots_.size() > 8);

    if (slots_.empty()) {
        auto* none = new QLabel(tr("The last export made no part slots."), rows_);
        none->setFont(t.uiFont(t.sizeNormal()));
        none->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        rowsLayout_->addWidget(none);
        return;
    }

    auto* grid = new QWidget(rows_);
    auto* layout = new QGridLayout(grid);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setHorizontalSpacing(t.unit() * 3);
    layout->setVerticalSpacing(t.unit());
    layout->setColumnStretch(0, 3);
    layout->setColumnStretch(1, 4);

    int shown = 0;
    int matching = 0;
    int row = 0;
    for (const plynth::UsedPartSlot& slot : slots_) {
        const QString name = fromCore(slot.name);
        const auto found = labels_.find(slot.name);
        const QString label = found != labels_.end() && !found->second.empty() ? fromCore(found->second)
                                                                              : labelFromName(name);
        if (!filter_.isEmpty() && !name.contains(filter_, Qt::CaseInsensitive)
            && !label.contains(filter_, Qt::CaseInsensitive))
            continue;
        ++matching;
        if (!showAll_ && shown >= kFirstRows)
            continue;

        auto* nameLabel = new ElideLabel(name, grid);
        nameLabel->setFont(t.monoFont(t.sizeNormal()));
        nameLabel->setToolTip(plainToolTip(
            tr("%1: the slot name. Look for it in the engine's Details panel, under Materials.").arg(name)));
        auto* plain = new ElideLabel(label, grid);
        plain->setFont(t.uiFont(t.sizeNormal()));
        plain->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        plain->setToolTip(plainToolTip(label));
        auto* copy = new QPushButton(tr("Copy"), grid);
        copy->setFont(t.uiFont(t.sizeSmall()));
        copy->setToolTip(plainToolTip(tr("Copy the slot name %1 to the clipboard").arg(name)));
        const QPointer<QPushButton> guard(copy);
        connect(copy, &QPushButton::clicked, this, [guard, name]() {
            QGuiApplication::clipboard()->setText(name);
            if (!guard)
                return;
            guard->setText(tr("Copied"));
            QTimer::singleShot(1500, guard.data(), [guard]() {
                if (guard)
                    guard->setText(tr("Copy"));
            });
        });
        layout->addWidget(nameLabel, row, 0);
        layout->addWidget(plain, row, 1);
        layout->addWidget(copy, row, 2);
        ++row;
        ++shown;
    }
    rowsLayout_->addWidget(grid);

    if (matching == 0) {
        auto* none = new QLabel(tr("No slot matches."), rows_);
        none->setFont(t.uiFont(t.sizeNormal()));
        none->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        rowsLayout_->addWidget(none);
    } else if (matching > shown) {
        auto* more = new QPushButton(tr("Show all %1 slots").arg(matching), rows_);
        more->setFont(t.uiFont(t.sizeNormal()));
        more->setToolTip(tr("Show every slot of the last export"));
        connect(more, &QPushButton::clicked, this, [this]() {
            showAll_ = true;
            rebuild();
        });
        rowsLayout_->addWidget(more);
    }
}

}
