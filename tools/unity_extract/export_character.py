#!/usr/bin/env python3
"""Build cooker Character XML from a skinned GLB and a portable equipment/clip map."""
import argparse
import json
import math
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parent))
from inject_clips import read_glb


def attributes(values):
    return {key: str(value).lower() if isinstance(value, bool) else str(value)
            for key, value in values.items()}


def export(driver, recipe, out):
    data, _ = read_glb(driver)
    spec = json.loads(recipe.read_text(encoding="utf8"))
    joints = {data["nodes"][j].get("name") for skin in data["skins"] for j in skin["joints"]}
    durations = {}
    for anim in data.get("animations", []):
        if anim.get("name"):
            durations[anim["name"]] = max(data["accessors"][s["input"]]["max"][0]
                                           for s in anim["samplers"])
    root = ET.Element("Character", name=spec["name"], driver="scenes/" + driver.stem)
    for key in ("walkSpeed", "runSpeed"):
        if key in spec:
            root.set(key, str(spec[key]))
    for state, motion in spec["motions"].items():
        clip = motion.pop("clip")
        duration = durations[clip]
        if not math.isfinite(duration) or duration <= 0:
            raise ValueError(f"{clip}: no time range")
        if motion.get("mask") and motion["mask"] not in joints:
            raise ValueError(f"{clip}: unknown mask root")
        events = motion.pop("events", [])
        if "eventsFrom" in motion:
            source = recipe.parent / motion.pop("eventsFrom")
            for event in json.loads(source.read_text(encoding="utf8")).get("events", []):
                key = event.get("functionName", event.get("name"))
                mapped = spec.get("eventMap", {}).get(key)
                if mapped:
                    events.append(dict(mapped, time=event["time"]))
        node = ET.SubElement(root, "Motion", state=state, clip=f"animations/{driver.stem}/{clip}",
                             duration=str(duration), **attributes(motion))
        for event in events:
            if "time" in event:
                event["phase"] = event.pop("time") / duration
            if not 0 <= event["phase"] < 1:
                raise ValueError(f"{clip}: event outside [0, duration)")
        for event in sorted(events, key=lambda e: e["phase"]):
            ET.SubElement(node, "Event", attributes(event))
    for item in spec.get("parts", []):
        if item.get("socket") and item["socket"] not in joints:
            raise ValueError(f"{item['name']}: unknown socket")
        ET.SubElement(root, "Part", attributes(item))
    out.parent.mkdir(parents=True, exist_ok=True)
    ET.ElementTree(root).write(out, encoding="utf-8", xml_declaration=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("driver", "recipe", "out"):
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args()
    export(args.driver, args.recipe, args.out)
