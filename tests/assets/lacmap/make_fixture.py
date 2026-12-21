#!/usr/bin/env python3
"""Sinh fixture lacmap tong hop cho ctest te_cooker_lacmap (tools/cooker/import_lacmap.cpp).

Bo cuc giong assets/maps/ cua lacduong-threejs (pipeline/maps.py) nhung ti hon: 1 zone "mini" gom
- wall: solid, co lightmap trang 0, 2 instance (instance 2 co lightmap ST rieng), co specular (backdrops.specular)
- shu_leaf: solid, ten khop /shu/ -> cat alpha, wind, mask glow
- ground: terrain splat (control + 1 lop), lightmap trang 0
- pool: water, page -1
- sky: kind sky -> cooker bo qua
- edge (apron, cao do -2..4 -> bed depth cho nuoc), 1 lop nui nen (backdrop), SkyCube trong sky.json,
  environment/mini.json 4 profile (ban ngay co anh troi) + 2 nhom lightmap (nhom 1 = bake dem),
  water/mini.json + water/profiles.json: pool kind "depth" (2 normal map song va 6 mat cubemap).
Chay: python -I tests/assets/lacmap/make_fixture.py  (ghi vao thu muc chua script; file sinh ra commit kem).
"""
import json
import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))


def png(path, w, h, rgba):
    """rgba: list (r,g,b,a) theo hang."""
    raw = b''.join(b'\x00' + bytes(v for px in rgba[y * w:(y + 1) * w] for v in px) for y in range(h))

    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)

    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
    data += chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)


def checker(w, h, a, b, alpha=255):
    return [(a if (x // 2 + y // 2) % 2 == 0 else b) + (alpha,) for y in range(h) for x in range(w)]


def main():
    tex = os.path.join(HERE, 'tex')
    env = os.path.join(HERE, 'environment')
    png(os.path.join(tex, 'wall.png'), 8, 8, checker(8, 8, (200, 190, 170), (120, 110, 100)))
    png(os.path.join(tex, 'leaf.png'), 8, 8, [(40, 140, 50, 255 if (x - 4) ** 2 + (y - 4) ** 2 < 12 else 0) for y in range(8) for x in range(8)])
    png(os.path.join(tex, 'glow.png'), 8, 8, [(255 if x < 4 else 0, 120 if x < 4 else 0, 20, 255) for y in range(8) for x in range(8)])
    png(os.path.join(tex, 'ctrl.png'), 8, 8, [(255, 0, 0, 0) for _ in range(64)])
    png(os.path.join(tex, 'grass.png'), 8, 8, checker(8, 8, (60, 120, 40), (50, 100, 35)))
    png(os.path.join(tex, 'lit.png'), 16, 16, [(int(255 * x / 15), int(255 * x / 15), int(200 * x / 15), 255) for y in range(16) for x in range(16)])
    png(os.path.join(tex, 'mask.png'), 16, 16, [(255 if y < 8 else 60, 0, 0, 255) for y in range(16) for x in range(16)])
    png(os.path.join(tex, 'lit_night.png'), 16, 16, [(20, 24, int(90 * y / 15), 255) for y in range(16) for x in range(16)])
    png(os.path.join(tex, 'mask_night.png'), 16, 16, [(200 if x < 8 else 30, 0, 0, 255) for y in range(16) for x in range(16)])
    png(os.path.join(tex, 'wave.png'), 8, 8, [(128 + (10 if (x + y) % 2 else -10), 128, 255, 255) for y in range(8) for x in range(8)])
    png(os.path.join(tex, 'wave2.png'), 8, 8, [(128, 128 + (12 if x % 2 else -12), 255, 255) for y in range(8) for x in range(8)])
    png(os.path.join(tex, 'bd.png'), 16, 8, [(90, 120, 200, 255 if y < 6 else 0) for y in range(8) for x in range(16)])
    png(os.path.join(env, '35000009.png'), 32, 8, [(40 + 20 * y, 80 + 15 * y, 200, 255) for y in range(8) for x in range(32)])

    # --- bin: quad (4 dinh) pos/nor/uv/uv2 + index; edge: vanh 8 dinh ---
    bin_ = bytearray()

    def put_f32(vals):
        off = len(bin_)
        bin_.extend(struct.pack('<%df' % len(vals), *vals))
        return off

    def put_u32(vals):
        off = len(bin_)
        bin_.extend(struct.pack('<%dI' % len(vals), *vals))
        return off

    quad_pos = [-1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1]
    quad_nor = [0, 1, 0] * 4
    quad_uv = [0, 0, 1, 0, 1, 1, 0, 1]
    quad_uv2 = [0.1, 0.1, 0.9, 0.1, 0.9, 0.9, 0.1, 0.9]
    quad_idx = [0, 2, 1, 0, 3, 2]
    p = put_f32(quad_pos)
    n = put_f32(quad_nor)
    u = put_f32(quad_uv)
    u2 = put_f32(quad_uv2)
    i = put_u32(quad_idx)
    # apron: vanh ngoai (2 quad)
    edge_pos = [-12, 0, -12, 12, 0, -12, 12, 0, 12, -12, 0, 12, -8, 0, -8, 8, 0, -8, 8, 0, 8, -8, 0, 8]
    edge_idx = [0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7]
    ep = put_f32(edge_pos)
    ei = put_u32(edge_idx)

    def mat4(tx, ty, tz, s=1.0):
        return [s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, tx, ty, tz, 1]

    attributes = [[[p, 4], [n, 4], [u, 4], [u2, 4]]]
    materials = {
        'wall': {'name': 'wall', 'kind': 'solid', 'shaderRef': 'Mobile/Diffuse', 'map': 'wall.png', 'st': [1, 1, 0, 0]},
        'shu_leaf': {'name': 'shu_leaf', 'kind': 'solid', 'shaderRef': 'Nature/Tree', 'map': 'leaf.png', 'st': [1, 1, 0, 0],
                     'wind': True, 'mask': 'glow.png'},
        'ground': {'name': 'ground', 'kind': 'ground', 'shaderRef': 'Terrain', 'control': 'ctrl.png',
                   'layers': ['grass.png', None, None, None], 'st': [[4, 4, 0, 0], [1, 1, 0, 0], [1, 1, 0, 0], [1, 1, 0, 0]]},
        'pool': {'name': 'pool', 'kind': 'water', 'shaderRef': 'Water/Simple', 'color': [0.1, 0.4, 0.3, 1.0]},
        'sky': {'name': 'SkyCube', 'kind': 'sky', 'shaderRef': 'Skybox/Cube'},
    }
    draws = [
        [0, [i, 6], 'wall', 0, [mat4(0, 0, 0) + [1, 1, 0, 0], mat4(5, 0, 0) + [0.5, 0.5, 0.5, 0]]],
        [0, [i, 6], 'shu_leaf', 0, [mat4(0, 2, 0)]],
        [0, [i, 6], 'ground', 0, [mat4(0, -0.1, 0, 8)]],
        [0, [i, 6], 'pool', -1, [mat4(-5, 0, 0)]],
        [0, [i, 6], 'sky', -1, [mat4(0, 0, 0, 100)]],
    ]
    data = {
        'name': 'mini', 'frame': [0, 0, 0, 20],
        'edge': {'xz': [-12, -12, 24], 'height': [-2, 4], 'position': [ep, 8], 'index': [ei, 24], 'seams': []},
        'materials': materials, 'attributes': attributes, 'draws': draws,
        'owners': [None] * len(draws), 'lights': [['lit.png', 'mask.png']],
        'stats': {'draws': len(draws), 'water': 1},
    }
    with open(os.path.join(HERE, 'mini.json'), 'w', encoding='utf-8') as f:
        json.dump(data, f, separators=(',', ':'))
    with open(os.path.join(HERE, 'mini.bin'), 'wb') as f:
        f.write(bin_)

    profiles = {}
    names = ['NIGHT', 'DAWN', 'DAY', 'DUSK']
    for slot in range(4):
        profiles[str(slot)] = {'ref': 'p%d' % slot, 'name': 'MINI_' + names[slot], 'sky': 35000009 if slot == 2 else 0,
                               'lut': 42 if slot in (2, 3) else None, 'sun': [0.8, 1.0, 0.886, 0.741], 'group': 0}
    environment = {
        'lut': True,
        'mode': 'cycle', 'schedule': [[4, 1, 1], [8, 2, 1], [16, 3, 1], [20, 0, 1]], 'profiles': profiles,
        'groups': [{'pages': [['lit.png', 'mask.png']]}, {'pages': [['lit_night.png', 'mask_night.png']]}], 'supported': ['clear'],
        'lights': [{'kind': 1, 'forward': [-0.5, -0.6, 0.6], 'rgb': [1.0, 0.9, 0.8], 'intensity': 1.2}],
        'settings': {'fog': True, 'color': [0.39, 0.55, 1.0, 1.0], 'mode': 3, 'density': 0.0282, 'start': 30, 'end': 50},
    }
    with open(os.path.join(env, 'mini.json'), 'w', encoding='utf-8') as f:
        json.dump(environment, f, separators=(',', ':'))
    colors = [[0.06, 0.08, 0.26, 1], [0.2, 0.7, 1.0, 1], [0.39, 0.55, 1.0, 1], [0.5, 0.31, 0.11, 1]]
    bprofiles = {}
    for slot in range(4):
        bprofiles['p%d' % slot] = {
            'name': 'MINI_' + names[slot], 'color': colors[slot], 'mountains': [0.93, 0.94, 1.0, 1.0],
            'fog': {'High': {'density': 0.0282, 'start': 30, 'end': 50}, 'Medium': {'density': 0.0282, 'start': 30, 'end': 50},
                    'Low': {'density': 0.001, 'start': 30, 'end': 80}}}
    backdrops = {
        'scenes': {'mini': {
            'settings': {'fog': True, 'color': [0.39, 0.55, 1.0, 1.0], 'mode': 3, 'density': 0.0282, 'start': 30, 'end': 50,
                         'ambient': [0.63, 0.76, 0.93, 1.5], 'intensity': 1.5},
            'layers': [{'mesh': 'm1', 'materials': ['bd1'], 'matrix': mat4(0, -5, 0, 3)}],
            'slots': {'0': 'p0', '1': 'p1', '2': 'p2', '3': 'p3'}}},
        'meshes': {'m1': {'xyz': [-10, 0, -10, 10, 0, -10, 10, 8, -10, -10, 8, -10], 'uv': [0, 1, 1, 1, 1, 0, 0, 0],
                          'rgba': [255, 255, 255, 255] * 4, 'parts': [[0, 1, 2, 0, 2, 3]]}},
        'materials': {'bd1': {'name': 'mountains', 'kind': 'mountains', 'main': {'file': 'bd.png', 'st': [1, 1, 0, 0]},
                              'tint': [1, 1, 1, 1]}},
        'profiles': bprofiles,
        'specular': {'wall': {'main': [1, 1, 1], 'spec': [0.34, 0.32, 0.28], 'key': [2.2, 1.0, -1.65], 'fill': [-100, 100, 100],
                              'params': [1, 1, 14.9, 1], 'strength': 0}},
    }
    with open(os.path.join(env, 'backdrops.json'), 'w', encoding='utf-8') as f:
        json.dump(backdrops, f, separators=(',', ':'))
    png(os.path.join(env, '42.png'), 1024, 32, [(x % 32 * 8, (31 - y) * 8, x // 32 * 8, 255)
                                              for y in range(32) for x in range(1024)])
    with open(os.path.join(env, 'textures.json'), 'w', encoding='utf-8') as f:
        json.dump({'35000009': {'url': 'maps/environment/35000009.png'}, '42': {'url': 'maps/environment/42.png'}}, f)
    water = os.path.join(HERE, 'water')
    os.makedirs(water, exist_ok=True)
    for face in range(6):
        png(os.path.join(water, 'test-%d.png' % face), 4, 4,
            [(20 + 30 * face, x * 64, y * 64, 255) for y in range(4) for x in range(4)])
    with open(os.path.join(water, 'mini.json'), 'w', encoding='utf-8') as f:
        json.dump({'pool': {'cube': {'prefix': 'test', 'size': 4}, 'property': '_EnvCube', 'wave': None,
                            'speed': [0.03, 0.02, 0.03, 0]}}, f)
    with open(os.path.join(water, 'profiles.json'), 'w', encoding='utf-8') as f:
        json.dump({'shaders': {'Water/Simple': {'name': 'FX/Water_WithColorDepth', 'kind': 'depth', 'programs': 8}},
                   'materials': {'pool': {'shader': 'Water/Simple', 'kind': 'depth', 'name': 'pool',
                                          'a': {'file': 'wave.png', 'st': [0.02, 0.02, -0.02, 0]},
                                          'b': {'file': 'wave2.png', 'st': [0.02, 0.02, 0.02, 0]},
                                          'color': [0.1, 0.4, 0.3, 1.0], 'bump': [0.3, -0.6, -0.65, 1.2857],
                                          'optical': [2.1, 3.43, 0, 600], 'reflection': [0.075, 0.124, 0.301, 1]}},
                   'paint': {}, 'city': {}}, f)
    with open(os.path.join(HERE, 'cutouts.json'), 'w', encoding='utf-8') as f:
        json.dump({'values': {'shu_leaf': 0.4}, 'opaque': {'Mobile/Diffuse': 'opaque'}}, f)
    # SkyCube: hop 8 dinh
    cube_xyz = []
    cube_uv = []
    for k in range(8):
        x, y, z = (k & 1) * 2 - 1, ((k >> 1) & 1) * 2 - 1, ((k >> 2) & 1) * 2 - 1
        cube_xyz += [x, y, z]
        cube_uv += [(k & 1), ((k >> 1) & 1)]
    cube_idx = [0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3]
    with open(os.path.join(HERE, 'sky.json'), 'w', encoding='utf-8') as f:
        json.dump({'SkyCube': [cube_xyz, cube_uv, cube_idx]}, f)
    print('fixture lacmap:', HERE)


if __name__ == '__main__':
    main()
