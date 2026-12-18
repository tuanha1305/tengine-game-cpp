#!/usr/bin/env python3
"""inject_clips.py - ghep clip Unity (JSON do lacduong-threejs giai ma) vao GLB tham chieu thanh animation glTF.

GLB trong resource3d chi co skin + inverse bind, khong co clip, va da bo cac node cha khong bien dang (vd `Bip01`,
noi giu huong dung + root motion). Clip JSON (pipeline/clips.py cua lacduong-threejs) co track theo duong dan xuong
(`Bip01/Bip01 Pelvis/...`), key Hermite (hoac quaternion nen), truc da doi sang glTF giong GLB. Script nay:
  1. dung lai cac node thieu tu duong dan track, gan node goc cu (vd `Bip01 Pelvis`) vao dung cha;
  2. dat TRS bind cua moi node co track = frame 0 cua clip dau tien (tu the nghi Unity, dung thang);
  3. lay mau Hermite deu theo rate goc cua clip (25 fps) -> sampler LINEAR, ghi animation vao GLB moi.
Chi dung thu vien chuan. GLB ket qua la tai nguyen THAM CHIEU (resource3d), khong commit, khong phat hanh.

Dung:
  python inject_clips.py --glb in.glb --out out.glb --clip idle=50009189.json --clip run=50009187.json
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
            if leaf in self.created and not self.nodes[idx].get("children"):
                skipped += 1  # node moi tao, khong phai to tien cua node GLB nao (camera, helper) -> bo track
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
    args = ap.parse_args()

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
    if not clips:
        raise SystemExit("khong co clip nao (--clip hoac --manifest)")

    js, bin_data = read_glb(args.glb)
    b = Builder(js, bin_data)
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
    print(f"  node tao them: {b.created or 'khong'}; gan lai cha: {b.reparented or 'khong'}; bo {b.skipped} track la; skin {joints} joint; "
          f"{len(clips)} animation them (tong {len(js['animations'])}), {total_frames} frame")
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    write_glb(args.out, js, b.bin)
    print(f"  -> {args.out} ({os.path.getsize(args.out) / 1e6:.2f} MB)")


if __name__ == "__main__":
    main()
