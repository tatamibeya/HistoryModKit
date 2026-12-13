# Addendum 32 (maintainer): makes the reference models Templates/SpotBox_Town.glb, SpotBox_Castle.glb, SpotBox_Village.glb.
# They show MOD authors where a spot's buildings go (decision 54A): the origin is the spot marker = the spot's entrance, the
# buildings stand in the inner box on its +X side, the gate is the inner box's -X face, armies come out 3 m in front of the
# entrance facing -X, and the outer frame is the plain ground around the spot. The numbers are the base game's, the same as
# Plugins/HistoryModKit/Source/HistoryModMarkers/Private/HistorySpotNav.cpp (keep both in step).
# Axes and units as everywhere in the kit's glTF: UE (x, y, z) cm = glTF (x, z, y) m (Blender: X = UE X, Y = UE -Y, Z = UE Z).
#   python Scripts/make_spot_boxes.py            (writes the three files)
#   python Scripts/make_spot_boxes.py --print    (also prints the node positions in UE cm)
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "Plugins", "HistoryModKit", "Templates")


def outer(cx, cy, sx, sy):
    return ((cx, cy, 104.681), (100.0 * sx, 100.0 * sy, 362.909), 0.0)


def castle_box(x, y, yaw, sx, sy):
    return ((x, y, 339.605), (933.558 * sx, 964.538 * sy, 364.506 * 1.70791), yaw)


LAYOUTS = {
    "Town": {
        "outer": outer(939.305, 0.0, 12.9991, 11.82),
        "holes": [((1126.43, -27.4983, 204.981), (933.558, 920.0, 364.506), 0.0)],
        "color": (0.15, 0.5, 1.0),
    },
    "Castle": {
        "outer": outer(1054.38, -136.996, 11.8291, 9.95),
        "holes": [
            castle_box(1089.2, -0.967452, 180, 0.94792, 0.247412),
            castle_box(1030.21, -627.875, 180, 0.34, 0.328922),
            castle_box(1580.84, -519.058, 200, 0.379941, 0.328922),
            castle_box(1609.3, 31.6419, 200, 0.34, 0.328922),
            castle_box(1700.46, -375.865, 180, 0.34, 0.328922),
            castle_box(782.533, -300.523, 220, 0.34, 0.328922),
            castle_box(893.92, 328.344, 190, 0.470903, 0.328922),
            castle_box(1500.73, 296.984, 170, 0.364311, 0.328922),
            castle_box(1599.45, 268.479, 200, 0.364311, 0.179047),
        ],
        "color": (0.95, 0.15, 0.15),
    },
    "Village": {
        "outer": outer(939.305, 24.6593, 12.9991, 11.82),
        "holes": [((1067.42, 9.88586, 167.717), (800.0, 800.0, 300.0), 0.0)],
        "color": (0.25, 0.85, 0.25),
    },
}
SPAWN = (-300.0, 0.0, 100.0)


def corners2d(box):
    (cx, cy, _), (hx, hy, _), yaw = box
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    return [(cx + c * x - s * y, cy + s * x + c * y) for x, y in ((-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy))]


def inner_of(layout):
    holes = layout["holes"]
    if len(holes) == 1:
        return holes[0]
    xs, ys, zs = [], [], []
    for h in holes:
        for x, y in corners2d(h):
            xs.append(x)
            ys.append(y)
        zs += [h[0][2] - h[1][2], h[0][2] + h[1][2]]
    return (((min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2, (min(zs) + max(zs)) / 2), ((max(xs) - min(xs)) / 2, (max(ys) - min(ys)) / 2, (max(zs) - min(zs)) / 2), 0.0)


def g(p):
    """UE cm -> glTF m."""
    return (p[0] / 100.0, p[2] / 100.0, p[1] / 100.0)


def box_part(center, half, yaw=0.0):
    """A convex part: 8 corners in UE cm, around center."""
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    pts = []
    for z in (-half[2], half[2]):
        for x, y in ((-half[0], -half[1]), (half[0], -half[1]), (half[0], half[1]), (-half[0], half[1])):
            pts.append((center[0] + c * x - s * y, center[1] + s * x + c * y, center[2] + z))
    faces = [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    return pts, faces


def pyramid_part(tip, base_center, half_w):
    """Arrow head along -X: a 4-sided pyramid (UE cm)."""
    bx, by, bz = base_center
    pts = [(bx, by - half_w, bz - half_w), (bx, by + half_w, bz - half_w), (bx, by + half_w, bz + half_w), (bx, by - half_w, bz + half_w), tip]
    faces = [(0, 1, 2, 3), (0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4)]
    return pts, faces


class Glb:
    def __init__(self):
        self.bin = bytearray()
        self.views, self.accessors, self.meshes, self.materials, self.nodes = [], [], [], [], []

    def material(self, name, rgba):
        self.materials.append({"name": name, "pbrMetallicRoughness": {"baseColorFactor": list(rgba), "metallicFactor": 0.0, "roughnessFactor": 1.0},
                               "doubleSided": True, **({"alphaMode": "BLEND"} if rgba[3] < 1.0 else {})})
        return len(self.materials) - 1

    def _view(self, data, target):
        while len(self.bin) % 4:
            self.bin.append(0)
        self.views.append({"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data), "target": target})
        self.bin += data
        return len(self.views) - 1

    def mesh(self, name, parts, origin, material):
        """parts: [(pts UE cm, faces)]; vertices are stored relative to origin (UE cm), in glTF m; each triangle faces out of its part."""
        pos, idx = [], []
        for pts, faces in parts:
            gp = [g((p[0] - origin[0], p[1] - origin[1], p[2] - origin[2])) for p in pts]
            ctr = [sum(v[i] for v in gp) / len(gp) for i in range(3)]
            base = len(pos)
            pos += gp
            for f in faces:
                for k in range(1, len(f) - 1):
                    a, b, c = f[0], f[k], f[k + 1]
                    pa, pb, pc = gp[a], gp[b], gp[c]
                    u = [pb[i] - pa[i] for i in range(3)]
                    v = [pc[i] - pa[i] for i in range(3)]
                    n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
                    out = [(pa[i] + pb[i] + pc[i]) / 3 - ctr[i] for i in range(3)]
                    if sum(n[i] * out[i] for i in range(3)) < 0:
                        b, c = c, b
                    idx += [base + a, base + b, base + c]
        pv = self._view(struct.pack("<%df" % (len(pos) * 3), *[x for p in pos for x in p]), 34962)
        iv = self._view(struct.pack("<%dH" % len(idx), *idx), 34963)
        mn = [min(p[i] for p in pos) for i in range(3)]
        mx = [max(p[i] for p in pos) for i in range(3)]
        self.accessors.append({"bufferView": pv, "componentType": 5126, "count": len(pos), "type": "VEC3", "min": mn, "max": mx})
        self.accessors.append({"bufferView": iv, "componentType": 5123, "count": len(idx), "type": "SCALAR"})
        self.meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": len(self.accessors) - 2}, "indices": len(self.accessors) - 1, "material": material}]})
        return len(self.meshes) - 1

    def node(self, name, translation_ue=None, mesh=None, children=None):
        n = {"name": name}
        if translation_ue is not None:
            n["translation"] = list(g(translation_ue))
        if mesh is not None:
            n["mesh"] = mesh
        if children:
            n["children"] = children
        self.nodes.append(n)
        return len(self.nodes) - 1

    def write(self, path, roots, title):
        while len(self.bin) % 4:
            self.bin.append(0)
        doc = {"asset": {"version": "2.0", "generator": "History MOD Kit make_spot_boxes.py", "extras": {"title": title}},
               "scene": 0, "scenes": [{"name": title, "nodes": roots}], "nodes": self.nodes, "meshes": self.meshes,
               "materials": self.materials, "accessors": self.accessors, "bufferViews": self.views,
               "buffers": [{"byteLength": len(self.bin)}]}
        js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
        while len(js) % 4:
            js += b" "
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(self.bin)))
            f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
            f.write(struct.pack("<II", len(self.bin), 0x004E4942) + bytes(self.bin))


def make(kind, verbose):
    lay = LAYOUTS[kind]
    inner = inner_of(lay)
    col = lay["color"]
    G = Glb()
    m_in = G.material("InnerBox", (col[0], col[1], col[2], 0.35))
    m_out = G.material("OuterArea", (0.1, 0.9, 0.2, 1.0))
    m_sp = G.material("SpawnPoint", (1.0, 1.0, 1.0, 1.0))
    m_gate = G.material("Gate_Side", (1.0, 0.55, 0.0, 1.0))
    m_hole = G.material("Hole", (col[0] * 0.6, col[1] * 0.6, col[2] * 0.6, 0.5))
    roots = []
    # InnerBox: the box the buildings stand in.
    ic, ih, _ = inner
    roots.append(G.node("InnerBox", ic, G.mesh("InnerBox", [box_part(ic, ih)], ic, m_in)))
    # OuterArea: a frame of 4 bars (20 cm wide, 10 cm high) on the ground, along the outer area's edges.
    (oc, oh, _) = lay["outer"]
    w = 10.0
    o0 = (oc[0], oc[1], 5.0)
    bars = [box_part((oc[0], oc[1] - oh[1], 5.0), (oh[0], w, 5.0)), box_part((oc[0], oc[1] + oh[1], 5.0), (oh[0], w, 5.0)),
            box_part((oc[0] - oh[0], oc[1], 5.0), (w, oh[1], 5.0)), box_part((oc[0] + oh[0], oc[1], 5.0), (w, oh[1], 5.0))]
    roots.append(G.node("OuterArea", o0, G.mesh("OuterArea", bars, o0, m_out)))
    # SpawnPoint: a small arrow at (-300, 0, 100) pointing -X (shaft 60 cm, head 40 cm).
    roots.append(G.node("SpawnPoint", SPAWN, G.mesh("SpawnPoint", [box_part((SPAWN[0] + 30.0, 0.0, SPAWN[2]), (30.0, 6.0, 6.0)),
                                                                     pyramid_part((SPAWN[0] - 40.0, 0.0, SPAWN[2]), SPAWN, 20.0)], SPAWN, m_sp)))
    # Gate_Side: a thin plate (4 cm) on the inner box's -X face.
    gc = (ic[0] - ih[0], ic[1], ic[2])
    roots.append(G.node("Gate_Side", gc, G.mesh("Gate_Side", [box_part(gc, (2.0, ih[1], ih[2]))], gc, m_gate)))
    if len(lay["holes"]) > 1:
        kids = []
        for i, h in enumerate(lay["holes"]):
            kids.append(G.node("Hole_%d" % i, h[0], G.mesh("Hole_%d" % i, [box_part(h[0], h[1], h[2])], h[0], m_hole)))
        roots.append(G.node("Holes", None, None, kids))
    path = os.path.join(OUT, "SpotBox_%s.glb" % kind)
    G.write(path, roots, "SpotBox_" + kind)
    if verbose:
        print("%s -> %s" % (kind, path))
        print("  InnerBox  centre (%.1f, %.1f, %.1f) cm, size %.2f x %.2f x %.2f m, X from %.1f to %.1f cm" % (ic + tuple(2 * v / 100 for v in ih) + (ic[0] - ih[0], ic[0] + ih[0])))
        print("  OuterArea centre (%.1f, %.1f) cm, size %.2f x %.2f m, X from %.1f to %.1f cm" % (oc[0], oc[1], 2 * oh[0] / 100, 2 * oh[1] / 100, oc[0] - oh[0], oc[0] + oh[0]))
        print("  SpawnPoint (%.0f, %.0f, %.0f) cm facing -X;  Gate_Side X = %.1f cm" % (SPAWN + (gc[0],)))
    return path


if __name__ == "__main__":
    for k in ("Town", "Castle", "Village"):
        make(k, "--print" in sys.argv)
