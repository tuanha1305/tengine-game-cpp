#!/usr/bin/env python3
"""Xuat bank am thanh theo map tu lacduong-threejs cho te_cooker --audio (chi thu vien chuan, chi doc lacduong).

Doc `lacduong/assets/maps/audio/<map>.json` (pipeline/audio_catalog.py: `music`, `ambient` = id track;
`conditional` = AudioSource dat trong canh voi position Unity, near/far, volume, pitch, loop, file) va chep cac
file Ogg (`assets/maps/audio/<id>.ogg`, da giai ma tu FSB5) sang `<out>/audio/<map>/`, roi ghi
`<out>/audio/<map>.txt`:

    zone <map>
    music file=<map>/10012.ogg
    ambient file=<map>/10716.ogg
    source id=<n> x= y= z= near=<m> far=<m> volume=<v> pitch=<p> loop=0|1 auto=0|1 file=<map>/<id>.ogg name=<ten>

`position` trong catalog da o khong gian three.js/glTF (sound.js `position.fromArray(source.position)`, trung voi
bang spawn: x am o 008_SZ) nen giu nguyen, khong doi dau nhu export_spawns.py. Moi thu sinh ra la tai nguyen tham
chieu (docs/06 §0): ghi ngoai repo, cook --source-class reference, khong commit.
"""
import argparse
import json
import os
import shutil
import sys


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lacduong", required=True, help="thu muc lacduong-threejs (chi doc)")
    ap.add_argument("--map", required=True, help="ten map, vd 008_SZ")
    ap.add_argument("--out", required=True, help="thu muc goc output (vd resource3d-anim); ghi <out>/audio/")
    ap.add_argument("--no-sources", action="store_true", help="bo nguon dat trong canh (chi nhac + moi truong)")
    args = ap.parse_args()

    cat_path = os.path.join(args.lacduong, "assets", "maps", "audio", f"{args.map}.json")
    if not os.path.isfile(cat_path):
        print(f"khong co catalog {cat_path}", file=sys.stderr)
        return 1
    with open(cat_path, encoding="utf-8") as f:
        cat = json.load(f)
    src_dir = os.path.join(args.lacduong, "assets", "maps", "audio")
    out_dir = os.path.join(args.out, "audio", args.map)
    os.makedirs(out_dir, exist_ok=True)
    copied = {}

    def take(track):
        if track is None or int(track) < 0:
            return None
        name = cat.get("files", {}).get(str(track)) or f"{track}.ogg"
        src = os.path.join(src_dir, name)
        if not os.path.isfile(src):
            print(f"  thieu file {src}", file=sys.stderr)
            return None
        if name not in copied:
            shutil.copyfile(src, os.path.join(out_dir, name))
            copied[name] = True
        return f"{args.map}/{name}"

    lines = [f"# sinh boi export_audio.py tu {os.path.relpath(cat_path, args.lacduong)} (tai nguyen tham chieu, khong commit)",
             f"zone {args.map}"]
    music = take(cat.get("music"))
    ambient = take(cat.get("ambient"))
    if music:
        lines.append(f"music file={music}")
    if ambient:
        lines.append(f"ambient file={ambient}")
    n_src = 0
    if not args.no_sources:
        for s in cat.get("conditional", []) + cat.get("sources", []):
            f = take(s.get("track", s.get("sound")))
            if not f or not s.get("position"):
                continue
            x, y, z = s["position"]
            name = str(s.get("name", "")).replace("\n", " ")
            lines.append(
                f"source id={int(s.get('id', 0))} x={x:.3f} y={y:.3f} z={z:.3f} near={float(s.get('near', 5)):.2f} "
                f"far={float(s.get('far', 10)):.2f} volume={float(s.get('volume', 1)):.2f} pitch={float(s.get('pitch', 1)):.2f} "
                f"loop={1 if s.get('loop', True) else 0} auto={1 if s.get('auto', True) else 0} file={f} name={name}")
            n_src += 1
    txt = os.path.join(args.out, "audio", f"{args.map}.txt")
    with open(txt, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"{txt}: nhac {'co' if music else 'khong'}, moi truong {'co' if ambient else 'khong'}, {n_src} nguon, "
          f"{len(copied)} file ogg -> {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
