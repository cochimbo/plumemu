#!/usr/bin/env python3
"""Makes nintendo/assets/models/gameboyadvance-cartridge.glb from the file Vxcl published.

"Gameboy Advance Cartridge" by Vxcl (https://sketchfab.com/vxclhd), CC BY 4.0:
https://sketchfab.com/3d-models/gameboy-advance-cartridge-38c1e6702e5d4f21af1d0930689b1d10

Keeps the shell (two meshes) and its label, leaves out the board and the screws inside,
shrinks the textures to 1024 pixels (JPEG) and drops the metallic/roughness maps.

    python3 tools/models/prepare_gba_cartridge.py gameboy_advance_cartridge.glb out.glb
"""
import io
import json
import struct
import sys

from PIL import Image

KEEP_MESHES = [0, 1, 2]


def main(src, dst):
    data = open(src, 'rb').read()
    jlen = struct.unpack('<I', data[12:16])[0]
    j = json.loads(data[20:20 + jlen])
    bin0 = 20 + jlen + 8
    blob = data[bin0:]

    def view(i):
        v = j['bufferViews'][i]
        return blob[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']]

    # Which textures the kept materials read.
    mats = sorted({j['meshes'][m]['primitives'][0]['material'] for m in KEEP_MESHES})
    used = set()
    for mi in mats:
        m = j['materials'][mi]
        p = m['pbrMetallicRoughness']
        p.pop('metallicRoughnessTexture', None)
        if 'baseColorTexture' in p:
            used.add(p['baseColorTexture']['index'])
        if 'normalTexture' in m:
            used.add(m['normalTexture']['index'])

    out = bytearray()
    views, accessors, images, textures = [], [], [], []

    def add_view(raw):
        while len(out) % 4:
            out.append(0)
        views.append({'buffer': 0, 'byteOffset': len(out), 'byteLength': len(raw)})
        out.extend(raw)
        return len(views) - 1

    amap = {}

    def add_accessor(ai, target):
        if ai in amap:
            return amap[ai]
        a = dict(j['accessors'][ai])
        v = j['bufferViews'][a['bufferView']]
        count_bytes = None
        raw = view(a['bufferView'])
        a['bufferView'] = add_view(raw)
        if target:
            views[a['bufferView']]['target'] = target
        if 'byteStride' in v:
            views[a['bufferView']]['byteStride'] = v['byteStride']
        accessors.append(a)
        amap[ai] = len(accessors) - 1
        return amap[ai]

    meshes = []
    for mi in KEEP_MESHES:
        prim = j['meshes'][mi]['primitives'][0]
        np_ = {'attributes': {k: add_accessor(v, 34962) for k, v in prim['attributes'].items()},
               'indices': add_accessor(prim['indices'], 34963), 'material': mats.index(prim['material'])}
        meshes.append({'name': j['meshes'][mi]['name'], 'primitives': [np_]})

    tmap = {}
    for ti in sorted(used):
        src_img = j['images'][j['textures'][ti]['source']]
        im = Image.open(io.BytesIO(view(src_img['bufferView'])))
        im.thumbnail((1024, 1024))
        buf = io.BytesIO()
        if im.mode == 'RGBA' and im.getextrema()[3][0] < 255:
            im.save(buf, 'PNG')
            mime = 'image/png'
        else:
            im.convert('RGB').save(buf, 'JPEG', quality=88)
            mime = 'image/jpeg'
        images.append({'bufferView': add_view(buf.getvalue()), 'mimeType': mime})
        textures.append({'sampler': 0, 'source': len(images) - 1})
        tmap[ti] = len(textures) - 1

    materials = []
    for mi in mats:
        m = json.loads(json.dumps(j['materials'][mi]))
        p = m['pbrMetallicRoughness']
        if 'baseColorTexture' in p:
            p['baseColorTexture']['index'] = tmap[p['baseColorTexture']['index']]
        if 'normalTexture' in m:
            m['normalTexture']['index'] = tmap[m['normalTexture']['index']]
        materials.append(m)

    # Nodes: the shell's and the label's, with their transforms as in the file.
    keep_nodes = {}
    nodes = []
    def node_of(ni, parent_chain):
        pass
    # Flatten: find each kept mesh's node and the product of its parents' matrices.
    import numpy as np
    def mat(n):
        if 'matrix' in n:
            return np.array(n['matrix']).reshape(4, 4).T
        return np.eye(4)
    parent = {}
    for i, n in enumerate(j['nodes']):
        for c in n.get('children', []):
            parent[c] = i
    for i, n in enumerate(j['nodes']):
        if n.get('mesh') in KEEP_MESHES:
            m = np.eye(4)
            k = i
            while k is not None:
                m = mat(j['nodes'][k]) @ m
                k = parent.get(k)
            nodes.append({'mesh': KEEP_MESHES.index(n['mesh']), 'matrix': [float(x) for x in m.T.flatten()]})

    asset = dict(j['asset'])
    asset['extras'] = dict(asset.get('extras', {}))
    asset['extras']['changes'] = 'board and screws left out, textures reduced to 1024 pixels'
    g = {'asset': asset, 'scene': 0, 'scenes': [{'nodes': list(range(len(nodes)))}], 'nodes': nodes, 'meshes': meshes,
         'materials': materials, 'textures': textures, 'images': images, 'samplers': j.get('samplers', [{}]),
         'accessors': accessors, 'bufferViews': views, 'buffers': [{'byteLength': len(out)}]}
    js = json.dumps(g, separators=(',', ':')).encode()
    while len(js) % 4:
        js += b' '
    while len(out) % 4:
        out.append(0)
    total = 12 + 8 + len(js) + 8 + len(out)
    with open(dst, 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, total))
        f.write(struct.pack('<II', len(js), 0x4E4F534A) + js)
        f.write(struct.pack('<II', len(out), 0x004E4942) + bytes(out))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
