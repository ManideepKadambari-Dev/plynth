#pragma once

#include <plynth/core/PlanObjects.h>

#include <QList>
#include <QObject>
#include <QPointF>
#include <QString>

#include <optional>

namespace plynth::app {

// A stair and a deck are held by their ids. A roof section is held as "<floor id>:<index>", the index being its
// place in roofAreasOf for that floor. A canopy, a railing and a dormer are held by their ids. A site element (a
// fence, boundary wall, gate or site surface) is held by its id, and the ground plane by kGroundSelection. A
// slat screen and a cladding zone are held by their ids; the wall view shows the wall that holds it. A bay window is
// held by its id. A shell building is held by its id; its openings are edited in its Inspector group.
enum class SelectionKind { None, Point, Wall, Room, Opening, Item, Stair, RoofSection, Light, LightStrip, Canopy, Deck,
                           Railing, Dormer, Site, Cladding, SlatScreen, Column, Pergola, Awning, Band, LightWell,
                           BayWindow, FloorVoid, FixtureSet, Shell };

// The id Selection holds for the ground plane, which has no id of its own in the plan.
inline constexpr const char* kGroundSelection = "ground";

// One selected object.
struct SelectionEntry {
    SelectionKind kind = SelectionKind::None;
    QString id;

    bool operator==(const SelectionEntry&) const = default;
};

// The core kind of an app selection kind, empty for None, RoofSection and the ground; and back.
std::optional<plynth::ObjectKind> objectKindOf(SelectionKind kind);
SelectionKind selectionKindOf(plynth::ObjectKind kind);

// What the user has selected on the plan: one object or several (issue 304). It is app state, not plan data, and
// holds ids only. kind() and id() are the primary object, the last one picked, which the inspector groups and the
// wall view follow.
class Selection : public QObject {
    Q_OBJECT
public:
    explicit Selection(QObject* parent = nullptr) : QObject(parent) {}

    SelectionKind kind() const { return kind_; }
    const QString& id() const { return id_; }
    bool isEmpty() const { return kind_ == SelectionKind::None; }

    // Every selected object, the primary last. One entry for a single pick, none when empty.
    const QList<SelectionEntry>& entries() const { return entries_; }
    int count() const { return static_cast<int>(entries_.size()); }
    bool isMany() const { return entries_.size() > 1; }
    bool contains(SelectionKind kind, const QString& id) const;

    // Selects one object only, as before.
    void set(SelectionKind kind, const QString& id);
    // Selects these objects; the last becomes the primary. An empty list clears.
    void setMany(const QList<SelectionEntry>& entries);
    // Shift adds, Ctrl takes out. The last entry left becomes the primary.
    void add(const QList<SelectionEntry>& entries);
    void remove(const QList<SelectionEntry>& entries);
    void clear();

    // Where on the plan, in metres, the click was that picked the item. The wall view uses it to choose
    // the side of the wall it shows. Set it just before set(). Empty when the selection did not come from a click.
    void setClickAt(double x, double y) { clickAt_ = QPointF(x, y); }
    std::optional<QPointF> clickAt() const { return clickAt_; }

signals:
    void changed();

private:
    SelectionKind kind_ = SelectionKind::None;
    QString id_;
    QList<SelectionEntry> entries_;
    std::optional<QPointF> clickAt_;
};

}
