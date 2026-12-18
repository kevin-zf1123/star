#!/usr/bin/env python3
"""Export a single CrossOver Stylos profile to the desktop's portable input settings."""
import argparse
import json
from pathlib import Path
import re
import struct


class Archive:
    def __init__(self, data):
        self.data = memoryview(data)
        self.pos = 0

    def take(self, size):
        start = self.pos
        self.pos += size
        if self.pos > len(self.data):
            raise ValueError("Truncated Stylos profile")
        return self.data[start:self.pos].tobytes()

    def number(self, size=4, endian="little"):
        return int.from_bytes(self.take(size), endian)

    def section(self):
        return Archive(self.take(self.number()))

    def rows(self):
        for _ in range(self.number()):
            yield self.section()


def read_shortcuts(path):
    stream = Archive(path.read_bytes())
    if stream.take(4) != b"CARC" or stream.number(2) >> 8 > 1 or stream.section().take(4) != b"SLTS":
        raise ValueError("Expected a Stylos shortcut.rac archive")
    commands = []
    for row in stream.section().rows():
        commands.append([row.take(row.number(2)).decode("ascii"), row.number(2), row.number(2)])
    tools = []
    for row in stream.section().rows():
        tools.append([row.take(4)[::-1].decode("ascii"), row.number(1)])
    return dict(commands=commands, tools=tools)


def read_tool(root, name, all_sets=False):
    file = root / "Tool" / name / "pref.pff"
    if not file.exists():
        return {}
    fields = {}
    reader = Archive(file.read_bytes())
    while reader.pos != len(reader.data):
        key = reader.take(reader.number(2, "big")).decode("ascii")
        value = reader.take(reader.number(2, "big"))
        if len(value) in (4, 8):
            fields.setdefault(key, struct.unpack(">i" if len(value) == 4 else ">d", value)[0])
    if "CurrentSet" in fields:
        if all_sets:
            indices = sorted({int(k.split("-")[-1]) for k in fields if k.startswith("PenWidthPx-")})
            return fields["CurrentSet"], [(i, {k.rsplit("-", 1)[0]: v for k, v in fields.items()
                                                 if k.endswith("-" + str(i))}) for i in indices]
        suffix = "-" + str(fields["CurrentSet"])
        return {key[:-len(suffix)]: v for key, v in fields.items() if key.endswith(suffix)}
    return fields


def section(text, key):
    marker = "[" + key.replace("\\", "\\\\") + "]"
    return next((item for item in text.split("\n\n") if item.startswith(marker)), "")


def dword(text, name, fallback):
    value = re.search('^"' + name + '"=dword:([0-9a-fA-F]+)$', text, re.M)
    return int(value[1], 16) if value else fallback


def modifiers(section_text):
    raw = re.search(r'^"Profile"=hex:([a-fA-F0-9, ]+)$', section_text.replace("\\\n", ""), re.M)
    if not raw:
        return None
    data = bytes.fromhex(raw[1].replace(",", ""))
    version, flags, count = struct.unpack_from("<III", data)
    if version != 2 or len(data) != 12 + count * 16:
        raise ValueError("Unrecognized Stylos modifier profile")
    rules = list(struct.iter_unpack("<IIII", data[12:]))
    # modifier-manager/model.h supplies these when no explicit rule exists.
    hand = 8 if flags & 8 else 1
    for mask, action in ((hand, int.from_bytes(b"HAND", "big")), (9, 12)):
        if not any(r[:3] == (0, 0, mask) for r in rules):
            rules.append((0, 0, mask, action))
    return dict(flags=flags, rules=rules)


def export(bottle, command_mapping="alt"):
    prefs = bottle / "drive_c/users/crossover/AppData/Roaming/CELSYS/RETAS STUDIO/Stylos/2.0/Preference"
    data = read_shortcuts(prefs / "shortcut.rac")
    registry = (bottle / "user.reg").read_text(encoding="utf-8")
    mod = section(registry, r"Software\RETAS\StylosModifiers")
    rules = modifiers(mod)
    if rules is not None:
        data["modifierManager"] = rules
    multi = section(registry, r"Software\CELSYS\RETAS STUDIO\Stylos\MultiCel")
    data["commandIsAlt"] = command_mapping == "alt"
    if command_mapping == "control":
        data["commandIsControl"] = True
    data["ordinaryDigits"] = bool(dword(multi, "OrdinaryDigits", 0))
    data["pagingEnabled"] = bool(dword(multi, "PagingEnabled", 0))
    data["pagingChord"] = dword(multi, "PagingChord", ord("F"))
    data["lineSelectionChord"] = dword(section(registry, r"Software\RETAS\Stylos\LineSelection"), "ToolChord", 0)
    data["modifierPanelChord"] = dword(mod, "EditorKey", 0)
    data["presets"] = {t: read_tool(prefs, t) for t in ("PenTool", "EraserTool", "LineTool", "JointLineTool", "LineSmoothTool", "LineVolumeTool", "LinePushTool")}
    data["subtools"] = []
    for tag, tool, title in (("PEN ", "PenTool", "@layout.pen"), ("ERAS", "EraserTool", "@layout.eraser")):
        sets = read_tool(prefs, tool, True)
        if not sets:
            continue
        current, values = sets
        for index, settings in values:
            data["subtools"].append({"id": f"stylos/{tag.strip()}/{index}", "tool": tag,
                                     "title": title + " " + str(index + 1), "selected": index == current,
                                     "settings": settings})
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bottle", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--command-mapping", choices=("alt", "control", "independent"), default="alt",
                        help="Physical Command key as seen by Stylos in this bottle")
    args = parser.parse_args()
    profile = export(args.bottle, args.command_mapping)
    body = json.dumps(profile, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("x", encoding="utf-8") as f:
        f.write(body)
    print(f"{len(profile['commands'])} menu entries, {len(profile['tools'])} tools, "
          f"{len(profile.get('modifierManager', {}).get('rules', []))} modifier rules")
