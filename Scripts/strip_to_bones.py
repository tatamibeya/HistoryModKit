"""Make a bones-only reference .glb from a .glb exported by UE (e.g. SK_Mannequin with the built-in glTF exporter).
Keeps: nodes (names, hierarchy, rest transforms), the skin (joints, inverse bind matrices), scene.
Drops: meshes, materials, textures, images, samplers, animations, cameras, extras, and every buffer byte not needed.
Usage: python -I strip_to_bones.py <in.glb> <out.glb> [bones.json]
bones.json (optional): writes [{"Name":..,"Parent":..}] for the joints, to diff with the kit's MannequinSkeleton.json."""
import json, struct, sys

def read_glb(p):
    d = open(p, 'rb').read()
    magic, ver, length = struct.unpack_from('<III', d, 0)
    if magic != 0x46546C67 or ver != 2 or length != len(d): sys.exit('not a glTF 2.0 .glb')
    jl, jt = struct.unpack_from('<II', d, 12)
    g = json.loads(d[20:20 + jl])
    b = b''
    if 20 + jl + 8 <= len(d):
        bl, bt = struct.unpack_from('<II', d, 20 + jl)
        if bt == 0x004E4942: b = d[28 + jl:28 + jl + bl]
    return g, b

def pad4(x, c=b'\x00'): return x + c * ((4 - len(x) % 4) % 4)

def main(src, dst):
    g, b = read_glb(src)
    skins = g.get('skins', [])
    if len(skins) != 1: sys.exit(f'expected exactly 1 skin, found {len(skins)}')
    skin = skins[0]
    out_bin = b''
    new_acc, new_views = [], []
    if 'inverseBindMatrices' in skin:
        a = g['accessors'][skin['inverseBindMatrices']]
        v = g['bufferViews'][a['bufferView']]
        start = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        n = a['count'] * 64
        if v.get('byteStride', 64) not in (0, 64): sys.exit('strided inverse bind matrices not supported')
        out_bin = b[start:start + n]
        new_views.append({'buffer': 0, 'byteOffset': 0, 'byteLength': n})
        new_acc.append({'bufferView': 0, 'componentType': 5126, 'count': a['count'], 'type': 'MAT4'})
        skin = dict(skin, inverseBindMatrices=0)
    keep = ('name', 'children', 'translation', 'rotation', 'scale', 'matrix')
    nodes = [{k: n[k] for k in keep if k in n} for n in g['nodes']]
    out = {'asset': {'version': '2.0', 'generator': 'History MOD kit: strip_to_bones.py',
                     'copyright': 'Bones derived from Unreal Engine template content (Epic Games). See the README.'},
           'scene': 0, 'scenes': [{'nodes': g['scenes'][g.get('scene', 0)]['nodes']}],
           'nodes': nodes, 'skins': [{k: skin[k] for k in ('joints', 'inverseBindMatrices', 'skeleton', 'name') if k in skin}]}
    if new_acc:
        out['accessors'] = new_acc; out['bufferViews'] = new_views
        out['buffers'] = [{'byteLength': len(pad4(out_bin))}]
    j = pad4(json.dumps(out, separators=(',', ':'), ensure_ascii=False).encode(), b' ')
    body = struct.pack('<I', len(j)) + b'JSON' + j
    if out_bin: body += struct.pack('<I', len(pad4(out_bin))) + b'BIN\x00' + pad4(out_bin)
    open(dst, 'wb').write(struct.pack('<III', 0x46546C67, 2, 12 + len(body)) + body)
    names = [g['nodes'][i].get('name', '?') for i in skin['joints']]
    if len(sys.argv) > 3:
        parent = {}
        for i, n in enumerate(g['nodes']):
            for c in n.get('children', []): parent[c] = i
        rows = [{'Name': g['nodes'][i].get('name', '?'), 'Parent': g['nodes'][parent[i]].get('name', '') if i in parent and parent[i] in skin['joints'] else ''} for i in skin['joints']]
        json.dump(rows, open(sys.argv[3], 'w'), indent=1)
    print(f'{dst}: {len(names)} joints, {len(nodes)} nodes, meshes/materials/images removed')
    print('joints:', ', '.join(names))

if __name__ == '__main__': main(sys.argv[1], sys.argv[2])
