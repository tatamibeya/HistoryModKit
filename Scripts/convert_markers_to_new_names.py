# -*- coding: utf-8 -*-
"""
History MOD Kit, addendum 36 (2026-12-10): convert the open level's markers to the new names.

How to run (in the kit's editor, with your level open):
  - Tools > Execute Python Script... (Japanese UI: ツール > Pythonスクリプトを実行...) and pick this file, or
  - Output Log: switch "Cmd" to "Python" and type:  py "<full path of this file>"

What it does, in one step you can undo with Ctrl+Z (until you close the editor):
  1. Town/castle battlefield only: every History Army Spawn Marker with Side = Defending is replaced by a
     History Army Defence Wall Spawn Marker at the same place, facing, scale, size (Half Extent) and outliner folder.
     (Field and village battlefields are left as they are: a village keeps its defending army spawn.)
  2. Markers that stand on the ground (army spawns, defence spawns, archer points) get their pivot on the ground:
     - when there is a floor from 50 cm above the old pivot down to 5 m below the old box bottom, the pivot goes onto the
       nearest such floor (an archer point whose pivot was already on the wall walk stays there; a box that floated above
       the floor comes down onto it - 12/10, it was 50 cm below the box bottom before);
     - otherwise the pivot goes to the old box bottom (the box stays where it was): half the box height down for a spawn,
       the box height (100 cm) down for an archer point.
     The wall spawns of step 1 go onto the floor the same way.
     Each marker remembers this (a hidden flag), so running the script again never moves it twice.
  3. Every marker gets the new outliner name (rules below).
  4. The level is saved.
Running it again changes nothing (0 replaced, 0 renamed, 0 moved).

Outliner names (History taken off the class name, then role, number from 01, direction):
  ArmySpawnMarker_Attack_01_West / ArmySpawnMarker_Defence_01 (village) / ArmySpawnMarker_01 (field)
  ArmyDefenceWallSpawnMarker_01_North / ArmyDefenceSpawnMarker_01 / ArmyDefenceTankSpawnMarker_01
  ArcherPointMarker_Wall_01 / GateMarker_CityGate_North / GateMarker_ResistanceBase_01 / DuelMarker_01
  KillZMarker / BattleBoundsMarker / BattlementCollision_01 / RoadNavSpline_01
  SpotMarker_<SpotID> / WorldBoundsMarker / WorldFeatureMarker_<FeatureID>
Directions on a battlefield (the kit's town template): North = +Y, South = -Y, East = +X, West = -X.
  - an attacking army spawn is named after the side it comes from (the opposite of its arrow: it faces the town),
  - a wall spawn and a city gate after the way their arrow points (out of the town).
Numbers follow the current outliner names in natural order, so a second run keeps them.
"""
import re
import unreal

M = "/Script/HistoryModMarkers."


def cls(name):
    c = unreal.load_class(None, M + name)
    if c is None:
        raise RuntimeError("Class %s was not found. Use a kit that has the new marker classes (addendum 36)." % name)
    return c


eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)

C_ARMY = cls("HistoryArmySpawnMarker")
C_WALL = cls("HistoryArmyDefenceWallSpawnMarker")
C_BOUNDS = cls("HistoryBattleBoundsMarker")
C_GATE = cls("HistoryGateMarker")

# Class name -> outliner base name (History taken off). Only these classes are renamed.
BASE = {
    "HistoryArmySpawnMarker": "ArmySpawnMarker",
    "HistoryArmyDefenceWallSpawnMarker": "ArmyDefenceWallSpawnMarker",
    "HistoryArmyDefenceSpawnMarker": "ArmyDefenceSpawnMarker",
    "HistoryArmyDefenceTankSpawnMarker": "ArmyDefenceTankSpawnMarker",
    "HistoryArcherPointMarker": "ArcherPointMarker",
    "HistoryGateMarker": "GateMarker",
    "HistoryDuelMarker": "DuelMarker",
    "HistoryKillZMarker": "KillZMarker",
    "HistoryBattleBoundsMarker": "BattleBoundsMarker",
    "HistoryBattlementCollision": "BattlementCollision",
    "HistoryRoadNavSpline": "RoadNavSpline",
    "HistorySpotMarker": "SpotMarker",
    "HistoryWorldBoundsMarker": "WorldBoundsMarker",
    "HistoryWorldFeatureMarker": "WorldFeatureMarker",
    "HistoryWorldStartMarker": "WorldStartMarker",
}
GROUND = ("HistoryArmySpawnMarker", "HistoryArmyDefenceWallSpawnMarker", "HistoryArmyDefenceSpawnMarker",
          "HistoryArmyDefenceTankSpawnMarker", "HistoryArcherPointMarker")
SINGLE = ("KillZMarker", "BattleBoundsMarker", "WorldBoundsMarker", "WorldStartMarker")


def natural_key(s):
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", s)]


def enum_is(value, name):
    return name in str(value).upper()


def direction(vec):
    """4 directions of a horizontal vector: North = +Y, East = +X (the kit's battlefield templates)."""
    if abs(vec.x) >= abs(vec.y):
        return "East" if vec.x > 0 else "West"
    return "North" if vec.y > 0 else "South"


def forward(a):
    return a.get_actor_forward_vector()


def level_markers():
    out = []
    for a in eas.get_all_level_actors():
        if a is None:
            continue
        if a.get_class().get_name() in BASE:
            out.append(a)
    return out


actors = level_markers()
bounds = [a for a in actors if a.get_class() == C_BOUNDS]
bf_type = str(bounds[0].get_editor_property("battlefield_type")).upper() if bounds else ""
is_spot = "SPOT" in bf_type
is_village = "VILLAGE" in bf_type
is_field = bool(bounds) and not is_spot and not is_village

converted = 0
renamed = 0
with unreal.ScopedEditorTransaction("Convert markers to the new names (addendum 36)"):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    markers_now = level_markers()

    def floor_between(x, y, top, bottom):
        hit = unreal.SystemLibrary.line_trace_single(world, unreal.Vector(x, y, top), unreal.Vector(x, y, bottom),
                                                     unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, markers_now,
                                                     unreal.DrawDebugTrace.NONE, True)
        if isinstance(hit, tuple):
            hit = hit[0] if hit and hit[0] else None
        if not hit:
            return None
        t = hit.to_tuple()
        return t[4].z if t[0] else None  # (blocking_hit, initial_overlap, time, distance, location, ...)

    FLOOR_BELOW = 500.0  # 12/10: look for the floor down to 5 m below the old box bottom (a floating box comes down)

    # 1. Town/castle: defending army spawns -> wall spawns.
    sort_label = {}  # actor -> label used for numbering (a replaced spawn keeps its old label's place)
    if is_spot:
        for a in list(actors):
            if a.get_class() != C_ARMY or not enum_is(a.get_editor_property("side"), "DEFENDING"):
                continue
            loc = a.get_actor_location()
            if not a.is_pivot_on_ground():
                # The new marker stands with its pivot on the ground: on the floor under the old box, else its bottom.
                drop = a.get_editor_property("half_extent").z * abs(a.get_actor_scale3d().z)
                f = floor_between(loc.x, loc.y, loc.z + 50.0, loc.z - drop - FLOOR_BELOW)
                loc = unreal.Vector(loc.x, loc.y, f if f is not None else loc.z - drop)
            new = eas.spawn_actor_from_class(C_WALL, loc, a.get_actor_rotation())
            new.set_actor_scale3d(a.get_actor_scale3d())
            new.set_editor_property("half_extent", a.get_editor_property("half_extent"))
            new.set_folder_path(a.get_folder_path())
            old_label = a.get_actor_label()
            new.set_actor_label(old_label + "__converted")
            sort_label[new.get_path_name()] = old_label
            eas.destroy_actor(a)
            converted += 1
        actors = level_markers()

    # 2. Pivot on the ground (addendum 36 H). A marker placed with the new kit or moved before already has the flag.
    moved = 0
    markers_now[:] = level_markers()  # the traces ignore every marker, the new wall spawns too
    for a in actors:
        cname = a.get_class().get_name()
        if cname not in GROUND or a.is_pivot_on_ground():
            continue
        p = a.get_actor_location()
        sz = abs(a.get_actor_scale3d().z)
        drop = 100.0 * sz if cname == "HistoryArcherPointMarker" else a.get_editor_property("half_extent").z * sz
        floor = floor_between(p.x, p.y, p.z + 50.0, p.z - drop - FLOOR_BELOW)
        if a.move_pivot_to_ground():
            if floor is not None:
                a.set_actor_location(unreal.Vector(p.x, p.y, floor), False, False)
            moved += 1

    # 3. New outliner names.
    def role_and_dir(a):
        """(group key without number, direction or '', numbered?)"""
        cname = a.get_class().get_name()
        base = BASE[cname]
        if cname == "HistoryArmySpawnMarker":
            if is_field or not bounds:
                return base, "", True
            if enum_is(a.get_editor_property("side"), "ATTACKING"):
                f = forward(a)
                return base + "_Attack", direction(unreal.Vector(-f.x, -f.y, 0.0)), True
            return base + "_Defence", "", True
        if cname == "HistoryArmyDefenceWallSpawnMarker":
            return base, direction(forward(a)), True
        if cname == "HistoryArcherPointMarker":
            return base + "_Wall", "", True
        if cname == "HistoryGateMarker":
            if enum_is(a.get_editor_property("gate_kind"), "RESISTANCE"):
                return base + "_ResistanceBase", "", True
            return base + "_CityGate", direction(forward(a)), False
        if cname == "HistorySpotMarker":
            sid = str(a.get_editor_property("spot_id"))
            return base + ("_" + sid if sid and sid != "None" else ""), "", False
        if cname == "HistoryWorldFeatureMarker":
            fid = str(a.get_editor_property("feature_id"))
            return base + ("_" + fid if fid and fid != "None" else ""), "", False
        if base in SINGLE:
            return base, "", False
        return base, "", True

    groups = {}
    for a in actors:
        key, d, numbered = role_and_dir(a)
        groups.setdefault(key, []).append((a, d, numbered))

    new_labels = {}
    for key, items in groups.items():
        items.sort(key=lambda t: natural_key(sort_label.get(t[0].get_path_name(), t[0].get_actor_label())))
        if items[0][2]:
            for n, (a, d, _) in enumerate(items, 1):
                new_labels[a.get_path_name()] = (a, "%s_%02d%s" % (key, n, "_" + d if d else ""))
        else:
            # Not numbered (city gates by direction, single markers, spots / features by ID): a number only for repeats.
            seen = {}
            for a, d, _ in items:
                name = key + ("_" + d if d else "")
                seen[name] = seen.get(name, 0) + 1
                if seen[name] > 1:
                    name = "%s_%02d" % (name, seen[name])
                new_labels[a.get_path_name()] = (a, name)

    for a, label in new_labels.values():
        if a.get_actor_label() != label:
            a.set_actor_label(label)
            renamed += 1

saved = les.save_current_level()
msg = "置き換え %d 個 / 名前の付け直し %d 個 / ピボットを地面へ %d 個 / %s" % (converted, renamed, moved, "保存しました" if saved else "保存できませんでした")
unreal.log(msg)
unreal.log("Markers: %d replaced / %d renamed / %d pivots moved to the ground / %s" % (converted, renamed, moved, "level saved" if saved else "level NOT saved"))
