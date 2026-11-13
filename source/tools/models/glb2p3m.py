#!/usr/bin/env python3
"""v8.74: convert a .glb console model to PS Play's compact .p3m + JPEG base-colour textures.
Usage: glb2p3m.py in.glb out_dir key [--size 2.6] [--yaw 0] [--height 0] [--tex 1024] [--pca 1] [--flip 1] [--roll deg]
 - walks the glTF scene (node matrices / TRS applied to positions and normals)
 - one submesh per material: base colour texture (metal-roughness or specular-glossiness), its texCoord set, colour factor
 - texture -> JPEG (largest side --tex); normal / metal-roughness maps are not used by the console renderer
 - model centred on x/z, standing on y = 0, largest horizontal side scaled to --size (or height to --height), turned by --yaw
.p3m: 'P3M1', u32 nsub; per submesh: u32 nverts, u32 nidx, f32 factor[4], char tex[64]; then f32 x8 per vertex
      (pos, normal, uv) and u32 indices."""
import io, json, math, os, struct, sys
import numpy as np
from PIL import Image

def load(path):
    b = open(path, 'rb').read()
    jl = struct.unpack('<I', b[12:16])[0]
    j = json.loads(b[20:20 + jl])
    bin_off = 20 + jl
    bl = struct.unpack('<I', b[bin_off:bin_off + 4])[0]
    return j, b[bin_off + 8:bin_off + 8 + bl]

CT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}

def accessor(j, binb, i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    dt = np.dtype(CT[a['componentType']]); n = NC[a['type']]
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride', 0) or dt.itemsize * n
    raw = np.frombuffer(binb, dtype=np.uint8, count=stride * (a['count'] - 1) + dt.itemsize * n, offset=off)
    out = np.lib.stride_tricks.as_strided(raw, shape=(a['count'], dt.itemsize * n), strides=(stride, 1)).copy()
    arr = out.view(dt).reshape(a['count'], n).astype(np.float64 if dt == np.float32 else np.int64)
    if a.get('normalized') and dt != np.float32:
        arr = arr / float(np.iinfo(dt).max)
    return arr

def node_matrix(n):
    if 'matrix' in n:
        return np.array(n['matrix'], dtype=np.float64).reshape(4, 4).T
    t = np.array(n.get('translation', [0, 0, 0]), dtype=np.float64)
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    s = np.array(n.get('scale', [1, 1, 1]), dtype=np.float64)
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4); m[:3, :3] = r * s; m[:3, 3] = t
    return m

def material_info(j, mi):
    if mi is None: return None, 0, [0.8, 0.8, 0.8, 1.0]
    m = j['materials'][mi]
    sg = m.get('extensions', {}).get('KHR_materials_pbrSpecularGlossiness')
    if sg:
        t = sg.get('diffuseTexture'); f = sg.get('diffuseFactor', [1, 1, 1, 1])
    else:
        pbr = m.get('pbrMetallicRoughness', {})
        t = pbr.get('baseColorTexture'); f = pbr.get('baseColorFactor', [1, 1, 1, 1])
    if t is None: return None, 0, f
    return j['textures'][t['index']].get('source'), t.get('texCoord', 0), f

def main():
    src, outd, key = sys.argv[1], sys.argv[2], sys.argv[3]
    opt = {'--size': 2.6, '--yaw': 0.0, '--height': 0.0, '--tex': 1024, '--pca': 0.0, '--flip': 0.0, '--roll': 0.0}
    for i in range(4, len(sys.argv) - 1, 2): opt[sys.argv[i]] = float(sys.argv[i + 1])
    j, binb = load(src)
    subs = {}  # material -> lists
    def walk(ni, parent):
        n = j['nodes'][ni]; m = parent @ node_matrix(n)
        if 'mesh' in n:
            nm = np.linalg.inv(m[:3, :3]).T
            for p in j['meshes'][n['mesh']]['primitives']:
                if p.get('mode', 4) != 4: continue
                pos = accessor(j, binb, p['attributes']['POSITION'])
                nrm = accessor(j, binb, p['attributes']['NORMAL']) if 'NORMAL' in p['attributes'] else np.tile([0, 1, 0], (len(pos), 1))
                img, tc, fac = material_info(j, p.get('material'))
                uvk = 'TEXCOORD_%d' % tc
                uv = accessor(j, binb, p['attributes'][uvk]) if uvk in p['attributes'] else np.zeros((len(pos), 2))
                idx = accessor(j, binb, p['indices']).reshape(-1) if 'indices' in p else np.arange(len(pos))
                pw = (np.c_[pos, np.ones(len(pos))] @ m.T)[:, :3]
                nw = nrm @ nm.T; nw /= np.linalg.norm(nw, axis=1, keepdims=True) + 1e-12
                if np.linalg.det(m[:3, :3]) < 0: idx = idx.reshape(-1, 3)[:, ::-1].reshape(-1)  # mirrored node
                s = subs.setdefault(p.get('material', -1), {'p': [], 'n': [], 'uv': [], 'i': [], 'cnt': 0, 'img': img, 'fac': fac})
                s['p'].append(pw); s['n'].append(nw); s['uv'].append(uv); s['i'].append(idx + s['cnt']); s['cnt'] += len(pos)
        for c in n.get('children', []): walk(c, m)
    scene = j.get('scenes', [{}])[j.get('scene', 0)]
    for r in scene.get('nodes', []): walk(r, np.eye(4))
    allp = np.concatenate([np.concatenate(s['p']) for s in subs.values()])
    yaw = math.radians(opt['--yaw']); cy, sy = math.cos(yaw), math.sin(yaw)
    R = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    if opt['--pca']:  # a model saved tilted: longest axis -> y (height), middle -> x (width), shortest -> z (thickness)
        cen = allp - allp.mean(0)
        w, v = np.linalg.eigh(cen.T @ cen)
        order = np.argsort(w)[::-1]
        A = np.array([v[:, order[1]], v[:, order[0]], v[:, order[2]]])
        if np.linalg.det(A) < 0: A[2] = -A[2]
        if opt['--flip']: A = np.array([-A[0], -A[1], A[2]])  # upside down: turn 180 degrees in its own plane
        R = R @ A
    if opt['--roll']:  # turn in the front plane (around z), degrees counter-clockwise as seen from the front
        rl = math.radians(opt['--roll']); cr, sr = math.cos(rl), math.sin(rl)
        R = np.array([[cr, -sr, 0], [sr, cr, 0], [0, 0, 1]]) @ R
    allp = allp @ R.T
    lo, hi = allp.min(0), allp.max(0)
    scale = opt['--height'] / (hi[1] - lo[1]) if opt['--height'] > 0 else opt['--size'] / max(hi[0] - lo[0], hi[2] - lo[2])
    shift = np.array([-(lo[0] + hi[0]) / 2, -lo[1], -(lo[2] + hi[2]) / 2])
    os.makedirs(outd, exist_ok=True)
    out = io.BytesIO(); out.write(b'P3M1'); out.write(struct.pack('<I', len(subs)))
    blobs = []; texbytes = 0; ntri = 0; written = set()
    for k, (mi, s) in enumerate(sorted(subs.items(), key=lambda kv: kv[0])):
        p = (np.concatenate(s['p']) @ R.T + shift) * scale
        n = np.concatenate(s['n']) @ R.T
        uv = np.concatenate(s['uv']); idx = np.concatenate(s['i']).astype(np.uint32)
        tex = ''
        if s['img'] is not None:  # one JPEG per image, shared by the materials that use it
            tex = '%s_img%d.jpg' % (key, s['img'])
            if not os.path.exists(os.path.join(outd, tex)) or tex not in written:
                im = j['images'][s['img']]; bv = j['bufferViews'][im['bufferView']]
                data = binb[bv.get('byteOffset', 0):bv.get('byteOffset', 0) + bv['byteLength']]
                img = Image.open(io.BytesIO(data)).convert('RGB')
                ts = int(opt['--tex'])
                if max(img.size) > ts: img.thumbnail((ts, ts), Image.LANCZOS)
                img.save(os.path.join(outd, tex), quality=88)
                texbytes += os.path.getsize(os.path.join(outd, tex)); written.add(tex)
        fac = (list(s['fac']) + [1, 1, 1, 1])[:4]
        out.write(struct.pack('<II4f64s', len(p), len(idx), *fac, tex.encode()))
        blobs.append(np.c_[p, n, uv].astype(np.float32).tobytes() + idx.tobytes())
        ntri += len(idx) // 3
    for bb in blobs: out.write(bb)
    open(os.path.join(outd, key + '.p3m'), 'wb').write(out.getvalue())
    ext = (hi - lo) * scale
    print('%-5s %2d gruppi  %6d triangoli  mesh %.2f MB  texture %.2f MB  misure %.2f x %.2f x %.2f' %
          (key, len(subs), ntri, len(out.getvalue()) / 1e6, texbytes / 1e6, ext[0], ext[1], ext[2]))

if __name__ == '__main__':
    main()
