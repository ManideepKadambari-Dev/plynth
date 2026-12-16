#include "Selection.h"

namespace plynth::app {

namespace {

// Pairs of the app kind and the core kind, in the order of the app enum.
struct KindPair {
    SelectionKind app;
    plynth::ObjectKind core;
};

constexpr KindPair kKindPairs[] = {
    {SelectionKind::Point, plynth::ObjectKind::Point},
    {SelectionKind::Wall, plynth::ObjectKind::Wall},
    {SelectionKind::Room, plynth::ObjectKind::Room},
    {SelectionKind::Opening, plynth::ObjectKind::Opening},
    {SelectionKind::Item, plynth::ObjectKind::Item},
    {SelectionKind::Stair, plynth::ObjectKind::Stair},
    {SelectionKind::Light, plynth::ObjectKind::Light},
    {SelectionKind::LightStrip, plynth::ObjectKind::LightStrip},
    {SelectionKind::Canopy, plynth::ObjectKind::Canopy},
    {SelectionKind::Deck, plynth::ObjectKind::Deck},
    {SelectionKind::Railing, plynth::ObjectKind::Railing},
    {SelectionKind::Dormer, plynth::ObjectKind::Dormer},
    {SelectionKind::Site, plynth::ObjectKind::Site},
    {SelectionKind::Cladding, plynth::ObjectKind::Cladding},
    {SelectionKind::SlatScreen, plynth::ObjectKind::SlatScreen},
    {SelectionKind::Column, plynth::ObjectKind::Column},
    {SelectionKind::Pergola, plynth::ObjectKind::Pergola},
    {SelectionKind::Awning, plynth::ObjectKind::Awning},
    {SelectionKind::Band, plynth::ObjectKind::Band},
    {SelectionKind::LightWell, plynth::ObjectKind::LightWell},
    {SelectionKind::BayWindow, plynth::ObjectKind::BayWindow},
    {SelectionKind::FloorVoid, plynth::ObjectKind::FloorVoid},
    {SelectionKind::FixtureSet, plynth::ObjectKind::FixtureSet},
    {SelectionKind::Shell, plynth::ObjectKind::Shell},
};

}

// The core kind of an app selection kind. Empty for nothing, a roof section and anything with no core kind.
std::optional<plynth::ObjectKind> objectKindOf(SelectionKind kind)
{
    for (const KindPair& pair : kKindPairs) {
        if (pair.app == kind)
            return pair.core;
    }
    return std::nullopt;
}

// The app selection kind of a core kind.
SelectionKind selectionKindOf(plynth::ObjectKind kind)
{
    for (const KindPair& pair : kKindPairs) {
        if (pair.core == kind)
            return pair.app;
    }
    return SelectionKind::None;
}

// Says whether an object is among the selected ones.
bool Selection::contains(SelectionKind kind, const QString& id) const
{
    return entries_.contains(SelectionEntry{kind, id});
}

// Makes the primary the last entry, or nothing when none is left.
static void settle(const QList<SelectionEntry>& entries, SelectionKind& kind, QString& id)
{
    if (entries.isEmpty()) {
        kind = SelectionKind::None;
        id.clear();
        return;
    }
    kind = entries.last().kind;
    id = entries.last().id;
}

// Selects one item. Selecting nothing or an empty id clears the selection.
void Selection::set(SelectionKind kind, const QString& id)
{
    if (kind == SelectionKind::None || id.isEmpty()) {
        clear();
        return;
    }
    if (entries_.size() == 1 && kind == kind_ && id == id_)
        return;
    kind_ = kind;
    id_ = id;
    entries_ = {SelectionEntry{kind, id}};
    emit changed();
}

// Selects these objects, each once, the last as the primary.
void Selection::setMany(const QList<SelectionEntry>& entries)
{
    QList<SelectionEntry> clean;
    for (const SelectionEntry& entry : entries) {
        if (entry.kind != SelectionKind::None && !entry.id.isEmpty() && !clean.contains(entry))
            clean.append(entry);
    }
    if (clean.isEmpty()) {
        clear();
        return;
    }
    if (clean == entries_)
        return;
    entries_ = clean;
    settle(entries_, kind_, id_);
    emit changed();
}

// Adds objects to the selection. One already there becomes the primary.
void Selection::add(const QList<SelectionEntry>& entries)
{
    QList<SelectionEntry> next = entries_;
    for (const SelectionEntry& entry : entries) {
        if (entry.kind == SelectionKind::None || entry.id.isEmpty())
            continue;
        next.removeAll(entry);
        next.append(entry);
    }
    if (next == entries_)
        return;
    entries_ = next;
    settle(entries_, kind_, id_);
    emit changed();
}

// Takes objects out of the selection.
void Selection::remove(const QList<SelectionEntry>& entries)
{
    QList<SelectionEntry> next = entries_;
    for (const SelectionEntry& entry : entries)
        next.removeAll(entry);
    if (next == entries_)
        return;
    entries_ = next;
    if (entries_.isEmpty()) {
        clear();
        return;
    }
    settle(entries_, kind_, id_);
    emit changed();
}

// Drops the selection.
void Selection::clear()
{
    if (kind_ == SelectionKind::None)
        return;
    kind_ = SelectionKind::None;
    id_.clear();
    entries_.clear();
    clickAt_.reset();
    emit changed();
}

}
