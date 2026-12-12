from . import glass_rules, part_merge_rules

KIT_KIND = "kit"
INSTANCE_KIND = "instance"
INSTANCE_HULL = "plynth_instance_hull"


# Says whether a group without members takes the object by its kinds and ids filters (an empty list takes all).
def _filters_take(group, kind, plan_id):
    kinds = group.get("kinds") or []
    ids = group.get("ids") or []
    return (not kinds or kind in kinds) and (not ids or plan_id in ids)


# Says whether a group has no members, kinds or ids, so its filters would take every object.
def _takes_everything(group):
    return not group.get("members") and not group.get("kinds") and not group.get("ids")


# Says whether the kit replaces an object: its kind is in covers, it is not made from a catalog asset, the glass a
# kit piece gave the building or a copy of a placed kit piece and, when covers_ids limits the kind, its plan id is one
# of them.
def is_covered(obj, kind, covers, covers_ids):
    if kind not in covers or obj.get("plynth_asset") or obj.get(glass_rules.MARK) is not None \
            or obj.get(part_merge_rules.KIT_COPY_MARK):
        return False
    limit = (covers_ids or {}).get(kind)
    return limit is None or obj.get("plynth_id") in limit


# Returns the id of the group that takes one object, or None. The order is the one in Exporter.h: the exact
# member, the kind member (null id), the first group without members whose filters take it, the rest group.
# When some group has rest, a group with no members and no filters (a new group, or one emptied by moves) is
# passed over, so it takes nothing; without a rest group it takes everything, as the single export's group does.
def _group_of(groups, kind, plan_id):
    kind = glass_rules.group_kind(kind)
    has_rest = any(group.get("rest") for group in groups)
    for group in groups:
        if any(m["kind"] == kind and m["id"] == plan_id and plan_id is not None for m in group.get("members") or []):
            return group["id"]
    for group in groups:
        if any(m["kind"] == kind and m["id"] is None for m in group.get("members") or []):
            return group["id"]
    for group in groups:
        if has_rest and _takes_everything(group):
            continue
        if not group.get("members") and _filters_take(group, kind, plan_id):
            return group["id"]
    for group in groups:
        if group.get("rest"):
            return group["id"]
    return None


# Returns the id of the group that takes an object of this kind and plan id, or None. Used where a placement needs
# its group before the objects exist.
def group_of(groups, kind, plan_id):
    return _group_of(groups, kind, plan_id)


# Says whether an object stands apart from the groups: a kit piece or an instance mesh, or the collision mesh of
# an instance mesh. Such objects are never in a group, never joined and never split.
def is_standalone(obj):
    return obj.get("plynth_kind") in (KIT_KIND, INSTANCE_KIND) or bool(obj.get(INSTANCE_HULL))


# Sorts building objects into groups. meshes are the building meshes, collision the collision meshes. Returns
# (objects by group id, objects no group takes). Every group id is a key, an empty list when it got nothing. A
# collision mesh goes with the object it belongs to; one with no such object goes where the objects of no kind
# would go. Objects of kind "kit" or "instance", and the collision of an instance mesh, are left out of both
# answers. covers are the kinds the kit pieces replace: their objects and the collision of those objects are left
# out of both answers too, so no group file holds them.
def assign(groups, meshes, collision=(), covers=(), covers_ids=None):
    found = {group["id"]: [] for group in groups}
    unassigned = []
    owner = {}
    covered = set()
    for obj in meshes:
        kind = obj.get("plynth_kind")
        if is_standalone(obj):
            continue
        if is_covered(obj, kind, covers, covers_ids):
            covered.add(obj.name)
            continue
        target = _group_of(groups, kind, obj.get("plynth_id") or None)
        owner[obj.name] = target
        if target is None:
            unassigned.append(obj)
        else:
            found[target].append(obj)
    for obj in collision:
        if is_standalone(obj):
            continue
        name = obj.get("plynth_collision_for")
        if name in covered:
            continue
        target = owner[name] if name in owner else _group_of(groups, None, None)
        if name in owner and target is None:
            continue
        if target is None:
            unassigned.append(obj)
        else:
            found[target].append(obj)
    for objects in found.values():
        objects.sort(key=lambda o: o.name)
    return found, unassigned
