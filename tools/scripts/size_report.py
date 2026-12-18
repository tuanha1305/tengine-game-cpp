#!/usr/bin/env python3
"""Size report (roadmap Phase 3): liet ke kich thuoc binary/pak trong thu muc build, ghi bang Markdown ra stdout (va
$GITHUB_STEP_SUMMARY neu co), loi neu file vuot nguong.

  python tools/scripts/size_report.py <build-dir> [--max-so-mb N] [--max-exe-mb N] [--top 25] [--summary <file>]

Dem: .so/.dll/.exe/.a/.lib (binary), .pak/.manifest (asset), .apk. Khong can thu vien ngoai."""
import argparse
import os
import sys

BIN_EXT = {".so", ".dll", ".exe", ".dylib", ".apk", ".aab"}
LIB_EXT = {".a", ".lib"}
ASSET_EXT = {".pak", ".manifest"}


def human(n: int) -> str:
    for unit in ("B", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            return f"{n:.1f} {unit}" if unit != "B" else f"{n} B"
        n /= 1024.0
    return f"{n:.1f} GB"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("build_dir")
    ap.add_argument("--max-so-mb", type=float, default=0.0, help="loi neu .so/.dll/.exe lon hon (0 = khong kiem tra)")
    ap.add_argument("--max-exe-mb", type=float, default=0.0)
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--summary", default=os.environ.get("GITHUB_STEP_SUMMARY", ""))
    args = ap.parse_args()

    rows = []
    for root, dirs, files in os.walk(args.build_dir):
        dirs[:] = [d for d in dirs if d not in ("CMakeFiles", ".cmake", "_deps")]
        for f in files:
            ext = os.path.splitext(f)[1].lower()
            if ext in BIN_EXT or ext in LIB_EXT or ext in ASSET_EXT:
                p = os.path.join(root, f)
                try:
                    sz = os.path.getsize(p)
                except OSError:
                    continue
                kind = "binary" if ext in BIN_EXT else "lib" if ext in LIB_EXT else "asset"
                rows.append((sz, kind, os.path.relpath(p, args.build_dir).replace("\\", "/")))
    rows.sort(reverse=True)
    totals = {}
    for sz, kind, _ in rows:
        totals[kind] = totals.get(kind, 0) + sz

    out = []
    out.append(f"### Size report `{os.path.basename(os.path.abspath(args.build_dir))}`")
    out.append("")
    out.append("| Loai | Tong | So file |")
    out.append("|---|---:|---:|")
    for kind in ("binary", "lib", "asset"):
        cnt = sum(1 for r in rows if r[1] == kind)
        out.append(f"| {kind} | {human(totals.get(kind, 0))} | {cnt} |")
    out.append("")
    out.append(f"| File ({min(args.top, len(rows))} lon nhat) | Loai | Kich thuoc |")
    out.append("|---|---|---:|")
    for sz, kind, rel in rows[: args.top]:
        out.append(f"| `{rel}` | {kind} | {human(sz)} |")
    text = "\n".join(out) + "\n"
    sys.stdout.write(text)
    if args.summary:
        try:
            with open(args.summary, "a", encoding="utf-8") as fh:
                fh.write(text + "\n")
        except OSError as e:
            print(f"(khong ghi summary: {e})", file=sys.stderr)

    bad = []
    for sz, kind, rel in rows:
        ext = os.path.splitext(rel)[1].lower()
        if args.max_so_mb > 0 and ext in (".so", ".dll", ".dylib") and sz > args.max_so_mb * 1024 * 1024:
            bad.append((rel, sz, args.max_so_mb))
        if args.max_exe_mb > 0 and ext in (".exe", ".apk", ".aab") and sz > args.max_exe_mb * 1024 * 1024:
            bad.append((rel, sz, args.max_exe_mb))
    for rel, sz, lim in bad:
        print(f"VUOT NGUONG: {rel} = {human(sz)} > {lim} MB", file=sys.stderr)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
