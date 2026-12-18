#!/usr/bin/env python3
"""Deploy and validate the native macOS bundle without a linked Homebrew Qt."""
import os
import re
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
QT = Path(os.environ.get("PAINTMAN_QT_ROOT", "/opt/homebrew/opt/qt"))
BUILD = ROOT / "build/macos-arm64"
APP = ROOT / "dist/macos/PaintMan.app"


def run(args, **kwargs):
    return subprocess.run([str(arg) for arg in args], check=True, **kwargs)


def relocate_bundle():
    frameworks = APP / "Contents/Frameworks"
    count = 0
    pending = list(APP.rglob("*"))
    seen = set()

    def ensure_dependency(dependency):
        if dependency.startswith("@rpath/"):
            relative = dependency[len("@rpath/"):]
            source = next((base / relative for base in (QT / "lib", Path("/opt/homebrew/lib"))
                           if (base / relative).is_file()), None)
        elif dependency.startswith("/opt/homebrew/"):
            source = Path(dependency)
            if ".framework/" in dependency:
                prefix, suffix = dependency.split(".framework/", 1)
                relative = Path(prefix).name + ".framework/" + suffix
            else:
                relative = source.name
        else:
            raise RuntimeError(f"Unexpected dependency location: {dependency}")
        destination = frameworks / relative
        if not destination.is_file():
            if source is None or not source.is_file():
                raise RuntimeError(f"Unresolved dependency: {dependency}")
            if ".framework/" in relative:
                name = relative.split("/", 1)[0]
                origin = next(parent for parent in source.parents if parent.name == name)
                shutil.copytree(origin, frameworks / name, symlinks=True, dirs_exist_ok=True)
                pending.extend((frameworks / name).rglob("*"))
            else:
                shutil.copy2(source, destination)
                pending.append(destination)
        return "@executable_path/../Frameworks/" + relative

    while pending:
        binary = pending.pop()
        if not binary.is_file() or binary.is_symlink():
            continue
        if binary in seen:
            continue
        seen.add(binary)
        with binary.open("rb") as stream:
            magic = stream.read(4)
        if magic not in (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe"):
            continue
        binary.chmod(binary.stat().st_mode | 0o200)
        output = run(["otool", "-L", binary], capture_output=True, text=True).stdout
        identity = run(["otool", "-D", binary], capture_output=True, text=True).stdout.splitlines()[1:]
        for line in output.splitlines()[1:]:
            dependency = line.strip().split(" (", 1)[0]
            if dependency in identity or dependency.startswith(("/usr/lib/", "/System/Library/")):
                continue
            if dependency.startswith(("@rpath/", "/opt/homebrew/")):
                destination = ensure_dependency(dependency)
                run(["install_name_tool", "-change", dependency, destination, binary], capture_output=True)
                count += 1
            elif dependency.startswith("@executable_path/"):
                destination = APP / "Contents/MacOS" / dependency[len("@executable_path/"):]
                if not destination.is_file():
                    raise RuntimeError(f"Missing deployed import: {binary}: {dependency}")
            elif dependency.startswith("@loader_path/"):
                destination = (binary.parent / dependency[len("@loader_path/"):]).resolve()
                if not destination.is_relative_to(APP.resolve()) or not destination.is_file():
                    raise RuntimeError(f"Missing loader-relative import: {binary}: {dependency}")
            else:
                raise RuntimeError(f"Unresolved import: {binary}: {dependency}")
        output = run(["otool", "-l", binary], capture_output=True, text=True).stdout
        rpaths = re.findall(r"cmd LC_RPATH\n\s*cmdsize \d+\n\s*path (.+?) \(offset", output)
        for rpath in rpaths:
            if rpath != "@executable_path/../Frameworks":
                run(["install_name_tool", "-delete_rpath", rpath, binary], capture_output=True)
    print(f"Resolved {count} remaining bundle-relative library imports.")


def main():
    if not (BUILD / "PaintMan.app/Contents/MacOS/PaintMan").is_file():
        raise RuntimeError("Build macos-arm64 before deployment.")
    if APP.exists():
        shutil.rmtree(APP)
    APP.parent.mkdir(parents=True, exist_ok=True)
    run(["ditto", BUILD / "PaintMan.app", APP])
    resources = APP / "Contents/Resources"
    (resources / "qt.conf").write_text("[Paths]\nPlugins=PlugIns\nTranslations=Resources/translations\n")

    # Homebrew Qt is present but not linked into /opt/homebrew. Give a local
    # copy of macdeployqt its own prefix configuration; do not change Qt itself.
    helper = ROOT / ".deps/macos-deploy"
    (helper / "bin").mkdir(parents=True, exist_ok=True)
    lib = helper / "lib"
    if not lib.exists():
        lib.symlink_to(QT / "lib", target_is_directory=True)
    tool = helper / "bin/macdeployqt"
    if tool.exists():
        tool.unlink()
    shutil.copy2(QT / "bin/macdeployqt", tool)
    plugins = helper / "plugins"
    if plugins.exists():
        shutil.rmtree(plugins)
    # Once copied into Contents/PlugIns, Qt's original loader-relative rpath
    # points outside its installation. Add a resolvable path to staging copies
    # before macdeployqt inspects them; installed Qt files remain untouched.
    for group in ("platforms", "imageformats", "iconengines", "styles", "printsupport"):
        origin = QT / "share/qt/plugins" / group
        if origin.exists():
            shutil.copytree(origin, plugins / group)
    for plugin in plugins.rglob("*.dylib"):
        run(["install_name_tool", "-add_rpath", QT / "lib", plugin], capture_output=True)
    (helper / "bin/qt.conf").write_text(
        f"[Paths]\nPrefix={QT}\nLibraries=lib\nPlugins={plugins}\n"
        "Translations=share/qt/translations\nQmlImports=share/qt/qml\n"
    )
    probe = APP / "Contents/MacOS/paintman_canvas_contracts"
    shutil.copy2(BUILD / "paintman_canvas_contracts", probe)
    platform = APP / "Contents/PlugIns/platforms"
    platform.mkdir(parents=True, exist_ok=True)
    offscreen = platform / "libqoffscreen.dylib"
    shutil.copy2(plugins / "platforms/libqoffscreen.dylib", offscreen)
    result = run([tool, APP, f"-executable={probe}", f"-executable={offscreen}",
                  f"-libpath={QT / 'lib'}", "-libpath=/opt/homebrew/lib", "-verbose=1", "-codesign=-"],
                 capture_output=True, text=True)
    report = result.stdout + result.stderr
    for line in report.splitlines():
        if "ERROR:" in line and not any(message in line for message in ("Cannot resolve rpath", "using QList")):
            raise RuntimeError(report)
    # macdeployqt copies some Homebrew dylibs before resolving their original
    # loader-relative imports. Resolve these only to files actually in the bundle.
    relocate_bundle()
    if not (platform / "libqcocoa.dylib").is_file():
        raise RuntimeError("The Cocoa platform plugin was not deployed.")
    translations = resources / "translations"
    translations.mkdir(exist_ok=True)
    shutil.copy2(QT / "share/qt/translations/qtbase_zh_CN.qm", translations)
    run(["codesign", "--force", "--deep", "--sign", "-", APP])

    # Run real canvas/input contracts against the deployed Qt. The loader log
    # verifies that no development Qt or Homebrew dylib supplies a missing file.
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("QT_", "DYLD_"))}
    env["PATH"] = "/usr/bin:/bin"
    env["DYLD_PRINT_LIBRARIES"] = "1"
    result = run([probe, "-platform", "offscreen"], env=env, capture_output=True, text=True)
    print(result.stdout, end="")
    if "/opt/homebrew/" in result.stderr:
        raise RuntimeError("A deployed test loaded a Homebrew library.\n" + result.stderr)
    for required in (APP / "Contents/Frameworks/QtCore.framework",
                     APP / "Contents/PlugIns/platforms/libqoffscreen.dylib"):
        if str(required) not in result.stderr:
            raise RuntimeError("The loader did not confirm a required bundled library: " + str(required))
    print("Confirmed bundled Qt and platform plugin in the dynamic-loader log.")
    probe.unlink()
    run(["codesign", "--force", "--deep", "--sign", "-", APP])
    run(["codesign", "--verify", "--deep", "--strict", APP])
    print("MACOS_DEPLOYED", APP)


if __name__ == "__main__":
    main()
