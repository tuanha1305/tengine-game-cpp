#!/usr/bin/env python3
"""Sinh ground.glb (fixture tong hop, chi thu vien chuan): mat dat 40 x 40 m tai y = 0 (material 'terrain_splat') + san
nang 10 x 10 m tai y = 1 (x 5..15, z 0..10, material 'floor_stone') + mai 10 x 10 m tai y = 5 (x -15..-5, 'roof').
Dung cho ctest te_cooker_ground_spawns: ray do nen phai lay san (<= 2,5 m tren dat), bo mai."""
import json
import struct

verts, idx = [], []


def quad(x0, z0, x1, z1, y):
    b = len(verts)
    verts.extend([(x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)])
    idx.extend([b, b + 2, b + 1, b, b + 3, b + 2])  # CCW nhin tu tren (+Y)
    return len(idx) - 6


prims = []
for name, (x0, z0, x1, z1, y) in [("terrain_splat", (-20, -20, 20, 20, 0)), ("floor_stone", (5, 0, 15, 10, 1)),
                                  ("roof", (-15, -15, -5, -5, 5))]:
    first = quad(x0, z0, x1, z1, y)
    prims.append((name, first, 6))

pos = b"".join(struct.pack("<3f", *v) for v in verts)
nrm = b"".join(struct.pack("<3f", 0, 1, 0) for _ in verts)
ind = b"".join(struct.pack("<H", i) for i in idx)
blob = pos + nrm + ind
while len(blob) % 4:
    blob += b"\0"
mins = [min(v[i] for v in verts) for i in range(3)]
maxs = [max(v[i] for v in verts) for i in range(3)]
gltf = {
    "asset": {"version": "2.0", "generator": "TEngine tests/assets/gltf/make_ground.py"},
    "scene": 0, "scenes": [{"nodes": [0]}],
    "nodes": [{"name": "ground", "mesh": 0}],
    "materials": [{"name": n, "pbrMetallicRoughness": {"baseColorFactor": [c, c, c, 1], "metallicFactor": 0}}
                  for n, c in [("terrain_splat", 0.4), ("floor_stone", 0.7), ("roof", 0.5)]],
    "meshes": [{"name": "ground", "primitives": [
        {"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2 + k, "material": k} for k in range(3)]}],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": len(verts), "type": "VEC3", "min": mins, "max": maxs},
        {"bufferView": 1, "componentType": 5126, "count": len(verts), "type": "VEC3"},
    ] + [{"bufferView": 2, "byteOffset": first * 2, "componentType": 5123, "count": n, "type": "SCALAR"}
         for _, first, n in prims],
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": len(pos), "target": 34962},
        {"buffer": 0, "byteOffset": len(pos), "byteLength": len(nrm), "target": 34962},
        {"buffer": 0, "byteOffset": len(pos) + len(nrm), "byteLength": len(ind), "target": 34963},
    ],
    "buffers": [{"byteLength": len(blob)}],
}
js = json.dumps(gltf, separators=(",", ":")).encode()
while len(js) % 4:
    js += b" "
out = b"glTF" + struct.pack("<II", 2, 12 + 8 + len(js) + 8 + len(blob))
out += struct.pack("<I", len(js)) + b"JSON" + js + struct.pack("<I", len(blob)) + b"BIN\0" + blob
with open("ground.glb", "wb") as f:
    f.write(out)
print(len(out), "byte")
