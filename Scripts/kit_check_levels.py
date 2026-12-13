# Stage 2 in batch: loads each MOD level as a sublevel of the matching kit host map, waits for navigation, checks
# (and with MODKIT_EXPORT=1 also exports). Prints "KITCHECK ..." lines. Run by Tools/PackageMod.ps1:
#   UnrealEditor History_Game.uproject -ExecutePythonScript="<kit>/Scripts/kit_check_levels.py" -RenderOffscreen -unattended
#   env MODKIT_MOD=<ModName>, MODKIT_EXPORT=0|1, MODKIT_RESULT=<file for the error count>
import os
import unreal

MOD = os.environ.get("MODKIT_MOD", "")
EXPORT = os.environ.get("MODKIT_EXPORT", "0") == "1"
RESULT = os.environ.get("MODKIT_RESULT", "")
els = unreal.EditorLoadingAndSavingUtils
lib = unreal.HistoryModKitLibrary

state = {"levels": list(lib.list_mod_levels(MOD)), "i": -1, "ticks": 0, "errors": 0, "streaming": None}
unreal.log("KITCHECK INFO levels of %s: %s" % (MOD, state["levels"]))
if MOD:
    # Once per MOD: Battlefield.json rows whose level no longer exists (warning only).
    _e, _msgs = lib.check_battlefield_json(MOD)
    for _m in _msgs:
        unreal.log("KITCHECK %s" % _m)
    state["errors"] += _e


def finish():
    if state.get("done"):
        return
    state["done"] = True
    unreal.log("KITCHECK SUMMARY levels %s errors=%d" % (MOD, state["errors"]))
    if RESULT:
        with open(RESULT, "w") as f:
            f.write(str(state["errors"]))
    unreal.SystemLibrary.quit_editor()


def start_next():
    state["i"] += 1
    if state["i"] >= len(state["levels"]):
        finish()
        return False
    path = state["levels"][state["i"]]
    is_world = lib.is_continent_level(path)  # 12/10: by the level's content (world markers), not its name
    host = "/HistoryModKit/Maps/KitHost_World" if is_world else "/HistoryModKit/Maps/KitHost_Battlefield"
    world = els.load_map(host)
    # The host may already hold the level (saved with "save all" in the editor): reuse it, never add it twice.
    state["streaming"] = unreal.GameplayStatics.get_streaming_level(world, path) or         unreal.EditorLevelUtils.add_level_to_world(world, path, unreal.LevelStreamingAlwaysLoaded)
    state["ticks"] = 0
    unreal.log("KITCHECK INFO checking %s in %s" % (path, host))
    return True


busy = [False]


def tick(dt):
    # Map loads pump Slate and call this again while it runs; an exception must still end the run (batch use).
    if busy[0] or state.get("done"):
        return
    busy[0] = True
    try:
        step()
    except Exception:
        import traceback
        unreal.log_error("KITCHECK ERROR SCRIPT " + traceback.format_exc())
        state["errors"] += 1
        unreal.unregister_slate_post_tick_callback(handle)
        finish()
    finally:
        busy[0] = False


def step():
    if state["i"] < 0:
        if not start_next():
            return
    state["ticks"] += 1
    w = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    # Navigation data comes from the level's saved chunks; give the nav system time to register them.
    if state["ticks"] < 120 or (unreal.NavigationSystemV1.is_navigation_being_built(w) and state["ticks"] < 6000):
        return
    path = state["levels"][state["i"]]
    errors, messages = lib.check_level(w, path, EXPORT, "")
    for m in messages:
        unreal.log("KITCHECK %s" % m)
    state["errors"] += errors
    unreal.EditorLevelUtils.remove_level_from_world(state["streaming"].get_loaded_level())
    if not start_next():
        unreal.unregister_slate_post_tick_callback(handle)


if not MOD:
    unreal.log_error("KITCHECK ERROR set MODKIT_MOD")
    finish()
else:
    handle = unreal.register_slate_post_tick_callback(tick)
