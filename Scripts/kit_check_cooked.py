# Final check of PackageMod (step 6): reads the levels straight out of the cooked MOD (pak/utoc extracted with
# UnrealPak IoStore -FindAndExtract), without the kit host map, and compares them with the files of the MOD folder.
#   continent: every marker (start, bounds, spots, features) within 100 cm of World.json / Json/DT_SpotList.json,
#              navmesh tiles at the moved place (centre inside the bounds box, nothing in the box before the move).
#   battlefield: every marker inside the game slot, navmesh tiles inside the slot and nothing at the origin.
# Runs with the engine's own Python (no editor). Prints "ERROR CODE ...", "INFO CODE ..." and "SUMMARY cooked <Mod> errors=N";
# exit code = number of errors (capped at 100).
#   python kit_check_cooked.py <ModName> <extracted dir> <MOD output dir> <kit ini> [--slot-center X,Y]
import json
import math
import os
import re
import struct
import sys

TOL = 100.0
TILE = 3990.0


def read_names(h, off):
    n = struct.unpack_from('<I', h, off)[0]
    off += 4
    if n == 0:
        return [], off
    off += 4 + 8 + 8 * n  # string bytes, hash version, hashes
    hdrs = []
    for _ in range(n):
        b0, b1 = h[off], h[off + 1]
        off += 2
        hdrs.append((bool(b0 & 0x80), ((b0 & 0x7f) << 8) | b1))
    names = []
    for u16, ln in hdrs:
        if u16:
            if off % 2:
                off += 1
            names.append(h[off:off + 2 * ln].decode('utf-16-le'))
            off += 2 * ln
        else:
            names.append(h[off:off + ln].decode('latin-1'))
            off += ln
    return names, off


def parse_package(base):
    """Zen package (cooked, unversioned): export names, outers and data."""
    h = open(base + '.uheader', 'rb').read()
    e = open(base + '.uexp', 'rb').read()
    fields = struct.unpack_from('<IIIIIIiiiiiii', h, 0)
    if fields[0]:
        raise ValueError('versioned package')
    emap = fields[8]
    cell_imp, _ = struct.unpack_from('<ii', h, 52)
    names, _ = read_names(h, 60)
    exports = []
    for i in range((cell_imp - emap) // 72):
        so, ss, ni, nn, outer, cls, sup, tmpl, peh, flags, filt = struct.unpack_from('<QQIIQQQQQIB', h, emap + 72 * i)
        nm = names[ni & 0x3fffffff] + ('_%d' % (nn - 1) if nn else '')
        exports.append(dict(name=nm, outer=outer, data=e[so:so + ss]))
    return exports


def scene_transform(data):
    """(attach parent package index or 0, location, rotation (pitch, yaw, roll), scale) of a cooked scene component
    (unversioned properties: AttachParent 1, RelativeLocation 5, RelativeRotation 6, RelativeScale3D 7). None when a
    property before those has a size we do not know."""
    off = 0
    frags = []
    while True:
        v = struct.unpack_from('<H', data, off)[0]
        off += 2
        frags.append((v & 0x7f, bool(v & 0x80), (v >> 9) & 0x7f))
        if v & 0x100:
            break
    idx = 0
    present = []
    zero_bits = sum(n for s, z, n in frags if z)
    for skip, zeros, num in frags:
        idx += skip
        for _ in range(num):
            present.append((idx, zeros))
            idx += 1
    mask = 0
    if zero_bits:
        nbytes = 1 if zero_bits <= 8 else 2 if zero_bits <= 16 else 4 * ((zero_bits + 31) // 32)
        mask = int.from_bytes(data[off:off + nbytes], 'little')
        off += nbytes
    bit = 0
    out = {'parent': 0, 'loc': (0.0, 0.0, 0.0), 'rot': (0.0, 0.0, 0.0), 'scale': (1.0, 1.0, 1.0)}
    for prop, zeros in present:
        is_zero = False
        if zeros:
            is_zero = bool(mask >> bit & 1)
            bit += 1
        if prop > 7:
            break
        if is_zero:
            if prop == 7:
                out['scale'] = (0.0, 0.0, 0.0)
            continue
        if prop == 1:
            out['parent'] = struct.unpack_from('<i', data, off)[0]
            off += 4
        elif prop in (5, 6, 7):
            out[{5: 'loc', 6: 'rot', 7: 'scale'}[prop]] = struct.unpack_from('<ddd', data, off)
            off += 24
        else:
            return None  # a property whose size we do not know
    return out


def rotate(rot, v):
    """UE FRotationMatrix(pitch, yaw, roll) applied to v."""
    p, y, r = (math.radians(a) for a in rot)
    sp, cp, sy, cy, sr, cr = math.sin(p), math.cos(p), math.sin(y), math.cos(y), math.sin(r), math.cos(r)
    m0 = (cp * cy, cp * sy, sp)
    m1 = (sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp)
    m2 = (-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp)
    return tuple(v[0] * m0[i] + v[1] * m1[i] + v[2] * m2[i] for i in range(3))


def world_location(exports, comp_index, local, depth=0):
    """local (in the space of exports[comp_index]'s parent chain start) to world: follows AttachParent (12/9: a marker
    attached to the landscape)."""
    if comp_index < 0 or comp_index >= len(exports) or depth > 32:
        return None
    t = scene_transform(exports[comp_index]['data'])
    if t is None:
        return None
    s = t['scale']
    p = rotate(t['rot'], (local[0] * s[0], local[1] * s[1], local[2] * s[2]))
    p = (p[0] + t['loc'][0], p[1] + t['loc'][1], p[2] + t['loc'][2])
    if t['parent'] > 0:
        return world_location(exports, t['parent'] - 1, p, depth + 1)
    if t['parent'] < 0:
        return None  # attached to something in another package
    return p


def relative_location(data):
    t = scene_transform(data)
    return None if t is None else t['loc']


def markers_of(exports, attached=None):
    """{actor export name: world location} for the History*Marker actors (their root component's location, through
    any attach parents). attached: a list that gets the names of the markers attached to something."""
    out = {}
    for x in exports:
        if x['name'] != 'Root' or x['outer'] >= len(exports):
            continue
        actor = exports[x['outer']]['name']
        if re.match(r'^History\w*Marker(_\d+)?$', actor):
            t = scene_transform(x['data'])
            if t is None:
                out[actor] = None
            elif t['parent'] == 0:
                out[actor] = t['loc']
            else:
                if attached is not None:
                    attached.append(actor)
                out[actor] = world_location(exports, t['parent'] - 1, t['loc']) if t['parent'] > 0 else None
    return out


def nav_box(exports):
    """(tile count guess, box min, box max) in UE coordinates from the cooked navmesh chunks (tile corners on the 3990 grid)."""
    xs, ys = [], []
    for x in exports:
        if not x['name'].startswith('RecastNavMeshDataChunk'):
            continue
        d = x['data']
        for p in range(0, len(d) - 23):
            rx, ry, rz = struct.unpack_from('<ddd', d, p)
            if not all(math.isfinite(v) and abs(v) < 4e6 for v in (rx, ry, rz)):
                continue
            if rx == 0 and rz == 0:
                continue
            if rx % TILE == 0 and rz % TILE == 0 and ry == int(ry):
                xs.append(-rx)  # Recast (x, y, z) -> UE (-x, -z, y)
                ys.append(-rz)
    if not xs:
        return None
    # 12/9: the scan also hits other numbers that happen to sit on the tile grid (a big continent navmesh has thousands):
    # the box is the middle 80% of the hits, not their extremes (stray hits are up to about 7% at one end).
    xs.sort()
    ys.sort()
    lo, hi = int(len(xs) * 0.1), max(int(len(xs) * 0.9) - 1, 0)
    return (xs[lo], ys[lo]), (xs[hi], ys[hi])


def read_ini(path):
    vals = {}
    for line in open(path, encoding='utf-8-sig'):
        m = re.match(r'^(\w+)=\(X=([-\d.]+),Y=([-\d.]+),Z=([-\d.]+)\)', line.strip())
        if m:
            vals[m.group(1)] = tuple(float(m.group(i)) for i in (2, 3, 4))
    return vals


def vec(o):
    return (float(o['X']), float(o['Y']), float(o['Z']))


def dist(a, b):
    return math.sqrt(sum((a[i] - b[i]) ** 2 for i in range(3)))


def main():
    # -I ignores PYTHONIOENCODING: PackageMod reads this output as UTF-8.
    sys.stdout.reconfigure(encoding='utf-8')
    args = sys.argv[1:]
    slot_override = None
    if '--slot-center' in args:
        i = args.index('--slot-center')
        slot_override = tuple(float(v) for v in args[i + 1].split(',')) + (0.0,)
        del args[i:i + 2]
    mod, extracted, outdir, ini = args[:4]
    errors = []
    infos = []

    def err(code, msg):
        errors.append('ERROR %s %s' % (code, msg))

    def info(code, msg):
        infos.append('INFO %s %s' % (code, msg))

    cfg = read_ini(ini)
    slot_c = slot_override or cfg['SlotCenter']
    slot_h = cfg['SlotHalfExtent']

    world = None
    wpath = os.path.join(outdir, 'World.json')
    if os.path.exists(wpath):
        world = json.load(open(wpath, encoding='utf-8-sig'))

    # The MOD's levels (a level that cannot be read is an error; other packages that cannot be read are skipped).
    levels = set()
    if world and world.get('Level'):
        levels.add(world['Level'])
    bpath = os.path.join(outdir, 'Battlefield.json')
    if os.path.exists(bpath):
        levels.update(re.findall(r'"Level"\s*:\s*"([^"]+)"', open(bpath, encoding='utf-8-sig').read()))

    content = None
    for root, dirs, files in os.walk(extracted):
        if os.path.basename(root) == 'Content' and os.path.basename(os.path.dirname(root)) == mod:
            content = root
            break
    maps = []
    if content:
        for root, dirs, files in os.walk(content):
            for f in files:
                if f.endswith('.uexp'):
                    base = os.path.join(root, f[:-5])
                    pkg = '/' + mod + '/' + os.path.relpath(base, content).replace('\\', '/')
                    maps.append((pkg, base))
    checked = 0
    for pkg, base in sorted(maps):
        try:
            exports = parse_package(base)
        except Exception as ex:
            if pkg in levels:
                err('CK-READ', 'Cannot read the cooked package %s: %s' % (pkg, ex))
            continue
        attached = []
        markers = markers_of(exports, attached)
        for a in attached:
            if markers.get(a) is None:
                # The thing it is attached to has a component this check cannot read: the marker is not compared here
                # (Check This Level and the export already use its place in the world).
                del markers[a]
                info('CK-ATTACHED', '%s in %s is attached to another actor; its place was not compared in the cooked level (Check This Level compares it). Markers are best left unattached.' % (a, pkg))
            else:
                info('CK-ATTACHED', '%s in %s is attached to another actor; its place was worked out through what it is attached to. Markers are best left unattached.' % (a, pkg))
        if not markers:
            continue
        checked += 1
        if any(m is None for m in markers.values()):
            err('CK-READ', 'Cannot read the marker positions of %s.' % pkg)
            continue
        is_world = world is not None and world.get('Level') == pkg
        nav = nav_box(exports)
        if is_world:
            # Continent: compare with the MOD folder's World.json / DT_SpotList.json.
            rows = json.load(open(os.path.join(outdir, 'Json', 'DT_SpotList.json'), encoding='utf-8-sig'))
            row_locs = [vec(r['Location']) for r in rows if 'Location' in r]
            feat_locs = [vec(f['Location']) for f in world.get('Features', [])]
            bounds_c, bounds_h = vec(world['Bounds']['Center']), vec(world['Bounds']['HalfExtent'])
            off = vec(world['KitOffset']) if 'KitOffset' in world else (0.0, 0.0, 0.0)
            want_single = {'HistoryWorldBoundsMarker': bounds_c}
            # Addendum 29: World.json has no Start (the kit never writes it). A start marker left from an earlier kit is not compared.
            if 'Start' in world:
                want_single['HistoryWorldStartMarker'] = vec(world['Start']['Location'])
            spots = 0
            for actor, loc in sorted(markers.items()):
                cls = re.sub(r'_\d+$', '', actor)
                if cls in want_single:
                    w = want_single[cls]
                    what = 'start marker' if 'Start' in cls else 'bounds box'
                elif cls == 'HistorySpotMarker':
                    spots += 1
                    w = min(row_locs, key=lambda r: dist(r, loc)) if row_locs else None
                    what = 'spot %s' % actor
                elif cls == 'HistoryWorldFeatureMarker':
                    w = min(feat_locs, key=lambda r: dist(r, loc)) if feat_locs else None
                    what = 'feature %s' % actor
                else:
                    continue
                if w is None or dist(w, loc) > TOL:
                    err('CK-MARKER', 'In the cooked level, the %s at (%.0f, %.0f, %.0f) does not match the World.json / DT_SpotList.json value %s.'
                        % (what, loc[0], loc[1], loc[2], '(none)' if w is None else '(%.0f, %.0f, %.0f)' % w))
            if spots != len(row_locs):
                err('CK-MARKER', 'The cooked level has %d spot markers, but DT_SpotList.json has %d rows.' % (spots, len(row_locs)))
            moved = ((bounds_c[0] - bounds_h[0], bounds_c[1] - bounds_h[1]), (bounds_c[0] + bounds_h[0], bounds_c[1] + bounds_h[1]))
            kind = 'continent'
        else:
            # Battlefield: everything inside the game slot.
            for actor, loc in sorted(markers.items()):
                if any(abs(loc[i] - slot_c[i]) > slot_h[i] + TOL for i in range(2)):
                    err('CK-MARKER', 'Marker %s (%.0f, %.0f, %.0f) of the cooked battlefield level is outside the MOD slot of the game.' % (actor, loc[0], loc[1], loc[2]))
            moved = ((slot_c[0] - slot_h[0], slot_c[1] - slot_h[1]), (slot_c[0] + slot_h[0], slot_c[1] + slot_h[1]))
            off = slot_c
            kind = 'battlefield'
        orig = ((moved[0][0] - off[0], moved[0][1] - off[1]), (moved[1][0] - off[0], moved[1][1] - off[1]))
        if nav is None:
            err('CK-NAV', '%s has no navmesh tiles.' % pkg)
        else:
            (nx0, ny0), (nx1, ny1) = nav
            cx, cy = (nx0 + nx1) / 2, (ny0 + ny1) / 2
            in_moved = moved[0][0] <= cx <= moved[1][0] and moved[0][1] <= cy <= moved[1][1]
            in_orig = (off[0] or off[1]) and nx0 < orig[1][0] and nx1 > orig[0][0] and ny0 < orig[1][1] and ny1 > orig[0][1]
            if not in_moved or in_orig:
                err('CK-NAV', 'The navmesh tiles (X %.0f to %.0f, Y %.0f to %.0f) of the cooked %s level %s are not at the moved place.' % (nx0, nx1, ny0, ny1, kind, pkg))
            else:
                info('CK-NAV', 'Navmesh tiles of %s: X %.0f to %.0f, Y %.0f to %.0f (at the moved place)' % (pkg, nx0, nx1, ny0, ny1))
        info('CK-LEVEL', 'Cooked %s level %s: checked %d markers.' % (kind, pkg, len(markers)))
    if world is not None and not any(pkg == world.get('Level') for pkg, _ in maps):
        err('CK-NOLEVEL', 'The level %s named in World.json is not in the cooked MOD.' % world.get('Level'))
    for line in infos + errors:
        print(line)
    print('SUMMARY cooked %s levels=%d errors=%d' % (mod, checked, len(errors)))
    return min(len(errors), 100)


if __name__ == '__main__':
    sys.exit(main())
