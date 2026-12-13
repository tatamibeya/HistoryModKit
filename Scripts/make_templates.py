# Builds the kit's host maps and template levels (run once by the kit maintainer, results are committed to the kit).
#   UnrealEditor History_Game.uproject -ExecutePythonScript="<kit>/Scripts/make_templates.py" -RenderOffscreen -unattended
# Host maps (/HistoryModKit/Maps/KitHost_*) hold the environment (sun, sky, fog, cloud) and the only RecastNavMesh.
# Template levels (/HistoryModKit/Templates/*) are what authors copy into /<Mod>/Maps/ and open directly (addendum 22: the host
# maps are internal now, used hidden by "Bake Navmesh", the batch checks and PackageMod; authors never open them).
# Uses only engine content and the kit's own marker classes (no game / Fab assets).
import unreal

eal = unreal.EditorAssetLibrary
els = unreal.EditorLoadingAndSavingUtils
ell = unreal.EditorLevelLibrary
eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()

settings = unreal.get_default_object(unreal.HistoryModKitSettings)
GROUND_Z = settings.get_editor_property("slot_ground_z")
# Authors build at the origin. PackageMod moves the level at package time (battlefield -> SlotCenter, continent -> beyond
# ContinentMaxX) and rebakes the navmesh there, so the templates and host maps are centred on (0, 0, SlotGroundZ).
C = unreal.Vector(0.0, 0.0, GROUND_Z)

NAV_SETTINGS = {"tile_size_uu": 3990.0, "fixed_tile_pool_size": True, "tile_pool_size": 65536}

PLANE = "/Engine/BasicShapes/Plane.Plane"
CUBE = "/Engine/BasicShapes/Cube.Cube"


def log(msg):
    unreal.log("KITTEMPLATE " + msg)


def new_world(path):
    if eal.does_asset_exist(path):
        # Never delete the map that is open (the editor may start in a host map): deleting it asserts in the engine.
        els.new_blank_map(False)
        eal.delete_asset(path)
    folder, name = path.rsplit("/", 1)
    tools.create_asset(name, folder, unreal.World, unreal.WorldFactory())
    eal.save_asset(path)


def v(x, y, z=0.0):
    return unreal.Vector(C.x + x, C.y + y, C.z + z)


def spawn(cls, loc, yaw=0.0):
    return eas.spawn_actor_from_class(cls, loc, unreal.Rotator(0.0, 0.0, yaw))  # Rotator(roll, pitch, yaw)


GRID = "/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"  # engine material, referenced (not copied) (B1)
SPAWN_Z = 300.0  # spawn markers float about 3 m above their floor (B10): the base traces down from 5 m above to find the ground


def mesh(path, loc, scale, yaw=0.0, label=None, material=None):
    a = eas.spawn_actor_from_object(unreal.load_asset(path), loc, unreal.Rotator(0.0, 0.0, yaw))
    a.set_actor_scale3d(scale)
    comp = a.get_component_by_class(unreal.StaticMeshComponent)
    comp.set_collision_profile_name("BlockAll")
    if material:
        comp.set_material(0, unreal.load_asset(material))
    if label:
        a.set_actor_label(label)
    return a


MERLON_LEN, MERLON_T, MERLON_H = 100.0, 30.0, 160.0  # base game merlon (Battle_CityWall001 BoxTopSmall: 100 x 30 cm, top 1.6 m above the walk)
MERLON_STEP = 220.0      # centre to centre (gap about 120 cm, where the archers stand)
BOX_BELOW_WALK = 100.0   # the base's merlon boxes reach 1 m below the wall walk


def merlon(loc, along_y, label):
    """Visible merlon: a placeholder cube WITHOUT collision (addendum 23: the collision is the History Battlement Collision box)."""
    scale = unreal.Vector(MERLON_T / 100, MERLON_LEN / 100, MERLON_H / 100) if along_y else unreal.Vector(MERLON_LEN / 100, MERLON_T / 100, MERLON_H / 100)
    a = mesh(CUBE, loc, scale, label=label)
    comp = a.get_component_by_class(unreal.StaticMeshComponent)
    comp.set_collision_profile_name("NoCollision")
    comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    a.set_folder_path("Battlements")
    return a


def battlement_box(loc, along_y, label):
    """History Battlement Collision over a merlon (the base game's BoxTopSmall: arrows pass, soldiers and cannon balls are blocked)."""
    b = spawn(unreal.HistoryBattlementCollision, loc, 90.0 if along_y else 0.0)  # box X = along the wall
    b.set_editor_property("half_extent", unreal.Vector(MERLON_LEN / 2, MERLON_T / 2, (MERLON_H + BOX_BELOW_WALK) / 2))
    b.set_actor_label(label)
    b.set_folder_path("Battlements")
    return b


def merlons(n, fixed, a0, a1, along_y, outer):
    """Merlons on the outer edge of a wall piece from a0 to a1 (along Y if along_y, else along X); returns the gap centres."""
    length = a1 - a0
    count = max(1, int((length - MERLON_LEN) // MERLON_STEP) + 1)
    first = a0 + (length - (count - 1) * MERLON_STEP) / 2
    edge = fixed + outer * (WALL_T - MERLON_T) / 2
    z = WALL_H - BOX_BELOW_WALK + (MERLON_H + BOX_BELOW_WALK) / 2
    centres = [first + k * MERLON_STEP for k in range(count)]
    for k, c in enumerate(centres):
        p = (edge, c) if along_y else (c, edge)
        merlon(v(p[0], p[1], WALL_H + MERLON_H / 2), along_y, "Merlon_%02d_%02d (no collision)" % (n, k + 1))
        battlement_box(v(p[0], p[1], z), along_y, "Battlement_%02d_%02d" % (n, k + 1))
    return [(centres[k] + centres[k + 1]) / 2 for k in range(count - 1)]


def arrow_channel():
    """GameTraceChannel3 (ArrowGunBullet in Config/DefaultEngine.ini). Python names it after the project's channel name."""
    names = [n for n in dir(unreal.CollisionChannel) if n.isupper()]
    for want in ("ECC_GAME_TRACE_CHANNEL3", "ARROW_GUN_BULLET", "ARROWGUNBULLET"):
        for n in names:
            if n == want or n.endswith(want):
                return getattr(unreal.CollisionChannel, n)
    raise RuntimeError("no ArrowGunBullet channel in unreal.CollisionChannel: %s" % names)


def named(actor, label):
    actor.set_actor_label(label)
    return actor


def host(path, nav_name):
    new_world(path)
    world = els.load_map(path)
    sun = spawn(unreal.DirectionalLight, v(0, 0, 5000))
    sun.set_actor_rotation(unreal.Rotator(0.0, -45.0, 30.0), False)
    sun.light_component.set_editor_property("atmosphere_sun_light", True)
    spawn(unreal.SkyAtmosphere, v(0, 0, 0))
    sky = spawn(unreal.SkyLight, v(0, 0, 1000))
    sky.light_component.set_editor_property("real_time_capture", True)
    spawn(unreal.ExponentialHeightFog, v(0, 0, 0))
    spawn(unreal.VolumetricCloud, v(0, 0, 0))
    nav = spawn(unreal.RecastNavMesh, v(0, 0, 0))
    nav.set_actor_label(nav_name)
    # Same values as Config/DefaultEngine.ini [/Script/NavigationSystem.RecastNavMesh], written into the host explicitly
    # so the map keeps them even if the ini changes: ~40 m tiles fit about 100 km2 of flat continent in the pool.
    for prop, value in NAV_SETTINGS.items():
        nav.set_editor_property(prop, value)
    # The navigation system deletes every RecastNavMesh of a world that has no NavMeshBoundsVolume when the map loads
    # (UNavigationSystemV1::OnWorldInitDone, IsThereAnywhereToBuildNavigation). The author's bounds live in the sublevel,
    # so the host keeps one tiny volume 1000 m below the origin, where nothing is ever built.
    keep = spawn(unreal.NavMeshBoundsVolume, v(0, 0, -100000))
    keep.set_actor_label("KitNavKeepAlive (do not move or delete)")
    # save_current_level() returns False in a -RenderOffscreen run and writes nothing: save the world explicitly.
    if not els.save_map(world, path):
        raise RuntimeError("could not save " + path)
    log("host %s nav %s" % (path, {k: nav.get_editor_property(k) for k in NAV_SETTINGS}))


def detach(streaming):
    # Templates are saved on their own; the host map is never saved here, so it ships without sublevels.
    unreal.EditorLevelUtils.remove_level_from_world(streaming.get_loaded_level())


def add_sublevel(host_path, level_path):
    world = els.load_map(host_path)
    streaming = unreal.EditorLevelUtils.add_level_to_world(world, level_path, unreal.LevelStreamingAlwaysLoaded)
    unreal.EditorLevelUtils.make_level_current(streaming)
    return world, streaming


# Walled town (town / castle template, B7/B8/B9, addendum 23): a square ring of grey placeholder walls around the town centre,
# two city gates in the gaps of the front wall (facing the attackers at -X), merlons on the outer edge (visible cubes without
# collision + History Battlement Collision boxes, as the base game), archer points in the gaps between merlons. Sizes in cm, relative to the template centre.
TOWN_X = 6000.0          # town centre
RING = 3000.0            # half size of the ring (wall centre lines)
WALL_T, WALL_H = 400.0, 800.0
GATE_HALF_W = 281.0      # base gate damage box: 280.48 cm half width along the wall (HistoryMarkerConstants::GateDamageBaseHalf)


GAPS = {}  # wall line -> gap centres between merlons (archers stand there)


def wall_x(x, y0, y1, n, outer):
    """Wall piece along Y at X = x from y0 to y1, merlons on the outer side (outer = -1: toward -X)."""
    mesh(CUBE, v(x, (y0 + y1) / 2, WALL_H / 2), unreal.Vector(WALL_T / 100, (y1 - y0) / 100, WALL_H / 100), label="Wall_%02d (placeholder)" % n)
    GAPS.setdefault(("x", x), []).extend(merlons(n, x, y0, y1, True, outer))


def wall_y(y, x0, x1, n, outer):
    mesh(CUBE, v((x0 + x1) / 2, y, WALL_H / 2), unreal.Vector((x1 - x0) / 100, WALL_T / 100, WALL_H / 100), label="Wall_%02d (placeholder)" % n)
    GAPS.setdefault(("y", y), []).extend(merlons(n, y, x0, x1, False, outer))


# The base game's archers stand in the gap between two merlons, 20 to 65 cm inside the merlons' inner face (C5).
ARCHER_INSIDE = 45.0


def archer_spot(line, want, outer):
    """Gap centre nearest `want` on a wall line, and the archer's distance from the wall centre line toward the outside."""
    gap = min(GAPS[line], key=lambda g: abs(g - want))
    return gap, outer * (WALL_T / 2 - MERLON_T - ARCHER_INSIDE)


def walled_town():
    """Addendum 24: like the base game's town battlefield (Spot01: attackers spawn all around the town, the 2 city gates are
    in two different walls, defenders stand on the walls facing out). Attackers come from the 4 sides and face the town;
    the city gates are in the north (+Y) and south (-Y) walls; a defender on each wall faces the attackers of that side."""
    GAPS.clear()
    front, back = TOWN_X - RING, TOWN_X + RING
    e = RING + WALL_T / 2  # outer edge of the side walls
    x0, x1 = front + WALL_T / 2, back - WALL_T / 2  # side walls run between the front and back walls
    wall_x(front, -e, e, 1, -1)
    wall_x(back, -e, e, 2, 1)
    # North and south walls in two pieces with a gap of exactly one gate's width at the town's middle.
    wall_y(-RING, x0, TOWN_X - GATE_HALF_W, 3, -1)
    wall_y(-RING, TOWN_X + GATE_HALF_W, x1, 4, -1)
    wall_y(RING, x0, TOWN_X - GATE_HALF_W, 5, 1)
    wall_y(RING, TOWN_X + GATE_HALF_W, x1, 6, 1)
    # City gates: forward (+X, green arrow) points out of the town toward the attackers (B7). They stand at the outer face of
    # the gap, so their attack points (1.5 m in front) are outside the wall.
    for label, y, yaw in (("Gate_North", RING + WALL_T / 2 - 40.0, 90.0), ("Gate_South", -RING - WALL_T / 2 + 40.0, -90.0)):
        g = named(spawn(unreal.HistoryGateMarker, v(TOWN_X, y), yaw), label)
        g.set_editor_property("gate_kind", unreal.HistoryGateKind.CITY_GATE)
    # Attackers on the 4 sides, each facing the town (base: 6 attacker spawns around the town; reinforcements appear at the
    # attacker spawn nearest to the side they come from). Order 0 = west, the main approach.
    for k, (label, x, y, yaw) in enumerate((("AttackerSpawn_01_West", -9000.0, 0.0, 0.0), ("AttackerSpawn_02_North", TOWN_X, 12000.0, -90.0),
                                            ("AttackerSpawn_03_South", TOWN_X, -12000.0, 90.0), ("AttackerSpawn_04_East", 12500.0, 0.0, 180.0))):
        a = named(spawn(unreal.HistoryArmySpawnMarker, v(x, y, SPAWN_Z), yaw), label)
        a.set_editor_property("side", unreal.HistoryBattleSide.ATTACKING)
        a.set_editor_property("order", k)
    # Defenders on the walls (archers etc. spawn here; base: the Attacked spawns on the walls), 3 m above the wall walk, each
    # facing the attackers of its side.
    for k, (label, x, y, yaw) in enumerate((("DefenderSpawn_01_West", front, 0.0, 180.0), ("DefenderSpawn_02_North", TOWN_X - 1500.0, RING, 90.0),
                                            ("DefenderSpawn_03_South", TOWN_X - 1500.0, -RING, -90.0), ("DefenderSpawn_04_East", back, 0.0, 0.0))):
        d = named(spawn(unreal.HistoryArmySpawnMarker, v(x, y, WALL_H + SPAWN_Z), yaw), label)
        d.set_editor_property("side", unreal.HistoryBattleSide.DEFENDING)
        d.set_editor_property("order", k)
        d.set_editor_property("half_extent", unreal.Vector(100.0, 1000.0, 100.0))
    # Archer points along the wall top (base: about 100 ArcherySpot actors along its walls, C3), each in a gap between merlons,
    # 45 cm inside them like the base game (addendum 23). Section 0 = west (front), 1 = south, 2 = north.
    n = 0
    rows = [(0, ("x", front), y, -1, 180.0) for y in (-2800, -2400, -2000, -1000, -500, 0, 500, 1000, 2000, 2400, 2800)]
    rows += [(1, ("y", -RING), x, -1, -90.0) for x in (4000, 5300, 6700, 8000)]
    rows += [(2, ("y", RING), x, 1, 90.0) for x in (4000, 5300, 6700, 8000)]
    for section, line, want, outer, yaw in rows:
        n += 1
        gap, out = archer_spot(line, want, outer)
        x, y = (line[1] + out, gap) if line[0] == "x" else (gap, line[1] + out)
        ap = named(spawn(unreal.HistoryArcherPointMarker, v(x, y, WALL_H), yaw), "ArcherPoint_Wall_%02d" % n)
        ap.set_editor_property("wall_section", section)
    # Defending cavalry / infantry inside the town; defending tanks / airships outside the wall (C4: base "城壁外").
    named(spawn(unreal.HistoryArmyDefenceSpawnMarker, v(TOWN_X + 500, -1200, SPAWN_Z)), "DefenceGarrison_01")
    named(spawn(unreal.HistoryArmyDefenceTankSpawnMarker, v(front - 1800, 0, SPAWN_Z), 180.0), "DefenceTank_01")
    r = named(spawn(unreal.HistoryGateMarker, v(TOWN_X + 1500, 0), 180.0), "ResistanceBase_01")
    r.set_editor_property("gate_kind", unreal.HistoryGateKind.RESISTANCE_BASE)


def battlefield(path, kind):
    new_world(path)
    world, streaming = add_sublevel("/HistoryModKit/Maps/KitHost_Battlefield", path)
    mesh(PLANE, v(0, 0, 0), unreal.Vector(300.0, 300.0, 1.0), label="Ground (replace with your terrain)", material=GRID)
    b = named(spawn(unreal.HistoryBattleBoundsMarker, v(0, 0, 1000)), "BattleBounds")
    b.set_editor_property("battlefield_type", kind)
    b.set_editor_property("half_extent", unreal.Vector(14000.0, 14000.0, 4000.0))
    named(spawn(unreal.HistoryKillZMarker, v(0, 0, -3500)), "KillZ")  # below the bounds bottom (1000 - 4000)
    named(spawn(unreal.HistoryDuelMarker, v(0, 0, 0)), "Duel_01")
    nb = named(spawn(unreal.NavMeshBoundsVolume, v(0, 0, 1000)), "NavMeshBounds")
    nb.set_actor_scale3d(unreal.Vector(140.0, 140.0, 40.0))
    if kind == unreal.HistoryBattlefieldType.FIELD:
        # One kind of army spawn (B14): the base picks one at random and an opposing one facing it. Side / Order are
        # filled from facing when the level is saved (the game's loader still reads them).
        n = 0
        for x, yaw in ((-8000.0, 0.0), (8000.0, 180.0)):
            for y in (-2500.0, 2500.0):
                n += 1
                named(spawn(unreal.HistoryArmySpawnMarker, v(x, y, SPAWN_Z), yaw), "ArmySpawn_%02d" % n)
    elif kind == unreal.HistoryBattlefieldType.SPOT:
        walled_town()
    else:
        a = named(spawn(unreal.HistoryArmySpawnMarker, v(-9000, 0, SPAWN_Z), 0.0), "AttackerSpawn_01")
        a.set_editor_property("side", unreal.HistoryBattleSide.ATTACKING)
        # Village: no wall, one resistance base facing the attackers (B7).
        d = named(spawn(unreal.HistoryArmySpawnMarker, v(6000, 0, SPAWN_Z), 180.0), "DefenderSpawn_01")
        d.set_editor_property("side", unreal.HistoryBattleSide.DEFENDING)
        r = named(spawn(unreal.HistoryGateMarker, v(8000, 0), 180.0), "ResistanceBase_01")
        r.set_editor_property("gate_kind", unreal.HistoryGateKind.RESISTANCE_BASE)
    if not eal.save_asset(path, False):
        raise RuntimeError("could not save " + path)
    detach(streaming)
    log("battlefield %s" % path)


def world_template(path):
    new_world(path)
    world, streaming = add_sublevel("/HistoryModKit/Maps/KitHost_World", path)
    mesh(PLANE, v(0, 0, 0), unreal.Vector(2000.0, 2000.0, 1.0), label="Ground (replace with your continent)", material=GRID)
    # Addendum 28 (decision 43A): no start marker (a new game starts at the player's spot).
    b = named(spawn(unreal.HistoryWorldBoundsMarker, v(0, 0, 0)), "WorldMapBounds")
    # The map area is square (decision 12/8): 2 km square, the same as the sample ground and the navmesh bounds.
    b.set_editor_property("map_half_size", 100000.0)
    b.set_editor_property("half_height", 20000.0)
    # Navmesh over a 2 km square around the sample spots (about 51 x 51 tiles of ~40 m). Authors widen it to cover their
    # walkable land; the check counts the tiles actually baked into the level against ContinentTileBudget.
    nb = named(spawn(unreal.NavMeshBoundsVolume, v(0, 0, 0)), "NavMeshBounds")
    nb.set_actor_scale3d(unreal.Vector(1000.0, 1000.0, 100.0))  # brush is 200 cm: 1000 -> 2 km
    spots = []
    # Addendum 32 (decision A): the marker is the entrance and the buildings stand on its +X side, so each sample spot turns its
    # entrance (-X) toward its connections: roads drawn spot to spot then end at the entrances (no WD-ROAD-IN-SPOT).
    for sid, x, y, st, yaw in (("SampleTown", 0, 0, unreal.HistorySpotType.CITY, 180.0), ("SampleCastle", 30000, 20000, unreal.HistorySpotType.FORT, 33.69),
                               ("SampleVillage", 30000, -20000, unreal.HistorySpotType.VILLAGE, -33.69)):
        s = named(spawn(unreal.HistorySpotMarker, v(x, y), yaw), "Spot_" + sid)
        s.set_editor_property("spot_id", sid)
        s.set_editor_property("spot_type", st)  # exported to DT_SpotList.json SpotType (B13)
        spots.append(s)
    spots[0].set_editor_property("connected_spots", [spots[1], spots[2]])
    spots[1].set_editor_property("connected_spots", [spots[0]])
    spots[2].set_editor_property("connected_spots", [spots[0]])
    f = named(spawn(unreal.HistoryWorldFeatureMarker, v(-10000, 15000)), "Feature_SampleDiscovery")
    f.set_editor_property("feature_id", "SampleDiscovery")
    if not eal.save_asset(path, False):
        raise RuntimeError("could not save " + path)
    detach(streaming)
    log("world %s" % path)


def main():
    only = os.environ.get("KITTEMPLATE_ONLY", "")  # e.g. "spot": rebuild only BF_Template_Spot (the others stay as they are)
    if only == "spot":
        battlefield("/HistoryModKit/Templates/BF_Template_Spot", unreal.HistoryBattlefieldType.SPOT)
        log("DONE")
        return
    host("/HistoryModKit/Maps/KitHost_Battlefield", "KitNavMesh")
    battlefield("/HistoryModKit/Templates/BF_Template_Field", unreal.HistoryBattlefieldType.FIELD)
    battlefield("/HistoryModKit/Templates/BF_Template_Spot", unreal.HistoryBattlefieldType.SPOT)
    battlefield("/HistoryModKit/Templates/BF_Template_Village", unreal.HistoryBattlefieldType.VILLAGE)
    host("/HistoryModKit/Maps/KitHost_World", "KitNavMesh")
    world_template("/HistoryModKit/Templates/W_Template_World")
    log("DONE")


import os
try:
    main()
except Exception:
    import traceback
    unreal.log_error("KITTEMPLATE FAILED " + traceback.format_exc())
finally:
    # Headless runs (batch / CI): close the editor when finished.
    if os.environ.get("HISTORYKIT_QUIT") == "1":
        unreal.SystemLibrary.quit_editor()
