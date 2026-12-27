#!/usr/bin/env python3
"""Prepare a local, ad hoc signed, dependency-checked Apple silicon Studio bundle."""
from argparse import ArgumentParser
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile


def run(*args):
    return subprocess.run(list(map(str, args)), check=True, text=True, stdout=subprocess.PIPE).stdout


def icon(destination, work, root):
    iconset = work / "Studio.iconset"
    iconset.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            suffix = "@2x" if scale == 2 else ""
            path = iconset / f"icon_{size}x{size}{suffix}.png"
            run("rsvg-convert", "-w", size * scale, "-h", size * scale, "-o", path,
                root / "resources/studio/AppIcon.svg")
    run("iconutil", "-c", "icns", "-o", destination, iconset)


def check_binary(file):
    architectures = run("xcrun", "lipo", "-archs", file).split()
    if "arm64" not in architectures:
        raise ValueError(f"Missing arm64 in {file.name}: {architectures}")
    for line in run("xcrun", "otool", "-L", file).splitlines()[1:]:
        dep = line.strip().split(" (", 1)[0]
        if not dep.startswith(("/usr/lib/", "/System/Library/")):
            raise ValueError(f"Non-system dependency in {file.name}: {dep}")


def main():
    root = Path(__file__).resolve().parents[2]
    cli = ArgumentParser(description=__doc__)
    cli.add_argument("build", type=Path)
    cli.add_argument("output", type=Path, help="New distribution folder with STAR.app and plugins/, or a .app path")
    cli.add_argument("--brushes", type=Path, help="Private Studio brush library for this bundle")
    cli.add_argument("--input", type=Path, help="Optional portable input preset")
    cli.add_argument("--sdk", type=Path, required=True)
    cli.add_argument("--codecs", type=Path, help="Sources used for libpng and libjpeg-turbo")
    cli.add_argument("--json-license", type=Path)
    cli.add_argument("--notices", type=Path, help="Additional notices for libraries used by this build")
    args = cli.parse_args()
    dest = args.output.absolute()
    distribution = dest.suffix != ".app"
    if dest.exists() or dest.is_symlink():
        cli.error("Choose a new destination")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as temporary:
        work = Path(temporary)
        product = work / dest.name
        stage = product / "STAR.app" if distribution else product
        bundle = stage / "Contents"
        binaries = bundle / "MacOS"
        binaries.mkdir(parents=True)
        resources = bundle / "Resources"
        notices = resources / "Licenses"
        notices.mkdir(parents=True)
        info = plistlib.loads((args.build / "StudioInfo.plist").read_bytes())
        info.update(CFBundleName="STAR", CFBundleDisplayName="STAR",
                    CFBundleIconFile="Studio.icns", CFBundleDevelopmentRegion="zh-Hans",
                    CFBundleLocalizations=["zh-Hans", "ja", "en"],
                    NSHighResolutionCapable=True, LSApplicationCategoryType="public.app-category.graphics-design")
        for exe in ("retas_render_worker", "retas_extension_host", "STAR"):
            file = binaries / exe
            shutil.copy2(args.build / exe, file)
            run("xcrun", "strip", file)
            check_binary(file)
            run("codesign", "--force", "--sign", "-", "--timestamp=none", file)
        (bundle / "Info.plist").write_bytes(plistlib.dumps(info, sort_keys=False))
        (resources / "locales").mkdir()
        for locale in info["CFBundleLocalizations"]:
            shutil.copy2(args.build / "locales" / (locale + ".msgpack"), resources / "locales")
        if args.input:
            shutil.copy2(args.input, resources / "stylos-input.json")
        if args.brushes:
            shutil.copy2(args.brushes, resources / "brushes.msgpack")
        icon(resources / "Studio.icns", work, root)
        files = {"STAR.txt": root / "LICENSE",
                 "spiderUI.txt": root / "external/spiderUI/LICENSE",
                 "SDL3.txt": args.sdk / "share/licenses/SDL3/LICENSE.txt",
                 "HoverPlanePicker.txt": root / "src/studio/extensions/hover_picker/LICENSE.txt"}
        if args.notices:
            for item in args.notices.iterdir():
                if item.is_file() and not item.is_symlink() and (item.suffix == ".txt" or item.name == "README.ijg"):
                    files.setdefault(item.name, item)
        if args.codecs and args.json_license:
            files.update({"libpng.txt": args.codecs / "libpng/LICENSE",
                          "libjpeg-turbo.txt": args.codecs / "libjpeg-turbo/LICENSE.md",
                          "README.ijg": args.codecs / "libjpeg-turbo/README.ijg",
                          "nlohmann-json.txt": args.json_license})
            for folder in ("zlib", "zlib-src"):
                if (args.codecs / folder / "LICENSE").is_file():
                    files["zlib.txt"] = args.codecs / folder / "LICENSE"
        for name in ("libpng.txt", "libjpeg-turbo.txt", "README.ijg", "nlohmann-json.txt"):
            if name not in files:
                cli.error("Supply --notices or both --codecs and --json-license")
        for name, source in files.items():
            shutil.copyfile(source, notices / name)
        shutil.copyfile(args.build / "PhotoSpider.txt", notices / "PhotoSpider.txt")
        (resources / "Credits.txt").write_text(
            "This software is based in part on the work of the Independent JPEG Group.\n"
            "See Licenses for component notices.\n", encoding="utf-8")
        run("codesign", "--force", "--sign", "-", "--timestamp=none", stage)
        run("codesign", "--verify", "--deep", "--strict", "--verbose=2", stage)
        if distribution:
            (product / "plugins").mkdir()
        product.rename(dest)
        print(dest)


if __name__ == "__main__":
    main()
