# Package-time offset, run by Tools/PackageMod.ps1 between stage 2 and the cook (after it backed up the level files).
# Authors build at the origin. For each MOD level: load it in the kit host map, move every actor by the kit offset
# (battlefield -> SlotCenter, continent -> beyond ContinentMaxX), rebake the navmesh there, save the level, check it again
# at the new position and (continent) write the moved World.json / DT_SpotList.json into MODKIT_STAGE.
# PackageMod restores the backed-up level files after the cook. Prints "KITCHECK ..." lines.
#   env MODKIT_MOD=<ModName>, MODKIT_STAGE=<folder for the moved JSON>, MODKIT_RESULT=<file for the error count>
import os
import unreal

MOD = os.environ.get("MODKIT_MOD", "")
STAGE = os.environ.get("MODKIT_STAGE", "")
RESULT = os.environ.get("MODKIT_RESULT", "")
# PackageMod -SkipLevelCheck: the author skipped the level check, so check findings after the move are only reported.
# Errors of the move itself (offset, actors, save) still stop the packaging.
IGNORE_CHECK = os.environ.get("MODKIT_IGNORE_CHECK", "0") == "1"
els = unreal.EditorLoadingAndSavingUtils
eal = unreal.EditorAssetLibrary
lib = unreal.HistoryModKitLibrary

state = {"levels": list(lib.list_mod_levels(MOD)), "i": -1, "ticks": 0, "idle": 0, "errors": 0, "streaming": None,
         "phase": "load", "offset": None}
unreal.log("KITCHECK INFO levels of %s: %s" % (MOD, state["levels"]))


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def finish():
    if state.get("done"):
        return
    state["done"] = True
    unreal.log("KITCHECK SUMMARY offset %s errors=%d" % (MOD, state["errors"]))
    if RESULT:
        with open(RESULT, "w") as f:
            f.write(str(state["errors"]))
    unreal.SystemLibrary.quit_editor()


def log_messages(messages):
    for m in messages:
        unreal.log("KITCHECK %s" % m)


def start_next():
    state["i"] += 1
    if state["i"] >= len(state["levels"]):
        finish()
        return False
    path = state["levels"][state["i"]]
    is_world = lib.is_continent_level(path)  # 12/10: by the level's content (world markers), not its name
    host = "/HistoryModKit/Maps/KitHost_World" if is_world else "/HistoryModKit/Maps/KitHost_Battlefield"
    w = els.load_map(host)
    state["streaming"] = unreal.GameplayStatics.get_streaming_level(w, path) or \
        unreal.EditorLevelUtils.add_level_to_world(w, path, unreal.LevelStreamingAlwaysLoaded)
    state["ticks"] = 0
    state["phase"] = "load"
    unreal.log("KITCHECK INFO moving %s in %s" % (path, host))
    return True


def next_level():
    unreal.EditorLevelUtils.remove_level_from_world(state["streaming"].get_loaded_level())
    if not start_next():
        unreal.unregister_slate_post_tick_callback(handle)


def nav_idle(min_ticks):
    # True once the navigation build has been idle for 60 ticks (after at least min_ticks).
    if state["ticks"] < min_ticks:
        return False
    if unreal.NavigationSystemV1.is_navigation_being_built(world()) and state["ticks"] < 20000:
        state["idle"] = 0
        return False
    state["idle"] += 1
    return state["idle"] > 60


def step():
    if state["i"] < 0:
        if not start_next():
            return
    state["ticks"] += 1
    path = state["levels"][state["i"]]
    if state["phase"] == "load":
        if not nav_idle(120):
            return
        errors, offset, messages = lib.compute_kit_offset(world(), path)
        log_messages(messages)
        if errors == 0:
            e2, m2 = lib.apply_kit_offset(world(), path, offset)
            log_messages(m2)
            errors += e2
        if errors:
            state["errors"] += errors
            next_level()
            return
        state["offset"] = offset
        # Rebake at the new position (the old chunks describe the origin).
        unreal.SystemLibrary.execute_console_command(world(), "RebuildNavigation")
        state["phase"] = "bake"
        state["ticks"] = 0
        state["idle"] = 0
        return
    if state["phase"] == "bake":
        if not nav_idle(30):
            return
        if not eal.save_asset(path, False):
            unreal.log_error("KITCHECK ERROR OF-SAVE Could not save the level %s." % path)
            state["errors"] += 1
            next_level()
            return
        errors, messages = lib.check_level_for_package(world(), path, state["offset"], STAGE)
        log_messages(messages)
        # The OF-VERIFY check (markers vs the moved JSON, navmesh tiles at the moved place) always stops the packaging.
        verify = len([m for m in messages if m.startswith("ERROR OF-VERIFY")])
        if IGNORE_CHECK and errors:
            unreal.log("KITCHECK INFO OF-SKIPCHECK -SkipLevelCheck: not stopping on %d errors of the check after moving." % (errors - verify))
            state["errors"] += verify
        else:
            state["errors"] += errors
        next_level()


busy = [False]


def tick(dt):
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


if not MOD:
    unreal.log_error("KITCHECK ERROR set MODKIT_MOD")
    finish()
else:
    handle = unreal.register_slate_post_tick_callback(tick)
