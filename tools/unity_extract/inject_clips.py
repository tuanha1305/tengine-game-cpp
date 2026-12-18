#!/usr/bin/env python3
"""inject_clips.py - ghep clip Unity (JSON do lacduong-threejs giai ma) vao GLB tham chieu thanh animation glTF.

GLB trong resource3d chi co skin + inverse bind, khong co clip, va da bo cac node cha khong bien dang (vd `Bip01`,
noi giu huong dung + root motion). Clip JSON (pipeline/clips.py cua lacduong-threejs) co track theo duong dan xuong
(`Bip01/Bip01 Pelvis/...`), key Hermite (hoac quaternion nen), truc da doi sang glTF giong GLB. Script nay:
  1. dung lai cac node thieu tu duong dan track, gan node goc cu (vd `Bip01 Pelvis`) vao dung cha;
  2. dat TRS bind cua moi node co track = frame 0 cua clip dau tien (tu the nghi Unity, dung thang);
  3. lay mau Hermite deu theo rate goc cua clip (25 fps) -> sampler LINEAR, ghi animation vao GLB moi.
Chi dung thu vien chuan. GLB ket qua la tai nguyen THAM CHIEU (resource3d), khong commit, khong phat hanh.

NPC nhieu part (than + vu khi/toc/mat, moi part 1 GLB cung rig): `--part <glb>` lap lai -> ghep vao GLB goc: skin hop nhat
(joint theo ten, JOINTS_0 cua part duoc danh lai so), primitive + material/texture cua part them vao mesh than -> cooker ra
1 skeleton, renderer 1 skin instance cho ca NPC.
Part khong skin: `--part-bone part.glb=Bip01/.../Weapon_R/X` gan vao 1 node (skin 1 joint, trong so 1 - lacduong `attached`);
`--part-transform part.glb=<16 so>` + `--root-transform <16 so>` cho mo hinh tinh (lacduong `rootTransform x part.transform`).
`--texture part.glb:0=anh.png` thay texture mau cua primitive (bang vat lieu actor-materials cua lacduong).

Dung:
  python inject_clips.py --glb in.glb --out out.glb --clip idle=50009189.json --clip run=50009187.json
  python inject_clips.py --glb than.glb --part vukhi.glb --part toc.glb --out out.glb --manifest clips.json --prefab N
  python inject_clips.py --glb in.glb --out out.glb --manifest <thu muc decode_clips.py>/clips.json --prefab 10000016
"""
import argparse
import json
import math
import os
import struct
import sys

GLB_MAGIC = b"glTF"
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942
F32 = 5126
ROLE_ORDER = ["idle", "walk", "run", "alert"]


def read_glb(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    if magic != GLB_MAGIC or version != 2 or length != len(data):
        raise SystemExit(f"khong phai GLB v2: {path}")
    pos = 12
    js = None
    bin_data = b""
    while pos < len(data):
        n, kind = struct.unpack_from("<II", data, pos)
        pos += 8
        chunk = data[pos:pos + n]
        pos += n
        if kind == JSON_CHUNK:
            js = json.loads(chunk.decode("utf-8"))
        elif kind == BIN_CHUNK:
            bin_data = chunk
    if js is None:
        raise SystemExit("GLB khong co chunk JSON")
    return js, bytearray(bin_data)


def write_glb(path, js, bin_data):
    bin_data = bytes(bin_data) + bytes(-len(bin_data) % 4)
    js["buffers"][0]["byteLength"] = len(bin_data)
    body = json.dumps(js, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8")
    body += b" " * (-len(body) % 4)
    total = 12 + 8 + len(body) + 8 + len(bin_data)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", GLB_MAGIC, 2, total))
        f.write(struct.pack("<II", len(body), JSON_CHUNK))
        f.write(body)
        f.write(struct.pack("<II", len(bin_data), BIN_CHUNK))
        f.write(bin_data)


# ---------------------------------------------------------------- toan hoc nho
def quat_normalize(q):
    n = math.sqrt(sum(x * x for x in q))
    return [x / n for x in q] if n > 1e-12 else [0.0, 0.0, 0.0, 1.0]


def matrix_to_trs(m):
    """glTF matrix (column-major 16) -> translation, rotation (xyzw), scale."""
    c0 = m[0:3]
    c1 = m[4:7]
    c2 = m[8:11]
    t = list(m[12:15])
    s = [math.sqrt(sum(x * x for x in c)) for c in (c0, c1, c2)]
    # dinh thuc am -> lat 1 truc (hiem; GLB tham chieu khong co)
    det = (c0[0] * (c1[1] * c2[2] - c1[2] * c2[1]) - c1[0] * (c0[1] * c2[2] - c0[2] * c2[1])
           + c2[0] * (c0[1] * c1[2] - c0[2] * c1[1]))
    if det < 0:
        s[0] = -s[0]
    r = [[c0[i] / s[0], c1[i] / s[1], c2[i] / s[2]] for i in range(3)]  # r[row][col]
    tr = r[0][0] + r[1][1] + r[2][2]
    if tr > 0:
        w4 = math.sqrt(tr + 1.0) * 2
        q = [(r[2][1] - r[1][2]) / w4, (r[0][2] - r[2][0]) / w4, (r[1][0] - r[0][1]) / w4, 0.25 * w4]
    elif r[0][0] > r[1][1] and r[0][0] > r[2][2]:
        x4 = math.sqrt(1.0 + r[0][0] - r[1][1] - r[2][2]) * 2
        q = [0.25 * x4, (r[0][1] + r[1][0]) / x4, (r[0][2] + r[2][0]) / x4, (r[2][1] - r[1][2]) / x4]
    elif r[1][1] > r[2][2]:
        y4 = math.sqrt(1.0 + r[1][1] - r[0][0] - r[2][2]) * 2
        q = [(r[0][1] + r[1][0]) / y4, 0.25 * y4, (r[1][2] + r[2][1]) / y4, (r[0][2] - r[2][0]) / y4]
    else:
        z4 = math.sqrt(1.0 + r[2][2] - r[0][0] - r[1][1]) * 2
        q = [(r[0][2] + r[2][0]) / z4, (r[1][2] + r[2][1]) / z4, 0.25 * z4, (r[1][0] - r[0][1]) / z4]
    return t, quat_normalize(q), s


IDENTITY = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def mat_mul(a, b):
    """a x b, ca hai column-major 16 so (glTF)."""
    out = [0.0] * 16
    for c in range(4):
        for r in range(4):
            out[c * 4 + r] = sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4))
    return out


def trs_to_matrix(t, q, s):
    x, y, z, w = q
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz, wx, wy, wz = x * y, x * z, y * z, w * x, w * y, w * z
    return [(1 - 2 * (yy + zz)) * s[0], 2 * (xy + wz) * s[0], 2 * (xz - wy) * s[0], 0.0,
            2 * (xy - wz) * s[1], (1 - 2 * (xx + zz)) * s[1], 2 * (yz + wx) * s[1], 0.0,
            2 * (xz + wy) * s[2], 2 * (yz - wx) * s[2], (1 - 2 * (xx + yy)) * s[2], 0.0,
            t[0], t[1], t[2], 1.0]


def node_matrix(nd):
    if "matrix" in nd:
        return list(nd["matrix"])
    return trs_to_matrix(nd.get("translation", [0, 0, 0]), nd.get("rotation", [0, 0, 0, 1]), nd.get("scale", [1, 1, 1]))


def mat_inverse(m):
    """Nghich dao ma tran affine (hang cuoi 0 0 0 1)."""
    a = [[m[c * 4 + r] for c in range(3)] for r in range(3)]  # a[r][c]
    det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
           + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
    if abs(det) < 1e-18:
        raise SystemExit("ma tran suy bien, khong nghich dao duoc")
    inv = [[0.0] * 3 for _ in range(3)]
    for r in range(3):
        for c in range(3):
            r1, r2 = [i for i in range(3) if i != c]
            c1, c2 = [i for i in range(3) if i != r]
            minor = a[r1][c1] * a[r2][c2] - a[r1][c2] * a[r2][c1]
            inv[r][c] = ((-1) ** (r + c)) * minor / det
    t = m[12:15]
    it = [-(inv[r][0] * t[0] + inv[r][1] * t[1] + inv[r][2] * t[2]) for r in range(3)]
    out = [0.0] * 16
    for c in range(3):
        for r in range(3):
            out[c * 4 + r] = inv[r][c]
    out[12], out[13], out[14], out[15] = it[0], it[1], it[2], 1.0
    return out


def transform_point(m, p):
    return [m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
            m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]]


def transform_normal(m, n):
    """Phap tuyen: nhan voi 3x3 (ma tran gan xuong chi xoay/tinh tien -> dung) roi chuan hoa."""
    v = [m[0] * n[0] + m[4] * n[1] + m[8] * n[2], m[1] * n[0] + m[5] * n[1] + m[9] * n[2],
         m[2] * n[0] + m[6] * n[1] + m[10] * n[2]]
    ln = math.sqrt(sum(x * x for x in v))
    return [x / ln for x in v] if ln > 1e-12 else [0.0, 1.0, 0.0]


def parse_matrix(text, what):
    vals = [float(x) for x in text.replace(";", ",").split(",") if x.strip()]
    if len(vals) != 16:
        raise SystemExit(f"{what}: can 16 so (column-major), co {len(vals)}")
    return vals


def hermite(a, b, outgoing, incoming, dt, t):
    # giong clip-curves.js: tiep tuyen Unity tinh theo don vi gia tri / giay
    u = t * t
    return a + (b - a) * u * (3 - 2 * t) + dt * t * (1 - t) * ((1 - t) * outgoing - t * incoming)


class Track:
    """Mot kenh (q/p/s) cua mot duong dan: key [t, v...] + tiep tuyen tuy chon."""

    def __init__(self, kind, flat, tangents):
        self.kind = kind
        self.dim = 4 if kind == "q" else 3
        stride = self.dim + 1
        if len(flat) % stride:
            raise SystemExit(f"track {kind}: so phan tu {len(flat)} khong chia het {stride}")
        self.n = len(flat) // stride
        self.times = [flat[i * stride] for i in range(self.n)]
        self.values = [flat[i * stride + 1:i * stride + stride] for i in range(self.n)]
        self.slopes = None
        if tangents:
            if len(tangents) == self.n * self.dim:  # 1 tiep tuyen/key (in = out)
                self.slopes = [(tangents[i * self.dim:(i + 1) * self.dim],) * 2 for i in range(self.n)]
            elif len(tangents) == self.n * 2 * self.dim:  # (in, out)/key
                d = self.dim
                self.slopes = [(tangents[2 * i * d:(2 * i + 1) * d], tangents[(2 * i + 1) * d:(2 * i + 2) * d])
                               for i in range(self.n)]
            else:
                raise SystemExit(f"track {kind}: so tiep tuyen {len(tangents)} khong khop {self.n} key")

    def sample(self, t):
        if self.n == 1 or t <= self.times[0]:
            return list(self.values[0])
        if t >= self.times[-1]:
            return list(self.values[-1])
        j = 1
        while self.times[j] <= t:
            j += 1
        i = j - 1
        a, b = self.times[i], self.times[j]
        f = (t - a) / (b - a) if b > a else 0.0
        va, vb = self.values[i], self.values[j]
        if self.slopes is None:
            out = [x + (y - x) * f for x, y in zip(va, vb)]
        else:
            so, si = self.slopes[i][1], self.slopes[j][0]
            out = [hermite(va[k], vb[k], so[k], si[k], b - a, f) for k in range(self.dim)]
        if self.kind == "q":
            norm = sum(x * x for x in out)
            if norm < 1e-12:
                return list(va)
            inv = 1.0 / math.sqrt(norm)
            out = [x * inv for x in out]
        return out


def load_clip(path):
    with open(path, encoding="utf-8") as f:
        c = json.load(f)
    tracks = {}
    for p, channels in c["tracks"].items():
        if not p:
            continue  # track cua chinh GameObject goc (camera...) -> bo
        tr = {}
        for kind, flat in channels.items():
            if kind not in ("q", "p", "s"):
                raise SystemExit(f"clip {c['name']}: kenh '{kind}' (Euler?) chua ho tro")
            tr[kind] = Track(kind, flat, (c.get("tangents") or {}).get(p, {}).get(kind))
        tracks[p] = tr
    return dict(name=c["name"], duration=float(c["duration"]), rate=float(c.get("rate") or 30.0),
                wrap=int(c.get("wrap") or 0), tracks=tracks)


# ---------------------------------------------------------------- ghep vao GLB
class Builder:
    def __init__(self, js, bin_data):
        self.js = js
        self.bin = bin_data
        js.setdefault("accessors", [])
        js.setdefault("bufferViews", [])
        js.setdefault("animations", [])
        js.setdefault("buffers", [{}])
        self.nodes = js["nodes"]
        self.roots = js["scenes"][js.get("scene", 0)]["nodes"]
        self.parent = {}
        for i, nd in enumerate(self.nodes):
            for ch in nd.get("children", []):
                self.parent[ch] = i
        self.byname = {}
        for i, nd in enumerate(self.nodes):
            name = nd.get("name")
            if name in self.byname:
                raise SystemExit(f"GLB co 2 node cung ten '{name}' -> khong map duoc track theo ten")
            self.byname[name] = i
        self.created = []
        self.reparented = []
        self.skipped = 0
        self.warned = set()
        self.parts = 0
        self.part_prims = 0
        self.attached = 0   # primitive cung gan vao 1 joint
        self.rigid = 0      # node cung them (mo hinh tinh nhieu part)
        self.textures = 0   # texture thay

    def base_mesh(self):
        """(node, mesh) mang mesh cua GLB goc: uu tien node co skin."""
        skinned = next((i for i, nd in enumerate(self.nodes) if "mesh" in nd and "skin" in nd), None)
        idx = skinned if skinned is not None else next((i for i, nd in enumerate(self.nodes) if "mesh" in nd), None)
        return (idx, self.nodes[idx]["mesh"]) if idx is not None else (None, None)

    def apply_root_transform(self, m):
        """Nhan ma tran vao moi node goc cua scene (mo hinh tinh: rootTransform x part.transform cua lacduong)."""
        for idx in list(self.roots):
            nd = self.nodes[idx]
            local = node_matrix(nd)
            for k in ("translation", "rotation", "scale"):
                nd.pop(k, None)
            nd["matrix"] = mat_mul(m, local)

    def replace_texture(self, mesh_idx, prim_idx, png_path, label):
        """Thay texture mau goc (baseColorTexture) cua primitive bang anh PNG (material moi, sampler giu)."""
        prims = self.js["meshes"][mesh_idx]["primitives"]
        if prim_idx >= len(prims):
            print(f"  texture {label}: primitive {prim_idx} khong co ({len(prims)} primitive) -> bo", file=sys.stderr)
            return False
        with open(png_path, "rb") as f:
            raw = f.read()
        if raw[:8] != b"\x89PNG\r\n\x1a\n":
            raise SystemExit(f"texture {label}: {png_path} khong phai PNG")
        self.bin.extend(bytes(-len(self.bin) % 4))
        self.js["bufferViews"].append(dict(buffer=0, byteOffset=len(self.bin), byteLength=len(raw)))
        self.bin.extend(raw)
        stem = os.path.splitext(os.path.basename(png_path))[0]
        self.js.setdefault("images", []).append(dict(bufferView=len(self.js["bufferViews"]) - 1, mimeType="image/png", name=stem))
        prim = prims[prim_idx]
        old = self.js["materials"][prim["material"]] if "material" in prim else {}
        nm = json.loads(json.dumps(old))
        pbr = nm.setdefault("pbrMetallicRoughness", {})
        bct = pbr.get("baseColorTexture") or {}
        tex = dict(source=len(self.js["images"]) - 1)
        if "index" in bct and "sampler" in self.js["textures"][bct["index"]]:
            tex["sampler"] = self.js["textures"][bct["index"]]["sampler"]
        self.js.setdefault("textures", []).append(tex)
        pbr["baseColorTexture"] = dict(index=len(self.js["textures"]) - 1, texCoord=bct.get("texCoord", 0))
        nm["name"] = f"{old.get('name', 'mat')}@{stem}"
        self.js.setdefault("materials", []).append(nm)
        prim["material"] = len(self.js["materials"]) - 1
        self.textures += 1
        return True

    def accessor(self, values, comps, with_bounds):
        flat = [x for v in values for x in v] if comps > 1 else list(values)
        raw = struct.pack(f"<{len(flat)}f", *flat)
        self.bin.extend(bytes(-len(self.bin) % 4))
        view = dict(buffer=0, byteOffset=len(self.bin), byteLength=len(raw))
        self.bin.extend(raw)
        self.js["bufferViews"].append(view)
        acc = dict(bufferView=len(self.js["bufferViews"]) - 1, componentType=F32,
                   count=len(values), type={1: "SCALAR", 3: "VEC3", 4: "VEC4"}[comps])
        if with_bounds:
            if comps == 1:
                acc["min"] = [min(values)]
                acc["max"] = [max(values)]
            else:
                acc["min"] = [min(v[k] for v in values) for k in range(comps)]
                acc["max"] = [max(v[k] for v in values) for k in range(comps)]
        self.js["accessors"].append(acc)
        return len(self.js["accessors"]) - 1

    def is_joint(self, idx):
        return any(idx in sk.get("joints", []) for sk in self.js.get("skins", []))

    def raw_accessor(self, raw, component_type, count, kind, target=None, extra=None):
        self.bin.extend(bytes(-len(self.bin) % 4))
        view = dict(buffer=0, byteOffset=len(self.bin), byteLength=len(raw))
        if target:
            view["target"] = target
        self.bin.extend(raw)
        self.js["bufferViews"].append(view)
        acc = dict(bufferView=len(self.js["bufferViews"]) - 1, componentType=component_type, count=count, type=kind)
        if extra:
            acc.update(extra)
        self.js["accessors"].append(acc)
        return len(self.js["accessors"]) - 1

    @staticmethod
    def read_accessor(js, bin_data, idx):
        """Doc accessor (khong sparse) -> list tuple theo phan tu."""
        acc = js["accessors"][idx]
        bv = js["bufferViews"][acc["bufferView"]]
        ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[acc["type"]]
        fmt, size = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}[acc["componentType"]]
        stride = bv.get("byteStride") or ncomp * size
        base = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        out = []
        for i in range(acc["count"]):
            out.append(struct.unpack_from(f"<{ncomp}{fmt}", bin_data, base + i * stride))
        return out

    def merge_part(self, pjs, pbin, label, bone=None, transform=None):
        """Ghep GLB part vao GLB nay. Tra ve danh sach (mesh, primitive) da them theo thu tu primitive cua part
        (None = bo), de thay texture theo chi so primitive goc.

        - part co skin (cung rig): skin hop nhat theo ten joint, primitive vao mesh than;
        - part khong skin + bone (duong dan node): skin 1 joint = node do (them vao skin neu chua la joint), trong so 1,
          dinh chuyen ve khong gian bind cua joint -> vu khi/do cam theo tay (lacduong `attached`);
        - part khong skin + transform (mo hinh tinh): node moi mang mesh part, matrix = transform x node part
          (lacduong `rootTransform x part.transform`)."""
        pnodes = pjs["nodes"]
        pmesh_nodes = [i for i, nd in enumerate(pnodes) if "mesh" in nd]
        if not pmesh_nodes:
            print(f"  part {label}: khong co mesh -> bo", file=sys.stderr)
            return []
        skinned_part = "skin" in pnodes[pmesh_nodes[0]] and bool(pjs.get("skins"))
        base_mesh_node, _ = self.base_mesh()
        has_skin = base_mesh_node is not None and "skin" in self.nodes[base_mesh_node] and bool(self.js.get("skins"))
        if (skinned_part or bone is not None) and not has_skin:
            print(f"  part {label}: GLB goc khong co skin -> bo", file=sys.stderr)
            return []
        if not skinned_part and bone is None and transform is None:
            print(f"  part {label}: primitive khong skin, khong co --part-bone/--part-transform -> bo", file=sys.stderr)
            return []
        # 1. buffer + bufferView + accessor + anh/texture/material cua part
        self.bin.extend(bytes(-len(self.bin) % 4))
        shift = len(self.bin)
        self.bin.extend(pbin)
        bv_map = []
        for bv in pjs.get("bufferViews", []):
            nb = dict(bv)
            nb["buffer"] = 0
            nb["byteOffset"] = bv.get("byteOffset", 0) + shift
            self.js["bufferViews"].append(nb)
            bv_map.append(len(self.js["bufferViews"]) - 1)
        acc_map = []
        for acc in pjs.get("accessors", []):
            na = dict(acc)
            if "bufferView" in na:
                na["bufferView"] = bv_map[na["bufferView"]]
            if "sparse" in na:
                raise SystemExit(f"part {label}: accessor sparse chua ho tro")
            self.js["accessors"].append(na)
            acc_map.append(len(self.js["accessors"]) - 1)
        img_map, smp_map, tex_map, mat_map = [], [], [], []
        for img in pjs.get("images", []):
            ni = dict(img)
            if "bufferView" in ni:
                ni["bufferView"] = bv_map[ni["bufferView"]]
            self.js.setdefault("images", []).append(ni)
            img_map.append(len(self.js["images"]) - 1)
        for smp in pjs.get("samplers", []):
            self.js.setdefault("samplers", []).append(dict(smp))
            smp_map.append(len(self.js["samplers"]) - 1)
        for tex in pjs.get("textures", []):
            nt = dict(tex)
            if "source" in nt:
                nt["source"] = img_map[nt["source"]]
            if "sampler" in nt:
                nt["sampler"] = smp_map[nt["sampler"]]
            self.js.setdefault("textures", []).append(nt)
            tex_map.append(len(self.js["textures"]) - 1)

        def remap_tex(d):  # textureInfo = dict co "index" duoi khoa *Texture (baseColorTexture, normalTexture...)
            if isinstance(d, dict):
                for k, v in d.items():
                    if k.endswith("Texture") and isinstance(v, dict) and "index" in v:
                        v["index"] = tex_map[v["index"]]
                    else:
                        remap_tex(v)
            elif isinstance(d, list):
                for v in d:
                    remap_tex(v)

        for mat in pjs.get("materials", []):
            nm = json.loads(json.dumps(mat))
            remap_tex(nm)
            self.js.setdefault("materials", []).append(nm)
            mat_map.append(len(self.js["materials"]) - 1)
        for ext in pjs.get("extensionsUsed", []):
            if ext not in self.js.setdefault("extensionsUsed", []):
                self.js["extensionsUsed"].append(ext)
        for ext in pjs.get("extensionsRequired", []):
            if ext not in self.js.setdefault("extensionsRequired", []):
                self.js["extensionsRequired"].append(ext)

        def remap_prim(prim):
            np = dict(prim)
            np["attributes"] = {k: acc_map[v] for k, v in prim["attributes"].items()}
            if "indices" in np:
                np["indices"] = acc_map[np["indices"]]
            if "material" in np:
                np["material"] = mat_map[np["material"]]
            np.pop("targets", None)
            return np

        def part_world(i):  # ma tran node part trong GLB part (gom to tien)
            pparent = {ch: k for k, nd in enumerate(pnodes) for ch in nd.get("children", [])}
            m = node_matrix(pnodes[i])
            while i in pparent:
                i = pparent[i]
                m = mat_mul(node_matrix(pnodes[i]), m)
            return m

        added_prims = []
        if not skinned_part and bone is not None:
            # --- part cung gan vao 1 node: skin 1 joint, trong so 1 ---
            jidx = self.ensure_path(bone)
            bskin = self.js["skins"][0]
            bjoints = bskin["joints"]
            bibm = [list(m) for m in self.read_accessor(self.js, self.bin, bskin["inverseBindMatrices"])] \
                if "inverseBindMatrices" in bskin else [list(IDENTITY)] * len(bjoints)
            if jidx in bjoints:
                j = bjoints.index(jidx)
                to_bind = mat_inverse(bibm[j])  # dinh dang o khong gian node -> khong gian bind cua joint
                how = f"joint co san '{bone.rsplit('/', 1)[-1]}'"
            else:
                j = len(bjoints)
                bjoints.append(jidx)
                bibm.append(list(IDENTITY))
                bskin["inverseBindMatrices"] = self.raw_accessor(b"".join(struct.pack("<16f", *m) for m in bibm), F32,
                                                                 len(bibm), "MAT4")
                to_bind = list(IDENTITY)
                how = f"joint moi '{bone.rsplit('/', 1)[-1]}'"
            bmesh = self.js["meshes"][self.nodes[base_mesh_node]["mesh"]]
            for pm in pmesh_nodes:
                xf = mat_mul(to_bind, part_world(pm))
                for prim in pjs["meshes"][pnodes[pm]["mesh"]]["primitives"]:
                    np = remap_prim(prim)
                    pos = self.read_accessor(pjs, pbin, prim["attributes"]["POSITION"])
                    n = len(pos)
                    if max(abs(a - b) for a, b in zip(xf, IDENTITY)) > 1e-6:
                        np["attributes"]["POSITION"] = self.accessor([transform_point(xf, p) for p in pos], 3, True)
                        if "NORMAL" in prim["attributes"]:
                            nrm = self.read_accessor(pjs, pbin, prim["attributes"]["NORMAL"])
                            np["attributes"]["NORMAL"] = self.accessor([transform_normal(xf, v) for v in nrm], 3, False)
                    wide = j > 255
                    np["attributes"]["JOINTS_0"] = self.raw_accessor(
                        struct.pack("<4H" if wide else "<4B", j, 0, 0, 0) * n, 5123 if wide else 5121, n, "VEC4", 34962)
                    np["attributes"]["WEIGHTS_0"] = self.raw_accessor(struct.pack("<4f", 1.0, 0.0, 0.0, 0.0) * n, F32, n,
                                                                      "VEC4", 34962)
                    bmesh["primitives"].append(np)
                    added_prims.append((self.nodes[base_mesh_node]["mesh"], len(bmesh["primitives"]) - 1))
            self.parts += 1
            self.part_prims += len(added_prims)
            self.attached += len(added_prims)
            print(f"  part {label}: {len(added_prims)} primitive gan vao {how} (skin {len(bjoints)} joint)")
            return added_prims
        if not skinned_part:
            # --- part cung cua mo hinh tinh: node moi + mesh part, matrix = transform x node part ---
            for pm in pmesh_nodes:
                mesh = dict(pjs["meshes"][pnodes[pm]["mesh"]])
                mesh["primitives"] = [remap_prim(p) for p in mesh["primitives"]]
                mesh.pop("weights", None)
                self.js["meshes"].append(mesh)
                name = pnodes[pm].get("name") or os.path.splitext(label)[0]
                if name in self.byname:
                    name = f"{name}_{len(self.nodes)}"
                self.nodes.append(dict(name=name, mesh=len(self.js["meshes"]) - 1, matrix=mat_mul(transform, part_world(pm))))
                self.byname[name] = len(self.nodes) - 1
                self.roots.append(len(self.nodes) - 1)
                self.rigid += 1
                added_prims += [(len(self.js["meshes"]) - 1, k) for k in range(len(mesh["primitives"]))]
            self.parts += 1
            self.part_prims += len(added_prims)
            print(f"  part {label}: {len(pmesh_nodes)} node cung, {len(added_prims)} primitive")
            return added_prims
        # 2. node joint cua part -> node goc theo ten (tao neu thieu; cay prefab se dat lai cha; khong co cay thi noi
        #    theo cha trong part neu cha do da map)
        pparent = {}
        for i, nd in enumerate(pnodes):
            for ch in nd.get("children", []):
                pparent[ch] = i
        node_map = {}
        created_here = []

        def map_node(i):
            if i in node_map:
                return node_map[i]
            nd = pnodes[i]
            if "mesh" in nd:
                return None
            name = nd.get("name")
            idx = self.byname.get(name)
            if idx is None:
                new = {"name": name}
                if "matrix" in nd:
                    t, r, sc = matrix_to_trs(nd["matrix"])
                    new["translation"], new["rotation"], new["scale"] = t, r, sc
                else:
                    for k in ("translation", "rotation", "scale"):
                        if k in nd:
                            new[k] = list(nd[k])
                self.nodes.append(new)
                idx = len(self.nodes) - 1
                self.byname[name] = idx
                self.created.append(name)
                created_here.append((idx, i))
            node_map[i] = idx
            return idx

        for i in range(len(pnodes)):
            map_node(i)
        for idx, i in created_here:
            par = map_node(pparent[i]) if i in pparent else None
            if par is not None:
                self.nodes[par].setdefault("children", []).append(idx)
                self.parent[idx] = par
            else:
                self.roots.append(idx)
        # 3. skin hop nhat: joint part -> joint hop nhat (them joint moi + inverse bind cua no)
        bskin = self.js["skins"][0]
        pskin = pjs["skins"][pnodes[pmesh_nodes[0]]["skin"]]
        bjoints = bskin["joints"]
        bibm = [list(m) for m in self.read_accessor(self.js, self.bin, bskin["inverseBindMatrices"])] \
            if "inverseBindMatrices" in bskin else [[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]] * len(bjoints)
        pibm = self.read_accessor(pjs, pbin, pskin["inverseBindMatrices"]) if "inverseBindMatrices" in pskin else None
        joint_of = {n: k for k, n in enumerate(bjoints)}
        jremap = []
        added, mismatch = 0, 0
        for k, pj in enumerate(pskin["joints"]):
            n = node_map[pj]
            m = list(pibm[k]) if pibm else [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
            if n in joint_of:
                if max(abs(a - b) for a, b in zip(bibm[joint_of[n]], m)) > 1e-3:
                    mismatch += 1
                jremap.append(joint_of[n])
            else:
                joint_of[n] = len(bjoints)
                bjoints.append(n)
                bibm.append(m)
                jremap.append(len(bjoints) - 1)
                added += 1
        if mismatch:
            print(f"  canh bao: part {label} co {mismatch} inverse bind khac GLB goc (> 1e-3) -> giu cua goc", file=sys.stderr)
        raw = b"".join(struct.pack("<16f", *m) for m in bibm)
        bskin["inverseBindMatrices"] = self.raw_accessor(raw, F32, len(bibm), "MAT4")
        # 4. primitive: attribute/indices/material remap, JOINTS_0 danh lai so
        bmesh = self.js["meshes"][self.nodes[base_mesh_node]["mesh"]]
        count = 0
        for pm in pmesh_nodes:
            for prim in pjs["meshes"][pnodes[pm]["mesh"]]["primitives"]:
                if "JOINTS_0" not in prim.get("attributes", {}):
                    print(f"  part {label}: primitive khong skin -> bo", file=sys.stderr)
                    added_prims.append(None)
                    continue
                np = remap_prim(prim)
                joints = self.read_accessor(pjs, pbin, prim["attributes"]["JOINTS_0"])
                mapped = [tuple(jremap[j] for j in v) for v in joints]
                wide = max(max(v) for v in mapped) > 255 if mapped else False
                raw = b"".join(struct.pack("<4H" if wide else "<4B", *v) for v in mapped)
                np["attributes"]["JOINTS_0"] = self.raw_accessor(raw, 5123 if wide else 5121, len(mapped), "VEC4", 34962)
                bmesh["primitives"].append(np)
                added_prims.append((self.nodes[base_mesh_node]["mesh"], len(bmesh["primitives"]) - 1))
                count += 1
        self.parts += 1
        self.part_prims += count
        print(f"  part {label}: {count} primitive, +{added} joint (skin {len(bjoints)}), {len(created_here)} node moi")
        return added_prims

    def ensure_path(self, path):
        """Dam bao moi node tren duong dan ton tai va noi dung cha-con; tra ve index node cuoi.

        Node GLB dang la goc, hoac dang treo duoi mot TO TIEN xa hon tren cung duong dan (GLB tham chieu bo node trung
        gian khong co trong so, vd lb_04 treo duoi lb_02 vi thieu lb_03), duoc gan lai dung cha. Khac di thi giu GLB."""
        parent = None
        ancestors = []
        for seg in path.split("/"):
            idx = self.byname.get(seg)
            if idx is None:
                self.nodes.append({"name": seg})
                idx = len(self.nodes) - 1
                self.byname[seg] = idx
                self.created.append(seg)
                if parent is None:
                    self.roots.append(idx)
                else:
                    self.nodes[parent].setdefault("children", []).append(idx)
                    self.parent[idx] = parent
            elif parent is not None and self.parent.get(idx) != parent:
                cur = self.parent.get(idx)
                if idx in self.roots or cur in ancestors:
                    if idx in self.roots:
                        self.roots.remove(idx)
                    else:
                        self.nodes[cur]["children"].remove(idx)
                    self.nodes[parent].setdefault("children", []).append(idx)
                    self.parent[idx] = parent
                    self.reparented.append(seg)
                elif seg not in self.warned:
                    self.warned.add(seg)
                    print(f"  canh bao: '{seg}' dang nam duoi '{self.nodes[cur]['name']}', duong dan noi duoi "
                          f"'{self.nodes[parent]['name']}' -> giu GLB", file=sys.stderr)
            ancestors.append(idx)
            parent = idx
        return parent

    def to_trs(self, idx):
        nd = self.nodes[idx]
        if "matrix" in nd:
            t, r, s = matrix_to_trs(nd.pop("matrix"))
            nd["translation"], nd["rotation"], nd["scale"] = t, r, s

    def set_bind(self, idx, tracks):
        self.to_trs(idx)
        nd = self.nodes[idx]
        if "p" in tracks:
            nd["translation"] = tracks["p"].sample(0.0)
        if "q" in tracks:
            nd["rotation"] = tracks["q"].sample(0.0)
        if "s" in tracks:
            nd["scale"] = tracks["s"].sample(0.0)

    def add_clip(self, role, clip, fps):
        rate = fps if fps > 0 else clip["rate"]
        dur = max(clip["duration"], 0.0)
        frames = int(math.floor(dur * rate + 1e-6)) + 1
        times = [i / rate for i in range(frames)]
        if dur - times[-1] > 1e-4:
            times.append(dur)
        anim = dict(name=role, channels=[], samplers=[],
                    extras=dict(te_source=clip["name"], te_wrap=clip["wrap"], te_rate=clip["rate"]))
        time_acc = {}
        skipped = 0
        for path, tracks in clip["tracks"].items():
            idx = self.ensure_path(path)
            leaf = path.rsplit("/", 1)[-1]
            if leaf in self.created and not self.nodes[idx].get("children") and not self.is_joint(idx):
                skipped += 1  # node moi tao, khong phai joint/to tien cua node GLB nao (camera, helper) -> bo track
                continue
            self.to_trs(idx)
            for kind, tr in tracks.items():
                static = tr.n == 1
                ts = [0.0] if static else times
                key = len(ts)
                if key not in time_acc:
                    time_acc[key] = self.accessor(ts, 1, True)
                vals = [tr.sample(t) for t in ts]
                out = self.accessor(vals, tr.dim, False)
                anim["samplers"].append(dict(input=time_acc[key], output=out, interpolation="LINEAR"))
                anim["channels"].append(dict(sampler=len(anim["samplers"]) - 1,
                                             target=dict(node=idx, path={"q": "rotation", "p": "translation", "s": "scale"}[kind])))
        self.js["animations"].append(anim)
        self.skipped += skipped
        return frames


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--glb", required=True, help="GLB tham chieu (co skin)")
    ap.add_argument("--out", required=True, help="GLB ket qua (ngoai repo)")
    ap.add_argument("--clip", action="append", default=[], metavar="ROLE=FILE.json", help="clip JSON, lap lai duoc")
    ap.add_argument("--manifest", help="clips.json do decode_clips.py ghi (lay moi clip + cay transform cua --prefab)")
    ap.add_argument("--prefab", type=int, help="prefab trong manifest")
    ap.add_argument("--fps", type=float, default=0.0, help="rate lay mau (mac dinh = rate clip, thuong 25)")
    ap.add_argument("--part", action="append", default=[], metavar="FILE.glb",
                    help="GLB part cung rig (vu khi/toc/mat) ghep vao GLB goc, lap lai duoc")
    ap.add_argument("--part-bone", action="append", default=[], metavar="FILE.glb=DUONG/DAN/NODE",
                    help="part khong skin gan vao 1 node cua rig (do cam tay): skin 1 joint, trong so 1")
    ap.add_argument("--part-transform", action="append", default=[], metavar="FILE.glb=m0,...,m15",
                    help="part khong skin cua mo hinh tinh: node moi voi ma tran 4x4 column-major nay")
    ap.add_argument("--root-transform", metavar="m0,...,m15",
                    help="ma tran 4x4 column-major nhan vao moi node goc (mo hinh tinh: rootTransform x part.transform)")
    ap.add_argument("--texture", action="append", default=[], metavar="FILE.glb:PRIM=anh.png",
                    help="thay texture mau cua primitive PRIM (0-based, theo GLB goc/part) bang PNG (actor-materials)")
    args = ap.parse_args()

    def keyed(items, what, conv):
        out = {}
        for item in items:
            if "=" not in item:
                raise SystemExit(f"{what} can dang FILE=GIA_TRI: {item}")
            k, v = item.split("=", 1)
            out[os.path.basename(k)] = conv(v)
        return out

    part_bone = keyed(args.part_bone, "--part-bone", str)
    part_transform = keyed(args.part_transform, "--part-transform", lambda v: parse_matrix(v, "--part-transform"))
    root_transform = parse_matrix(args.root_transform, "--root-transform") if args.root_transform else None
    textures = {}  # basename -> {prim: png}
    for item in args.texture:
        left, _, png = item.partition("=")  # duong dan PNG co the chua ':' (D:/...)
        if ":" not in left or not png:
            raise SystemExit(f"--texture can dang FILE.glb:PRIM=anh.png: {item}")
        k, prim = left.rsplit(":", 1)
        textures.setdefault(os.path.basename(k), {})[int(prim)] = png

    clips = []  # (role, path)
    hierarchy = None
    for item in args.clip:
        if "=" not in item:
            raise SystemExit(f"--clip can dang ROLE=FILE: {item}")
        role, path = item.split("=", 1)
        clips.append((role, path))
    if args.manifest:
        with open(args.manifest, encoding="utf-8") as f:
            man = json.load(f)
        pre = man["prefabs"].get(str(args.prefab)) if args.prefab is not None else None
        if pre is None:
            raise SystemExit(f"manifest khong co prefab {args.prefab}; co: {sorted(man['prefabs'])}")
        base = os.path.dirname(os.path.abspath(args.manifest))
        roles = pre["clips"]
        for role in sorted(roles, key=lambda r: (ROLE_ORDER.index(r) if r in ROLE_ORDER else 99, r)):
            cid = roles[role]
            if str(cid) in man["clips"]:
                clips.append((role, os.path.join(base, man["clips"][str(cid)]["file"])))
        hierarchy = pre.get("hierarchy")
    if not clips and not args.part and not hierarchy and root_transform is None and not textures:
        raise SystemExit("khong co gi de lam (--clip/--manifest/--part/--root-transform/--texture)")

    js, bin_data = read_glb(args.glb)
    b = Builder(js, bin_data)
    if root_transform is not None:
        b.apply_root_transform(root_transform)
        print(f"  goc: nhan ma tran vao {len(b.roots)} node goc")
    base_name = os.path.basename(args.glb)
    _, base_mesh_idx = b.base_mesh()
    for prim, png in sorted(textures.pop(base_name, {}).items()):
        if base_mesh_idx is None:
            raise SystemExit("GLB goc khong co mesh de thay texture")
        b.replace_texture(base_mesh_idx, prim, png, f"{base_name}:{prim}")
    for part in args.part:  # ghep part truoc, roi cay prefab dat lai moi node (ke ca joint moi tu part)
        pjs, pbin = read_glb(part)
        name = os.path.basename(part)
        added = b.merge_part(pjs, pbin, name, bone=part_bone.pop(name, None), transform=part_transform.pop(name, None))
        for prim, png in sorted(textures.pop(name, {}).items()):
            if prim >= len(added) or added[prim] is None:
                print(f"  texture {name}:{prim}: primitive khong duoc ghep -> bo", file=sys.stderr)
                continue
            b.replace_texture(added[prim][0], added[prim][1], png, f"{name}:{prim}")
    for k in list(part_bone) + list(part_transform) + list(textures):
        print(f"  canh bao: '{k}' khong khop --glb/--part nao -> bo qua", file=sys.stderr)
    if hierarchy:
        # Cay prefab Unity: dat lai cha-con + TRS cuc bo (bind pose = tu the nghi prefab) cho moi node GLB co ten trong
        # cay, ke ca joint khong co track; node trung gian thieu duoc tao. Node mang mesh giu nguyen (glTF bo transform
        # node cua mesh skinned).
        placed = 0
        by_leaf = {}
        for p in hierarchy["nodes"]:
            by_leaf.setdefault(p.rsplit("/", 1)[-1], []).append(p)
        for name, idx in list(b.byname.items()):
            paths = by_leaf.get(name)
            if not paths or "mesh" in b.nodes[idx]:
                continue
            if len(paths) > 1:
                print(f"  canh bao: '{name}' co {len(paths)} vi tri trong prefab, lay '{paths[0]}'", file=sys.stderr)
            b.ensure_path(paths[0])
            placed += 1
        for p, trs in hierarchy["nodes"].items():
            idx = b.byname.get(p.rsplit("/", 1)[-1])
            if idx is None or "mesh" in b.nodes[idx] or b.parent.get(idx, None) != (b.byname.get(p.rsplit("/", 1)[0]) if "/" in p else None):
                continue
            nd = b.nodes[idx]
            nd.pop("matrix", None)
            nd["translation"], nd["rotation"], nd["scale"] = trs[0:3], trs[3:7], trs[7:10]
        print(f"  cay prefab '{hierarchy['root']}': {placed} node GLB dat theo cay ({len(hierarchy['nodes'])} transform)")
    first = hierarchy is None
    total_frames = 0
    for role, path in clips:
        clip = load_clip(path)
        if first:  # khong co cay prefab: bind pose = frame 0 clip dau (idle), cac node co track dung thang theo Unity
            for p, tracks in clip["tracks"].items():
                b.set_bind(b.ensure_path(p), tracks)
            first = False
        frames = b.add_clip(role, clip, args.fps)
        total_frames += frames
        print(f"  clip {role:<8} <- {clip['name']:<28} {clip['duration']:.2f} s, {len(clip['tracks'])} track, "
              f"{frames} frame @ {args.fps or clip['rate']:g} fps, wrap {clip['wrap']}")
    joints = len(js["skins"][0]["joints"]) if js.get("skins") else 0
    print(f"  node tao them: {b.created or 'khong'}; gan lai cha: {b.reparented or 'khong'}; bo {b.skipped} track la; "
          f"{b.parts} part ghep ({b.part_prims} primitive, {b.attached} gan xuong, {b.rigid} node cung); "
          f"{b.textures} texture thay; skin {joints} joint; "
          f"{len(clips)} animation them (tong {len(js['animations'])}), {total_frames} frame")
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    write_glb(args.out, js, b.bin)
    print(f"  -> {args.out} ({os.path.getsize(args.out) / 1e6:.2f} MB)")


if __name__ == "__main__":
    main()
