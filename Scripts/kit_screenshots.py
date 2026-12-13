# Maintainer helper (addendum 21 B18, addendum 22): high-resolution viewport screenshots of the kit's templates and markers.
#   Tools/RunKitEditor.ps1 -Script K:/HistoryModKit/Scripts/kit_screenshots.py -Log screenshots   (run without -RenderOffscreen
#   if the files come out empty: the level viewport must draw).
# env KITSHOT_SET = direct (default) | templates | all.
#   templates: the kit's templates inside the internal host map (addendum 21). Output <kit>/Saved/Screenshots_fb21/<name>.png
#   direct: addendum 22. MOD levels opened directly, the way authors work now (the kit's transient sky / sun / navmesh), the
#     spot markers up close, and the New MOD window. Uses the self-test levels (run kit_e2e_test.py parts world + direct first).
#     Output <kit>/Saved/Screenshots_fb22/<name>.png
# Nothing is saved; the camera is set on the level viewport and HighResShot writes the file.
import os
import unreal

els = unreal.EditorLoadingAndSavingUtils
KIT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(KIT, "Saved", "Screenshots_fb21").replace("\\", "/")
OUT22 = os.path.join(KIT, "Saved", "Screenshots_fb22").replace("\\", "/")
SET = os.environ.get("KITSHOT_SET", "direct")
RES = os.environ.get("KITSHOT_RES", "2560x1440")
settings = unreal.get_default_object(unreal.HistoryModKitSettings)
GZ = settings.get_editor_property("slot_ground_z")

BF_HOST = "/HistoryModKit/Maps/KitHost_Battlefield"
W_HOST = "/HistoryModKit/Maps/KitHost_World"

# (template, host, [(shot name, camera location, look-at point)]), relative to (0, 0, SlotGroundZ).
SHOTS = [
    ("/HistoryModKit/Templates/BF_Template_Field", BF_HOST, [
        ("field_top", (0, 0, 26000), (0, 1, 0)),
        ("field_oblique", (-16000, -11000, 8000), (0, 0, 0)),
        ("field_marker_spawn", (-11500, -6500, 2200), (-8000, -2500, 300)),
    ]),
    ("/HistoryModKit/Templates/BF_Template_Spot", BF_HOST, [
        ("town_top", (0, 0, 26000), (0, 1, 0)),
        ("town_oblique", (-16000, -11000, 8000), (2000, 0, 0)),
        ("town_walls_top", (6000, 0, 11000), (6000, 1, 0)),
        ("town_walls_oblique", (-1500, -7500, 4500), (5000, 0, 600)),
        ("town_marker_gate", (1200, -3200, 1600), (2840, -1500, 300)),
        ("town_marker_archers", (2000, 1800, 2200), (3000, 0, 800)),
    ]),
    ("/HistoryModKit/Templates/BF_Template_Village", BF_HOST, [
        ("village_top", (0, 0, 26000), (0, 1, 0)),
        ("village_oblique", (-16000, -11000, 8000), (0, 0, 0)),
        ("village_marker_base", (5500, -2500, 1500), (8000, 0, 200)),
    ]),
    ("/HistoryModKit/Templates/W_Template_World", W_HOST, [
        ("continent_top", (5000, 0, 140000), (5000, 1, 0)),
        ("continent_oblique", (-45000, -55000, 40000), (10000, 0, 0)),
        ("continent_marker_spots", (-2000, -22000, 12000), (15000, 0, 0)),
    ]),
]


def log(msg):
    unreal.log("KITSHOT " + msg)


def vec(t):
    return unreal.Vector(t[0], t[1], GZ + t[2])


# (MOD level opened directly, [(shot name, camera, look-at)])
DIRECT = [
    ("/KitTest_Direct/Maps/BF_KitTestDirect", [
        ("direct_town_oblique", (-16000, -11000, 8000), (2000, 0, 0)),
        ("direct_town_walls", (-1500, -7500, 4500), (5000, 0, 600)),
    ]),
    ("/KitTest_World/Maps/W_KitTest", [
        ("direct_continent_oblique", (-45000, -55000, 40000), (10000, 0, 0)),
        ("direct_spots_close", (-6000, -9000, 6000), (12000, 0, 0)),
        ("direct_spot_town", (-4000, -4000, 3500), (0, 0, 500)),
    ]),
]


def shoot(out, name, cam, look):
    loc, target = vec(cam), vec(look)
    rot = unreal.MathLibrary.find_look_at_rotation(loc, target)
    unreal.EditorLevelLibrary.set_level_viewport_camera_info(loc, rot)
    for _ in range(30):
        yield
    path = "%s/%s.png" % (out, name)
    unreal.SystemLibrary.execute_console_command(None, 'HighResShot %s filename="%s"' % (RES, path))
    for _ in range(40):
        yield
    log("%s %s" % (name, "OK" if os.path.exists(path) else "MISSING"))
    if "spot" in name and out == OUT22:
        # HighResShot leaves out the editor's canvas text (SpotID / type): capture the viewport as Slate draws it too.
        vpath = "%s/%s_viewport.png" % (out, name)
        err = unreal.HistoryModKitLibrary.shoot_level_viewport(vpath)
        log("%s_viewport %s %s" % (name, "OK" if not err and os.path.exists(vpath) else "MISSING", err))


def steps():
    if SET in ("direct", "all"):
        yield from direct_steps()
    if SET in ("templates", "all"):
        yield from template_steps()
    log("DONE")


def direct_steps():
    os.makedirs(OUT22, exist_ok=True)
    lib = unreal.HistoryModKitLibrary
    for level, shots in DIRECT:
        if not unreal.EditorAssetLibrary.does_asset_exist(level):
            log("%s missing (run kit_e2e_test.py first)" % level)
            continue
        w = els.load_map(level)
        for _ in range(120):
            yield
        for l in lib.list_working_actors(w):
            log("   working: " + l)
        for name, cam, look in shots:
            yield from shoot(OUT22, name, cam, look)
    # The New MOD window (shown without blocking, a few frames to lay out, then captured and closed).
    if lib.open_new_mod_dialog_for_shot(2 | 4 | 16, "Author_HillField"):
        for _ in range(20):
            yield
        path = "%s/newmod_dialog.png" % OUT22
        err = lib.shoot_new_mod_dialog(path)
        log("newmod_dialog %s %s" % ("OK" if not err and os.path.exists(path) else "MISSING", err))
    els.new_blank_map(False)
    yield


def template_steps():
    os.makedirs(OUT, exist_ok=True)
    for template, host, shots in SHOTS:
        w = els.load_map(host)
        streaming = unreal.EditorLevelUtils.add_level_to_world(w, template, unreal.LevelStreamingAlwaysLoaded)
        unreal.EditorLevelUtils.make_level_current(streaming)
        for _ in range(60):
            yield
        for name, cam, look in shots:
            yield from shoot(OUT, name, cam, look)
        unreal.EditorLevelUtils.remove_level_from_world(streaming.get_loaded_level())
        yield  # the host is never saved (quit_editor in an unattended run does not ask)


gen = steps()
busy = [False]


def tick(dt):
    if busy[0]:
        return
    busy[0] = True
    try:
        next(gen)
    except StopIteration:
        unreal.unregister_slate_post_tick_callback(handle)
        if os.environ.get("HISTORYKIT_QUIT") == "1":
            unreal.SystemLibrary.quit_editor()
    except Exception:
        import traceback
        unreal.log_error("KITSHOT FAILED " + traceback.format_exc())
        unreal.unregister_slate_post_tick_callback(handle)
        if os.environ.get("HISTORYKIT_QUIT") == "1":
            unreal.SystemLibrary.quit_editor()
    finally:
        busy[0] = False


handle = unreal.register_slate_post_tick_callback(tick)
