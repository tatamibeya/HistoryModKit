# Package steps 2 and 3 in ONE editor session (12/10, owner: "can packaging be made faster, like an incremental build?").
# Run by Tools/PackageMod.ps1 after it backed up the level files:
#   UnrealEditor History_Game.uproject -ExecCmds="py <kit>/Scripts/kit_package_levels.py" -RenderOffscreen -unattended
#   env MODKIT_MOD, MODKIT_STAGE, MODKIT_RESULT_CHECK (step 2 error count), MODKIT_RESULT (step 3 error count),
#       MODKIT_SKIP_CHECK=1 (-SkipLevelCheck: no step 2, step 3 does not stop on check errors), MODKIT_NAVCACHE (cache folder),
#       MODKIT_NOCACHE=1 (always rebake)
# Step 2 (check and export at the origin) = kit_check_levels.py; step 3 (move to the kit offset, rebake, save, check again)
# = kit_offset_levels.py. Faster than running them one by one:
#  - one editor start instead of two;
#  - "Update Navigation Automatically" is off for the whole run, so loading a level for the check keeps the navmesh baked
#    in it (it used to be rebuilt on every load: 1-2 minutes for a continent) - the only build is the rebake at the moved place;
#  - nav cache: when a level file (and its _BuiltData) is byte for byte the one of the last package, and the kit (both dlls,
#    this script, the kit settings) is the same, the moved and rebaked level of that package is put in place instead of
#    moving and rebaking again. It is still loaded and checked at the moved place (the same OF-VERIFY check as a rebake).
#    Anything unexpected (a file missing, the level still in memory, the check failing) = rebake (the cache entry is dropped).
import hashlib
import json
import os
import shutil
import time
import unreal

T0 = time.time()

MOD = os.environ.get("MODKIT_MOD", "")
STAGE = os.environ.get("MODKIT_STAGE", "")
RESULT_CHECK = os.environ.get("MODKIT_RESULT_CHECK", "")
RESULT = os.environ.get("MODKIT_RESULT", "")
SKIP_CHECK = os.environ.get("MODKIT_SKIP_CHECK", "0") == "1"
CACHE = os.environ.get("MODKIT_NAVCACHE", "")
NOCACHE = os.environ.get("MODKIT_NOCACHE", "0") == "1" or not CACHE
els = unreal.EditorLoadingAndSavingUtils
eal = unreal.EditorAssetLibrary
lib = unreal.HistoryModKitLibrary

KIT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
CONTENT = os.path.join(KIT, "Plugins", MOD, "Content")
state = {"levels": list(lib.list_mod_levels(MOD)), "i": -1, "ticks": 0, "idle": 0, "check_errors": 0, "errors": 0,
         "streaming": None, "phase": "check" if not SKIP_CHECK else "offset", "sub": "load", "offset": None, "hit": None,
         "keys": {}, "cached": 0, "rebaked": 0, "gc": 0}
unreal.log("KITCHECK INFO levels of %s: %s" % (MOD, state["levels"]))
unreal.log("KITPKG nav auto update was %s, now off" % lib.set_navigation_auto_update(False))


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def log_messages(messages):
    for m in messages:
        unreal.log("KITCHECK %s" % m)


def write(path, n):
    if path:
        with open(path, "w") as f:
            f.write(str(n))


def rel_files(path):
    # /<Mod>/Maps/X -> ("Maps/X.umap", "Maps/X_BuiltData.uasset") relative to the MOD's Content folder.
    rel = path.split("/", 2)[2]
    return rel + ".umap", rel + "_BuiltData.uasset"


def sha_file(h, p):
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)


def kit_version():
    h = hashlib.sha256()
    for p in (os.path.join(KIT, "Plugins", "HistoryModKit", "Binaries", "Win64", "UnrealEditor-HistoryModMarkers.dll"),
              os.path.join(KIT, "Plugins", "HistoryModKit", "Binaries", "Win64", "UnrealEditor-HistoryModKitEditor.dll"),
              os.path.join(KIT, "Scripts", "kit_package_levels.py"),
              os.path.join(KIT, "Config", "DefaultHistoryModKit.ini"),
              os.path.join(KIT, "Plugins", "HistoryModKit", "Config", "DefaultHistoryModKit.ini")):
        h.update(p.encode("utf-8"))
        if os.path.exists(p):
            sha_file(h, p)
    return h.hexdigest()


KITVER = kit_version()


def level_key(path):
    # Taken at the start, before any level file is changed.
    h = hashlib.sha256(KITVER.encode())
    for r in rel_files(path):
        p = os.path.join(CONTENT, r)
        h.update(r.encode("utf-8"))
        if os.path.exists(p):
            sha_file(h, p)
        else:
            h.update(b"<absent>")
    return h.hexdigest()


for _p in state["levels"]:
    state["keys"][_p] = level_key(_p)


def cache_dir(path):
    return os.path.join(CACHE, path.split("/", 2)[2].replace("/", "_"))


def cache_lookup(path):
    if NOCACHE:
        return None
    d = cache_dir(path)
    try:
        with open(os.path.join(d, "entry.json")) as f:
            e = json.load(f)
    except Exception:
        return None
    if e.get("key") != state["keys"][path]:
        return None
    for r in e.get("files", []):
        if not os.path.exists(os.path.join(d, os.path.basename(r))):
            return None
    return e


def cache_store(path):
    if not CACHE:
        return
    d = cache_dir(path)
    try:
        if os.path.exists(d):
            shutil.rmtree(d)
        os.makedirs(d)
        files = []
        for r in rel_files(path):
            p = os.path.join(CONTENT, r)
            if os.path.exists(p):
                shutil.copy2(p, os.path.join(d, os.path.basename(r)))
                files.append(r)
        o = state["offset"]
        with open(os.path.join(d, "entry.json"), "w") as f:
            json.dump({"key": state["keys"][path], "level": path, "files": files, "offset": [o.x, o.y, o.z]}, f)
    except Exception as ex:
        unreal.log("KITPKG nav cache: could not store %s (%s)" % (path, ex))
        shutil.rmtree(d, ignore_errors=True)


def cache_drop(path):
    if CACHE:
        shutil.rmtree(cache_dir(path), ignore_errors=True)


def cache_put_in_place(path, e):
    # The level must not be in memory, or loading it again would not read the file.
    if unreal.find_object(None, path) is not None:
        unreal.log("KITPKG nav cache: %s is still loaded, rebaking" % path)
        return False
    d = cache_dir(path)
    for r in rel_files(path):
        dst = os.path.join(CONTENT, r)
        if r in e["files"]:
            shutil.copy2(os.path.join(d, os.path.basename(r)), dst)
        elif os.path.exists(dst):
            os.remove(dst)
    return True


def finish():
    if state.get("done"):
        return
    state["done"] = True
    unreal.log("KITPKG nav cache: %d level(s) from the cache, %d rebaked; step 3 took %ds" % (state["cached"], state["rebaked"], time.time() - state.get("t3", T0)))
    unreal.log("KITCHECK SUMMARY offset %s errors=%d" % (MOD, state["errors"]))
    write(RESULT, state["errors"])
    unreal.SystemLibrary.quit_editor()


def load_in_host(path):
    is_world = lib.is_continent_level(path)  # 12/10: by the level's content (world markers), not its name
    host = "/HistoryModKit/Maps/KitHost_World" if is_world else "/HistoryModKit/Maps/KitHost_Battlefield"
    w = els.load_map(host)
    lib.set_navigation_auto_update(False)
    state["streaming"] = unreal.GameplayStatics.get_streaming_level(w, path) or \
        unreal.EditorLevelUtils.add_level_to_world(w, path, unreal.LevelStreamingAlwaysLoaded)
    state["ticks"] = 0
    state["idle"] = 0
    return host


def unload_current():
    unreal.EditorLevelUtils.remove_level_from_world(state["streaming"].get_loaded_level())


def start_next():
    state["i"] += 1
    if state["i"] >= len(state["levels"]):
        if state["phase"] == "check":
            unreal.log("KITCHECK SUMMARY levels %s errors=%d" % (MOD, state["check_errors"]))
            write(RESULT_CHECK, state["check_errors"])
            if state["check_errors"]:
                state["done"] = True
                unreal.SystemLibrary.quit_editor()
                return False
            unreal.log("KITPKG step 2 (check, from the script start) took %ds" % (time.time() - T0))
            state["t3"] = time.time()
            unreal.log("KITPKG ==== step 3")
            state["phase"] = "offset"
            state["i"] = -1
            state["sub"] = "gc"
            # Unload every MOD level before cached files are put in place.
            els.load_map("/HistoryModKit/Maps/KitHost_Battlefield")
            unreal.SystemLibrary.collect_garbage()
            state["ticks"] = 0
            return True
        finish()
        return False
    path = state["levels"][state["i"]]
    if state["phase"] == "check":
        host = load_in_host(path)
        unreal.log("KITCHECK INFO checking %s in %s" % (path, host))
        return True
    e = cache_lookup(path)
    state["hit"] = None
    if e and cache_put_in_place(path, e):
        state["hit"] = e
        state["offset"] = unreal.Vector(*e["offset"])
    host = load_in_host(path)
    state["sub"] = "load"
    unreal.log("KITCHECK INFO moving %s in %s%s" % (path, host, " (nav cache: same level as the last package, not rebaked)" if state["hit"] else ""))
    return True


def nav_idle(min_ticks):
    if state["ticks"] < min_ticks:
        return False
    if unreal.NavigationSystemV1.is_navigation_being_built(world()) and state["ticks"] < 20000:
        state["idle"] = 0
        return False
    state["idle"] += 1
    return state["idle"] > 60


def verify(path):
    errors, messages = lib.check_level_for_package(world(), path, state["offset"], STAGE)
    log_messages(messages)
    n_verify = len([m for m in messages if m.startswith("ERROR OF-VERIFY")])
    if SKIP_CHECK and errors:
        unreal.log("KITCHECK INFO OF-SKIPCHECK -SkipLevelCheck: not stopping on %d errors of the check after moving." % (errors - n_verify))
        return n_verify
    return errors


def step():
    if state["i"] < 0 and state["sub"] != "gc":
        if not start_next():
            return
    state["ticks"] += 1
    if state["phase"] == "check":
        w = world()
        if state["ticks"] < 120 or (unreal.NavigationSystemV1.is_navigation_being_built(w) and state["ticks"] < 6000):
            return
        path = state["levels"][state["i"]]
        errors, messages = lib.check_level(w, path, True, "")
        log_messages(messages)
        state["check_errors"] += errors
        unload_current()
        start_next()
        return
    if state["sub"] == "gc":
        if state["ticks"] < 10:
            return
        state["sub"] = "load"
        start_next()
        return
    path = state["levels"][state["i"]]
    if state["sub"] == "load":
        if not nav_idle(120):
            return
        if state["hit"]:
            errors = verify(path)
            if errors:
                cache_drop(path)
            else:
                state["cached"] += 1
            state["errors"] += errors
            unload_current()
            start_next()
            return
        errors, offset, messages = lib.compute_kit_offset(world(), path)
        log_messages(messages)
        if errors == 0:
            e2, m2 = lib.apply_kit_offset(world(), path, offset)
            log_messages(m2)
            errors += e2
        if errors:
            state["errors"] += errors
            unload_current()
            start_next()
            return
        state["offset"] = offset
        unreal.SystemLibrary.execute_console_command(world(), "RebuildNavigation")
        state["sub"] = "bake"
        state["ticks"] = 0
        state["idle"] = 0
        return
    if state["sub"] == "bake":
        if not nav_idle(30):
            return
        if not eal.save_asset(path, False):
            unreal.log_error("KITCHECK ERROR OF-SAVE Could not save the level %s." % path)
            state["errors"] += 1
            unload_current()
            start_next()
            return
        errors = verify(path)
        state["errors"] += errors
        state["rebaked"] += 1
        if errors:
            cache_drop(path)
        else:
            cache_store(path)
        unload_current()
        start_next()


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
        if state["phase"] == "check":
            state["check_errors"] += 1
            write(RESULT_CHECK, state["check_errors"])
        state["errors"] += 1
        unreal.unregister_slate_post_tick_callback(handle)
        finish()
    finally:
        busy[0] = False


if not MOD:
    unreal.log_error("KITCHECK ERROR set MODKIT_MOD")
    finish()
else:
    if not SKIP_CHECK:
        # Once per MOD: Battlefield.json rows whose level no longer exists. The rows the kit wrote are removed (addendum 38);
        # rows the author changed stay (warning only).
        _e, _msgs = lib.remove_deleted_battlefield_rows(MOD)
        log_messages(_msgs)
        state["check_errors"] += _e
        _e, _msgs = lib.check_battlefield_json(MOD)
        log_messages(_msgs)
        state["check_errors"] += _e
    handle = unreal.register_slate_post_tick_callback(tick)
