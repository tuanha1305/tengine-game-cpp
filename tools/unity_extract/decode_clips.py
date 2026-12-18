#!/usr/bin/env python3
"""decode_clips.py - tra clip cua prefab NPC trong bang game va giai ma AnimationClip qua pipeline lacduong-threejs.

Chuoi tra: CharModelEx (model -> prefab, BaseAnimGroup, ExtAnimGroup) -> BaseAnimGroup/ExtAnimGroup (danh sach id clip)
-> AnimResTable (id -> duong dan `Res/Pack/Ani/NPC/<rig>/<ten>`) -> bundle `<id>.t` trong goc/bundles.csv hoac chi muc APK
-> AnimationClip (class 74) -> `clips.convert` (pipeline/clips.py). Ket qua: JSON cung dinh dang
`assets/maps/npc/actions/<id>.json` cua lacduong (track theo duong dan xuong, key Hermite, truc glTF) + `clips.json`.

Chi DOC pipeline va du lieu cua lacduong-threejs (them `pipeline/` vao sys.path, khong ghi gi vao do). Can Python co
NumPy (cung ban da chay pipeline), APK/UnityFS.zip/index nhu README cua lacduong. Clip la tai nguyen THAM CHIEU.

Dung:
  python decode_clips.py --lacduong D:/tengine-unity/TEngine/lacduong-threejs --out D:/tengine-unity/TEngine/resource3d-anim/clips \
      --prefab 10001070 --prefab 17000325 [--roles idle,walk,run,alert | --all]
Sau do: inject_clips.py --manifest <out>/clips.json --prefab 10001070 --glb <ref glb> --out <glb moi>
"""
import argparse
import json
import os
import sys

ROLE_OF = {"zhanli": "idle", "zoulu": "walk", "paobu": "run", "jingjie": "alert"}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lacduong", required=True, help="thu muc lacduong-threejs")
    ap.add_argument("--out", required=True, help="thu muc ghi <id>.json + clips.json")
    ap.add_argument("--prefab", type=int, action="append", default=[], help="prefab (cot prefabs cua models.csv, bo .t)")
    ap.add_argument("--roles", default="idle,walk,run,alert", help="chi lay cac vai nay (ten Unity: zhanli/zoulu/paobu/jingjie)")
    ap.add_argument("--all", action="store_true", help="lay moi clip trong nhom anim cua prefab")
    ap.add_argument("--device", action="store_true", help="cho phep doc bundle tu MuMu (pipeline lacduong, cham)")
    args = ap.parse_args()
    if not args.prefab:
        raise SystemExit("can it nhat 1 --prefab")

    lac = os.path.abspath(args.lacduong)
    sys.path.insert(0, os.path.join(lac, "pipeline"))
    os.chdir(lac)  # pipeline doc duong dan tuong doi tu thu muc goc lacduong
    if args.device:
        sys.argv.append("--device")
    from tables import records, resource_id, package, entry  # noqa: E402
    import npc_actions as na  # noqa: E402
    from npc_prefabs import raw, bundles, bycab  # noqa: E402
    from clips import convert  # noqa: E402
    from metadata import WORK, serial, unity, txt, u, objects  # noqa: E402
    try:
        from map_audio import section  # noqa: E402
    except Exception:  # noqa: BLE001
        section = None

    paths = dict(records("AnimResTable", {0: "i", 1: "s"}))
    base = na.groups("BaseAnimGroup")
    ext = na.groups("ExtAnimGroup")
    want_roles = set(args.roles.split(","))
    wanted = {}  # aid -> (label, role)
    prefabs = {}  # prefab -> {role or label: aid}
    for key, rid, g, h in records("CharModelEx", {0: "i", 1: "i", 8: "i", 9: "i"}):
        if rid not in args.prefab:
            continue
        slot = prefabs.setdefault(rid, {})
        for aid in base.get(g, []) + ext.get(h, []):
            label = (paths.get(aid) or "").split("/")[-1]
            role = ROLE_OF.get(label.casefold())
            if not args.all and role not in want_roles:
                continue
            name = role or label
            if name in slot and slot[name] != aid:
                print(f"  prefab {rid}: '{name}' co 2 clip ({slot[name]}, {aid}) -> giu clip dau", file=sys.stderr)
                continue
            slot[name] = aid
            wanted[aid] = (label, name)
    # Prefab khong co trong CharModelEx (boss/quai 17xxxxxx): di theo bundle `<prefab>.t` -> cac CAB tham chieu co
    # AnimationClip (cot animations cua goc/bundles.csv), lay moi clip trong do (ten clip = vai).
    bundle_clips = {}  # (cab, label) -> prefab
    for rid in args.prefab:
        if rid in prefabs:
            continue
        src = bundles.get(f"{rid}.t")
        if not src:
            print(f"  khong thay prefab {rid} trong CharModelEx lan goc/bundles.csv", file=sys.stderr)
            continue
        seen, todo = set(), [src["cab"]]
        while todo:
            c = todo.pop()
            if c in seen or c not in bycab:
                continue
            seen.add(c)
            todo.extend(x for x in bycab[c]["references"].split("|") if x)
        slot = prefabs.setdefault(rid, {})
        for c in sorted(seen):
            if not bycab[c]["animations"]:
                continue
            for label in bycab[c]["animations"].split("|"):
                if not label:
                    continue
                role = ROLE_OF.get(label.casefold())
                if not args.all and role not in want_roles:
                    continue
                name = role or label
                if name in slot:
                    continue
                key = f"{c}#{label}"
                slot[name] = key
                bundle_clips[key] = (c, label, name)
        print(f"  prefab {rid}: khong co trong CharModelEx, di theo bundle -> {len(seen)} CAB, {len(slot)} clip")

    existing = os.path.join(lac, "assets", "maps", "npc", "actions")
    cache = os.path.join(os.path.abspath(args.out), ".cab")
    os.makedirs(cache, exist_ok=True)
    by = {}
    with open(os.path.join(WORK, "index.jsonl"), encoding="utf8") as f:
        physical = {str(resource_id(a)) + ".t" for a in wanted}
        for line in f:
            x = json.loads(line)
            if x[2] in physical:
                by[x[2]] = x[:5]

    def decode_cab(cab, label):
        b, ob, _ = raw(cab)
        refs = [(p, n, pid) for t, p, n, pid in ob if t == 74 and txt(b, p)[0].casefold() == label.casefold()]
        if len(refs) != 1:
            return None, f"{len(refs)} AnimationClip ten '{label}' trong {cab}"
        p, n, pid = refs[0]
        clip = convert(label, b[txt(b, p)[1]:p + n], True)
        if not clip:
            return None, "clip rong"
        clip["tracks"].pop("", None)
        clip.get("tangents", {}).pop("", None)
        if not clip["tracks"]:
            return None, "chi co track cua GameObject goc"
        if any("e" in d for d in clip["tracks"].values()):
            return None, "co kenh Euler (chua ho tro)"
        clip["source"] = dict(cab=cab, pid=str(pid))
        return clip, cab

    def decode(aid, label):
        ready = os.path.join(existing, f"{aid}.json")
        if os.path.isfile(ready):
            with open(ready, encoding="utf-8") as f:
                return json.load(f), "lacduong/actions"
        sid = resource_id(aid)
        name = f"{sid}.t"
        if sid != aid and paths.get(aid) != paths.get(sid):
            return None, "RepeatID khac duong dan"
        if name in bundles:
            cab = bundles[name]["cab"]
            b, ob, _ = raw(cab)
        elif name in by:
            i, j, _, size, cabs = by[name]
            target = os.path.join(cache, name)
            if os.path.isfile(target):
                with open(target, "rb") as f:
                    data = f.read()
            elif i < 61:
                data = entry(package(i), j)
            elif args.device and section is not None:
                offset, n, _ = u("<III", section(i, 52 + j * 12, 12), 0)
                data = section(i, offset, n)
            else:
                return None, "bundle chi co tren MuMu (them --device)"
            cab, b = unity(data)[0]
            cab = cab.lower()
            if len(data) != size or cab not in cabs:
                return None, "bundle khong khop chi muc"
            if not os.path.isfile(target):
                with open(target, "wb") as f:
                    f.write(data)
            ob, _ = serial(b)
        else:
            return None, "khong co bundle"
        refs = [(p, n, pid) for t, p, n, pid in ob if t == 74 and txt(b, p)[0].casefold() == label.casefold()]
        if len(refs) != 1:
            return None, f"{len(refs)} AnimationClip ten '{label}' trong {cab}"
        p, n, pid = refs[0]
        clip = convert(label, b[txt(b, p)[1]:p + n], True)
        if not clip:
            return None, "clip rong"
        clip["tracks"].pop("", None)
        clip.get("tangents", {}).pop("", None)
        if not clip["tracks"]:
            return None, "chi co track cua GameObject goc"
        if any("e" in d for d in clip["tracks"].values()):
            return None, "co kenh Euler (chua ho tro)"
        clip["source"] = dict(cab=cab, pid=str(pid))
        return clip, cab

    os.makedirs(args.out, exist_ok=True)
    manifest = dict(prefabs={}, clips={})
    man_path = os.path.join(args.out, "clips.json")
    if os.path.isfile(man_path):
        with open(man_path, encoding="utf-8") as f:
            manifest = json.load(f)
    ok = 0
    items = [(aid, label, role, None) for aid, (label, role) in wanted.items()]
    items += [(key, label, role, cab) for key, (cab, label, role) in bundle_clips.items()]
    for aid, label, role, cab in sorted(items, key=lambda x: str(x[0])):
        dest = os.path.join(args.out, f"{aid}.json".replace("#", "_"))
        if os.path.isfile(dest):
            src = "da co"
        else:
            try:
                clip, src = decode_cab(cab, label) if cab else decode(aid, label)
            except Exception as ex:  # noqa: BLE001
                clip, src = None, f"loi {type(ex).__name__}: {str(ex)[:80]}"
            if clip is None:
                print(f"  bo {aid} {paths.get(aid, label)}: {src}")
                continue
            with open(dest, "w", encoding="utf-8") as f:
                json.dump(clip, f, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
        with open(dest, encoding="utf-8") as f:
            c = json.load(f)
        manifest["clips"][str(aid)] = dict(name=c["name"], path=paths.get(aid, f"{cab}/{label}" if cab else None),
                                           duration=c["duration"], tracks=len(c["tracks"]), rate=c.get("rate"),
                                           wrap=c.get("wrap"), file=os.path.basename(dest))
        ok += 1
        print(f"  {str(aid)[-14:]:>14} {role:<8} {str(paths.get(aid, label)):<60} {c['duration']:.2f} s {len(c['tracks'])} track ({src[-24:]})")
    # Cay transform cua prefab (Unity, doi sang truc glTF: x -> -x, quat (x,-y,-z,w)): duong dan tung xuong tinh tu
    # GameObject goc (cung goc voi duong dan track) + TRS cuc bo -> inject_clips dat lai cay + bind pose cho moi joint,
    # ke ca joint khong co track (GLB tham chieu chi giu joint co trong so, o dang mesh-space).
    def hierarchy(rid):
        src = bundles.get(f"{rid}.t")
        if not src:
            return None
        b, _, _ = raw(src["cab"])
        names, trans, _, _, _ = objects(b, src["cab"])
        parent_of = {tid: par for tid, (go, par, vals) in trans.items()}
        name_of = {tid: names.get(go, f"go_{go}") for tid, (go, par, vals) in trans.items()}
        roots = [tid for tid, par in parent_of.items() if par not in trans]
        if len(roots) != 1:
            print(f"  prefab {rid}: {len(roots)} transform goc -> bo cay", file=sys.stderr)
            return None
        nodes = {}

        def path(tid):
            chain = []
            while tid in trans and tid != roots[0]:
                chain.append(name_of[tid])
                tid = parent_of[tid]
            return "/".join(reversed(chain))

        for tid, (go, par, vals) in trans.items():
            if tid == roots[0]:
                continue
            qx, qy, qz, qw, tx, ty, tz, sx, sy, sz = vals
            nodes[path(tid)] = [round(v, 6) for v in (-tx, ty, tz, qx, -qy, -qz, qw, sx, sy, sz)]
        return dict(root=name_of[roots[0]], cab=src["cab"], nodes=nodes)

    for rid, slot in prefabs.items():
        entry_ = dict(clips={k: v for k, v in slot.items() if str(v) in manifest["clips"]})
        try:
            h = hierarchy(rid)
        except Exception as ex:  # noqa: BLE001
            h = None
            print(f"  prefab {rid}: khong doc duoc cay transform ({type(ex).__name__}: {str(ex)[:80]})", file=sys.stderr)
        if h:
            entry_["hierarchy"] = h
            print(f"  prefab {rid}: cay transform goc '{h['root']}', {len(h['nodes'])} node")
        manifest["prefabs"][str(rid)] = entry_
    with open(man_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=1)
    print(f"  {ok}/{len(items)} clip -> {args.out} (clips.json: {len(manifest['prefabs'])} prefab)")


if __name__ == "__main__":
    main()
