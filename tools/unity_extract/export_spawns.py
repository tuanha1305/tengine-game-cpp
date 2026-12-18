#!/usr/bin/env python3
"""Xuat bang spawn NPC theo map tu lacduong-threejs cho te_cooker --spawns (chi thu vien chuan + goi 2 script canh).

Doc `lacduong/assets/maps/npc/<map>.json` (muc `type: quest` = ClientSceneNpc da dat trong canh: prefab, x/z toa do
ban do, yaw do) + `models/<prefab>.json` (GLB tung part, scale) roi ghi file text `<out>/spawns/<map>.txt`:

    zone <map>
    npc scene=<ten scene> x=<-x> z=<z> yaw=<-yaw> scale=<s> clip=idle prefab=<id> uid=<uid> name=<ten>

Quy uoc giong trinh xem three.js (`map-npc.js`): vi tri glTF = (-x, nen, z) (GLB da doi dau truc X so voi Unity),
`rotation.y = -yaw` (do), scale uniform tu model; cao do y de cooker do nen (ray xuong tam giac tinh cua zone).
`--inject`: voi moi prefab trong map goi decode_clips.py (1 lan, moi prefab) + inject_clips.py (part dau = than)
-> `<out>/npc/<map>/<scene>.glb` de cook cung zone (`--input <out>/npc/<map>`).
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


def scene_name(prefab, glb):
    stem = os.path.splitext(os.path.basename(glb))[0]
    stem = re.sub(r"__.*$", "", stem)  # npc_qingniannanzi__89_420_37668... -> npc_qingniannanzi
    stem = re.sub(r"[^A-Za-z0-9_]", "_", stem)
    return f"{stem}_{prefab}"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lacduong", required=True, help="thu muc lacduong-threejs")
    ap.add_argument("--resource3d", required=True, help="thu muc resource3d (GLB tham chieu: npc/models/*.glb)")
    ap.add_argument("--map", required=True, action="append", help="ten map (008_SZ...), lap lai duoc")
    ap.add_argument("--out", required=True, help="thu muc goc ket qua (resource3d-anim): spawns/, clips/, npc/<map>/")
    ap.add_argument("--inject", action="store_true", help="giai ma clip + ghep vao GLB cho moi prefab trong map")
    ap.add_argument("--roles", default="idle,walk,run,alert", help="vai clip lay khi --inject")
    ap.add_argument("--python", default=sys.executable, help="python chay decode_clips (can NumPy)")
    args = ap.parse_args()

    lac = os.path.abspath(args.lacduong)
    npc_dir = os.path.join(lac, "assets", "maps", "npc")
    out = os.path.abspath(args.out)
    os.makedirs(os.path.join(out, "spawns"), exist_ok=True)
    all_prefabs = {}  # prefab -> (glb than, static, scene, co clip theo model)
    maps = {}  # map -> (quest da loc, so navigation, bo trung, khong model)
    for m in args.map:
        with open(os.path.join(npc_dir, f"{m}.json"), encoding="utf-8") as f:
            entries = json.load(f)
        quest = [e for e in entries if e.get("type") == "quest" and e.get("prefab")]
        seen, skipped, nomodel, rows = set(), 0, [], []
        for e in sorted(quest, key=lambda e: (e["prefab"], e["x"], e["z"])):
            key = (e["prefab"], e["x"], e["z"])
            if key in seen:  # cung prefab cung cho (NPC theo dieu kien nhiem vu) -> 1 the hien
                skipped += 1
                continue
            seen.add(key)
            mp = os.path.join(npc_dir, "models", f"{e['prefab']}.json")
            model = None
            if os.path.isfile(mp):
                with open(mp, encoding="utf-8") as f:
                    model = json.load(f)
            parts = (model or {}).get("parts") or []
            # part dau = than (NPC ghep nhieu part: than + vu khi/toc/mat; nhan vat kieu nguoi choi chi co vu khi trong
            # resource3d -> bo). Chua lam: ghep nhieu part vao 1 scene.
            if not parts or not os.path.isfile(os.path.join(args.resource3d, "npc", "models", parts[0]["file"])):
                nomodel.append((e["prefab"], e["name"], parts[0]["file"].split("__")[0] if parts else "khong co model"))
                continue
            glb = parts[0]["file"]
            scale = model.get("scale") or [1, 1, 1]
            scene = scene_name(e["prefab"], glb)
            all_prefabs.setdefault(e["prefab"], (glb, bool(model.get("static")), scene, bool(model.get("clip"))))
            rows.append((e, scene, float(scale[1])))
        maps[m] = (rows, sum(1 for x in entries if x.get("type") == "navigation"), len(quest), skipped, nomodel)
    has_clip = {}  # scene -> True neu GLB ghep duoc clip idle
    if args.inject:
        # 1 lan decode cho moi prefab (clips.json gop); roi inject tung GLB
        clips_dir = os.path.join(out, "clips")
        cmd = [args.python, os.path.join(HERE, "decode_clips.py"), "--lacduong", lac, "--out", clips_dir, "--roles", args.roles]
        for p in sorted(all_prefabs):
            cmd += ["--prefab", str(p)]
        print("decode:", len(all_prefabs), "prefab")
        subprocess.run(cmd, check=True)
        with open(os.path.join(clips_dir, "clips.json"), encoding="utf-8") as f:
            man = json.load(f)
        ok = 0
        for p, (glb, static, scene, _) in sorted(all_prefabs.items()):
            src = os.path.join(args.resource3d, "npc", "models", glb)
            pre = man["prefabs"].get(str(p))
            for m in args.map:  # GLB ghi theo map (zone nao cook thu muc do)
                dst = os.path.join(out, "npc", m, f"{scene}.glb")
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                if os.path.isfile(dst):
                    has_clip[scene] = has_clip.get(scene, "idle" in (pre or {}).get("clips", {}))
                    continue
                if static or not pre or not pre.get("clips"):
                    shutil.copyfile(src, dst)  # mo hinh tinh / khong giai ma duoc clip: giu nguyen GLB
                    print(f"  {scene}: sao chep (khong clip)")
                    has_clip[scene] = False
                    continue
                r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "inject_clips.py"), "--glb", src, "--out", dst,
                                    "--manifest", os.path.join(clips_dir, "clips.json"), "--prefab", str(p)],
                                   capture_output=True, text=True, encoding="utf-8", errors="replace")
                if r.returncode != 0:
                    print(f"  {scene}: inject loi\n{r.stdout[-600:]}{r.stderr[-600:]}")
                    shutil.copyfile(src, dst)
                    has_clip[scene] = False
                    continue
                last = [l for l in r.stdout.splitlines() if "animation them" in l]
                print(f"  {scene}: {last[-1].strip() if last else 'ok'}")
                has_clip[scene] = "idle" in pre["clips"]
                ok += 1
        print(f"inject xong: {ok}/{len(all_prefabs)} GLB co clip")
    for m, (rows, nav, nquest, skipped, nomodel) in maps.items():
        lines = [f"# spawn NPC {m} tu lacduong-threejs (assets/maps/npc/{m}.json): {nquest} muc quest, {nav} diem navigation (bo)",
                 "# x,z = toa do glTF (da doi dau X); yaw = do quanh +Y (= -yaw Unity); y do cooker do nen", f"zone {m}"]
        for e, scene, scale in rows:
            glb, static, _, model_clip = all_prefabs[e["prefab"]]
            idle = has_clip[scene] if scene in has_clip else (model_clip and not static)
            clip = "clip=idle" if idle else "clip=none"
            name = str(e.get("name") or "").replace("\n", " ").strip()
            lines.append(f"npc scene={scene} x={-float(e['x']):g} z={float(e['z']):g} yaw={-float(e.get('yaw') or 0):g} "
                         f"scale={scale:g} {clip}{' static=1' if static else ''} prefab={e['prefab']} uid={e.get('uid', 0)} name={name}")
        path = os.path.join(out, "spawns", f"{m}.txt")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        print(f"{m}: {len(rows)} spawn ({len(rows) + skipped} vi tri, bo {skipped} trung cho, {len(nomodel)} khong co model/GLB than) -> {path}")
        for p, n, why in nomodel:
            print(f"  bo prefab {p} ({n}): {why}")


if __name__ == "__main__":
    main()
