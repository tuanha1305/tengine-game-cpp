#!/usr/bin/env python3
"""Xuat bang spawn NPC theo map tu lacduong-threejs cho te_cooker --spawns (chi thu vien chuan + goi 2 script canh).

Doc `lacduong/assets/maps/npc/<map>.json` (muc `type: quest` = ClientSceneNpc da dat trong canh: prefab, x/z toa do
ban do, yaw do, conditions [quest bat dau, kieu, quest ket thuc, kieu]) + `models/<prefab>.json` (GLB tung part, scale,
static, transform/rootTransform, attached) + `actor-materials/index.json` (texture thay theo prefab) roi ghi file text
`<out>/spawns/<map>.txt`:

    zone <map>
    npc scene=<ten scene> x=<-x> z=<z> yaw=<-yaw> scale=<s> clip=idle [quest=s,m,e,m] prefab=<id> uid=<uid> name=<ten>

Quy uoc giong trinh xem three.js (`map-npc.js`): vi tri glTF = (-x, nen, z) (GLB da doi dau truc X so voi Unity),
`rotation.y = -yaw` (do), scale uniform tu model; cao do y de cooker do nen (ray xuong tam giac tinh cua zone).
`quest=`: dieu kien hien NPC (mission-state.js present()) -> runtime world::NpcSpawner loc theo trang thai nhiem vu.
`--inject`: voi moi prefab trong map goi decode_clips.py (1 lan, moi prefab) + inject_clips.py (part dau = than; part
skin cung rig --part; vu khi cam tay --part-bone; mo hinh tinh --root-transform/--part-transform; texture thay
--texture) -> `<out>/npc/<map>/<scene>.glb` de cook cung zone (`--input <out>/npc/<map>`).
Moi thu sinh ra la tai nguyen tham chieu (docs/06 §0): ghi ngoai repo, cook --source-class reference, khong commit.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
IDENTITY = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def scene_name(prefab, glb):
    stem = os.path.splitext(os.path.basename(glb))[0]
    stem = re.sub(r"__.*$", "", stem)  # npc_qingniannanzi__89_420_37668... -> npc_qingniannanzi
    stem = re.sub(r"[^A-Za-z0-9_]", "_", stem)
    return f"{stem}_{prefab}"


def mat_mul(a, b):
    out = [0.0] * 16
    for c in range(4):
        for r in range(4):
            out[c * 4 + r] = sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4))
    return out


def mat_arg(m):
    return ",".join(f"{x:.6g}" for x in m)


def is_identity(m):
    return max(abs(a - b) for a, b in zip(m, IDENTITY)) < 1e-6


def load_json(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lacduong", required=True, help="thu muc lacduong-threejs")
    ap.add_argument("--resource3d", required=True, help="thu muc resource3d (GLB tham chieu: npc/models/*.glb)")
    ap.add_argument("--map", required=True, action="append", help="ten map (008_SZ...), lap lai duoc")
    ap.add_argument("--out", required=True, help="thu muc goc ket qua (resource3d-anim): spawns/, clips/, npc/<map>/")
    ap.add_argument("--inject", action="store_true", help="giai ma clip + ghep vao GLB cho moi prefab trong map")
    ap.add_argument("--roles", default="idle,walk,run,alert", help="vai clip lay khi --inject")
    ap.add_argument("--python", default=sys.executable, help="python chay decode_clips (can NumPy)")
    ap.add_argument("--force", action="store_true", help="ghi de GLB da co trong npc/<map> (mac dinh bo qua)")
    args = ap.parse_args()

    lac = os.path.abspath(args.lacduong)
    npc_dir = os.path.join(lac, "assets", "maps", "npc")
    models_dir = os.path.join(args.resource3d, "npc", "models")
    out = os.path.abspath(args.out)
    os.makedirs(os.path.join(out, "spawns"), exist_ok=True)
    # bang vat lieu NPC: overrides[prefab][file][prim] -> material -> tid.png (actor-materials/), chi khi usage co 'models'
    mats_dir = os.path.join(npc_dir, "actor-materials")
    actor = load_json(os.path.join(mats_dir, "index.json")) if os.path.isfile(os.path.join(mats_dir, "index.json")) else {}

    def textures_for(prefab, file):
        pid = str(prefab)
        if "models" not in (actor.get("usage", {}).get(pid, {}).get(file) or []):
            return []
        out_args = []
        for i, link in sorted(actor["overrides"][pid][file].items(), key=lambda kv: int(kv[0])):
            png = os.path.join(mats_dir, actor["materials"][link["material"]]["tid"] + ".png")
            if os.path.isfile(png):
                out_args.append(f"{file}:{i}={png}")
        return out_args

    exists = lambda pt: os.path.isfile(os.path.join(models_dir, pt["file"]))  # noqa: E731
    all_prefabs = {}  # prefab -> dict(glb, static, scene, model_clip, inject_args, has_parts)
    maps = {}
    for m in args.map:
        entries = load_json(os.path.join(npc_dir, f"{m}.json"))
        quest = [e for e in entries if e.get("type") == "quest" and e.get("prefab")]
        seen, skipped, nomodel, rows, gated = set(), 0, [], [], 0
        for e in sorted(quest, key=lambda e: (e["prefab"], e["x"], e["z"], e.get("conditions") or [])):
            cond = [int(c) for c in (e.get("conditions") or [0, 0, 0, 0])][:4] + [0] * 4
            cond = cond[:4] if cond[0] else [0, 0, 0, 0]
            key = (e["prefab"], e["x"], e["z"], tuple(cond))
            if key in seen:  # cung prefab, cung cho, cung dieu kien -> 1 the hien
                skipped += 1
                continue
            seen.add(key)
            mp = os.path.join(npc_dir, "models", f"{e['prefab']}.json")
            model = load_json(mp) if os.path.isfile(mp) else None
            parts = (model or {}).get("parts") or []
            # than = part nhieu joint nhat (thu tu part khong co dinh: vu khi/khien/toc co the dung truoc). Nhan vat kieu
            # nguoi choi: than `close_*` khong co trong resource3d -> bo ca prefab.
            body = max(parts, key=lambda pt: len(pt.get("joints") or [])) if parts else None
            if body is None or not exists(body):
                nomodel.append((e["prefab"], e["name"], body["file"].split("__")[0] if body else "khong co model"))
                continue
            if e["prefab"] not in all_prefabs:
                static = bool(model.get("static"))
                root = model.get("rootTransform") or IDENTITY
                inject = []
                missing, dropped = [], []
                root_m = mat_mul(root, body.get("transform") or IDENTITY) if static else IDENTITY
                if not is_identity(root_m):
                    inject += ["--root-transform", mat_arg(root_m)]
                inject += ["--texture=" + t for t in textures_for(e["prefab"], body["file"])]
                for pt in parts:
                    if pt is body:
                        continue
                    short = pt["file"].split("__")[0]
                    if not exists(pt):
                        missing.append(short)
                        continue
                    path = os.path.join(models_dir, pt["file"])
                    if pt.get("attached") and pt.get("joints"):  # vat cung theo 1 node cua rig (vu khi cam tay)
                        inject += ["--part", path, "--part-bone", f"{pt['file']}={pt['joints'][0]}"]
                    elif pt.get("joints"):  # part skin cung rig
                        inject += ["--part", path]
                    elif static:  # mo hinh tinh nhieu part: node cung
                        inject += ["--part", path, "--part-transform",
                                   f"{pt['file']}={mat_arg(mat_mul(root, pt.get('transform') or IDENTITY))}"]
                    else:  # rigidBone (gan xuong bang transform rieng), chua ho tro
                        dropped.append(short)
                        continue
                    inject += ["--texture=" + t for t in textures_for(e["prefab"], pt["file"])]
                if missing or dropped:
                    print(f"  prefab {e['prefab']} ({e['name']}): " + "; ".join(
                        filter(None, [f"thieu part {missing}" if missing else "", f"bo part cung {dropped}" if dropped else ""])))
                all_prefabs[e["prefab"]] = dict(glb=body["file"], static=static, scene=scene_name(e["prefab"], body["file"]),
                                                model_clip=bool(model.get("clip")), inject=inject)
            if cond[0]:
                gated += 1
            scale = model.get("scale") or [1, 1, 1]
            rows.append((e, all_prefabs[e["prefab"]]["scene"], float(scale[1]), cond))
        maps[m] = (rows, sum(1 for x in entries if x.get("type") == "navigation"), len(quest), skipped, nomodel, gated)
    has_clip = {}  # scene -> True neu GLB ghep duoc clip idle
    if args.inject:
        # 1 lan decode cho moi prefab (clips.json gop); roi inject tung GLB
        clips_dir = os.path.join(out, "clips")
        cmd = [args.python, os.path.join(HERE, "decode_clips.py"), "--lacduong", lac, "--out", clips_dir, "--roles", args.roles]
        for p in sorted(all_prefabs):
            cmd += ["--prefab", str(p)]
        print("decode:", len(all_prefabs), "prefab")
        subprocess.run(cmd, check=True)
        man = load_json(os.path.join(clips_dir, "clips.json"))
        ok = 0
        for p, info in sorted(all_prefabs.items()):
            src = os.path.join(models_dir, info["glb"])
            scene = info["scene"]
            pre = man["prefabs"].get(str(p))
            for m in args.map:  # GLB ghi theo map (zone nao cook thu muc do)
                dst = os.path.join(out, "npc", m, f"{scene}.glb")
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                if os.path.isfile(dst) and not args.force:
                    has_clip[scene] = has_clip.get(scene, "idle" in (pre or {}).get("clips", {}))
                    continue
                no_clip = info["static"] or not pre or not pre.get("clips")
                if no_clip and not info["inject"]:
                    shutil.copyfile(src, dst)  # 1 part, khong clip, khong doi gi: giu nguyen GLB
                    print(f"  {scene}: sao chep (khong clip)")
                    has_clip[scene] = False
                    continue
                cmd = [sys.executable, "-I", os.path.join(HERE, "inject_clips.py"), "--glb", src, "--out", dst] + info["inject"]
                if not no_clip:
                    cmd += ["--manifest", os.path.join(clips_dir, "clips.json"), "--prefab", str(p)]
                r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
                if r.returncode != 0:
                    print(f"  {scene}: inject loi\n{r.stdout[-600:]}{r.stderr[-600:]}")
                    shutil.copyfile(src, dst)
                    has_clip[scene] = False
                    continue
                last = [l for l in r.stdout.splitlines() if "animation them" in l]
                print(f"  {scene}: {last[-1].strip() if last else 'ok'}")
                has_clip[scene] = not no_clip and "idle" in pre["clips"]
                ok += 0 if no_clip else 1
        print(f"inject xong: {ok}/{len(all_prefabs)} GLB co clip")
        # GLB cu khong con prefab nao dung (chay lai sau khi loc) -> xoa, keo cooker coi la zone rieng
        keep = {info["scene"] + ".glb" for info in all_prefabs.values()}
        for m in args.map:
            d = os.path.join(out, "npc", m)
            for f in os.listdir(d) if os.path.isdir(d) else []:
                if f.endswith(".glb") and f not in keep:
                    os.remove(os.path.join(d, f))
                    print(f"  xoa GLB cu {m}/{f}")
    for m, (rows, nav, nquest, skipped, nomodel, gated) in maps.items():
        lines = [f"# spawn NPC {m} tu lacduong-threejs (assets/maps/npc/{m}.json): {nquest} muc quest, {nav} diem navigation (bo)",
                 "# x,z = toa do glTF (da doi dau X); yaw = do quanh +Y (= -yaw Unity); y do cooker do nen;",
                 "# quest=batdau,kieu,ketthuc,kieu = dieu kien hien (mission-state.js present(); khong co = luon hien)",
                 f"zone {m}"]
        for e, scene, scale, cond in rows:
            info = all_prefabs[e["prefab"]]
            idle = has_clip[scene] if scene in has_clip else (info["model_clip"] and not info["static"])
            clip = "clip=idle" if idle else "clip=none"
            name = str(e.get("name") or "").replace("\n", " ").strip()
            quest = f" quest={cond[0]},{cond[1]},{cond[2]},{cond[3]}" if cond[0] else ""
            lines.append(f"npc scene={scene} x={-float(e['x']):g} z={float(e['z']):g} yaw={-float(e.get('yaw') or 0):g} "
                         f"scale={scale:g} {clip}{' static=1' if info['static'] else ''}{quest} prefab={e['prefab']} "
                         f"uid={e.get('uid', 0)} name={name}")
        path = os.path.join(out, "spawns", f"{m}.txt")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        prefabs = {e["prefab"] for e, _, _, _ in rows}
        print(f"{m}: {len(rows)} spawn ({gated} theo dieu kien nhiem vu; bo {skipped} trung, {len(nomodel)} khong co model/GLB than), "
              f"{len(prefabs)} prefab -> {path}")
        for p, n, why in nomodel:
            print(f"  bo prefab {p} ({n}): {why}")


if __name__ == "__main__":
    main()
