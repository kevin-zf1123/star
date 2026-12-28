"""Create a self-contained ZIP tree, then smoke-test the extracted programs."""
import hashlib
import io
import os
from pathlib import Path, PurePosixPath
import plistlib
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import zipfile

from dependencies import ROOT, run


def git(root, *args):
    return subprocess.check_output(["git", "-C", str(root), *args])


def add_sources(archive):
    # Read Git objects, never the workspace, so that local profiles, signing
    # material, build outputs and the checkout token cannot enter a release.
    tree = git(ROOT, "write-tree").decode().strip()
    if os.getenv("GITHUB_ACTIONS") == "true":
        head = git(ROOT, "rev-parse", "HEAD^{tree}").decode().strip()
        if tree != head:
            raise RuntimeError("The source index no longer matches the checkout")
    run("git", "-C", ROOT, "diff", "--quiet", "--")
    for relative in ("", "external/photospider", "external/spiderUI"):
        directory = ROOT / relative
        revision = tree if not relative else git(ROOT, "rev-parse", tree + ":" + relative).decode().strip()
        if relative and git(directory, "rev-parse", "HEAD").decode().strip() != revision:
            raise RuntimeError(f"Submodule revision mismatch in {relative}")
        data = git(directory, "archive", "--format=tar", revision)
        with tarfile.open(fileobj=io.BytesIO(data)) as source:
            for member in source:
                if member.isdir():
                    continue
                path = PurePosixPath(member.name)
                if not member.isfile() or path.is_absolute() or ".." in path.parts or ".git" in path.parts:
                    raise ValueError(f"Unsupported source entry {member.name}")
                name = PurePosixPath("sourcecode", relative, path)
                archive.writestr(str(name), source.extractfile(member).read())


def runtime_dlls():
    # Pick the CRT associated with the active developer shell.
    redist = Path(os.environ["VCToolsRedistDir"]) / "x64/Microsoft.VC143.CRT"
    for name in ("msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "msvcp140_atomic_wait.dll",
                 "vcruntime140.dll", "vcruntime140_1.dll"):
        yield redist / name


def verify_windows_runtime(folder):
    # A runner can already have the redistributable in System32. Check the
    # actual import tables before the smoke test can fall back to that copy.
    present = {p.name.lower() for p in folder.iterdir() if p.is_file()}
    binaries = [*folder.glob("*.exe"), *folder.glob("*.dll"), *(folder / "plugins").rglob("*.dll")]
    for binary in binaries:
        output = subprocess.check_output(["dumpbin", "/nologo", "/dependents", binary],
                                         text=True, errors="replace")
        for line in output.splitlines():
            name = line.strip().lower()
            if name.startswith(("msvcp14", "vcruntime14", "concrt14")) and name.endswith(".dll") and name not in present:
                raise ValueError(f"{binary.name} needs {name} beside STAR.exe")


def stage_timesheet(app, directory, host):
    """Make a removable, disabled manager installation with its original ZIP."""
    root = app / "sdk/advanced-time-sheet/plugin"
    manifest = root / "advanced-time-sheet.retas-plugin.json"
    with tempfile.TemporaryDirectory() as work:
        archive = Path(work) / "advanced-time-sheet.zip"
        run(sys.executable, ROOT / "sdk/python/star_plugin.py", "pack", manifest, archive, "--host", host)
        target = directory / (hashlib.sha256(archive.read_bytes()).hexdigest() + ".star-plugin")
        target.mkdir(parents=True)
        with zipfile.ZipFile(archive) as package:
            for name in package.namelist():
                if Path(name).name != name:
                    raise ValueError("Expected a flat plugin package")
                (target / name).write_bytes(package.read(name))
        shutil.copyfile(archive, target / ".star-original.zip")
    run(host, "--check", "--plugins", directory, stdout=subprocess.DEVNULL)


def stage(sdk, package, mobile_app, *, with_sources=False):
    app = sdk.build / "app"
    notices = package / "LICENSE"
    shutil.copytree(sdk.notices, notices)
    for name, file in (("STAR", "LICENSE"), ("spiderUI", "external/spiderUI/LICENSE"),
                       ("PhotoSpider", "external/photospider/LICENSE"),
                       ("HoverPlanePicker", "src/studio/extensions/hover_picker/LICENSE.txt")):
        shutil.copyfile(ROOT / file, notices / (name + ".txt"))
    shutil.copyfile(ROOT / "CHANGELOG", package / "CHANGELOG")
    guide = (ROOT / "tools/ci/README.md").read_text(encoding="utf-8")
    guide = guide.replace("](../../CHANGELOG)", "](CHANGELOG)").replace("](../../LICENSE)", "](LICENSE/STAR.txt)")
    link = "sourcecode/" if with_sources else "https://github.com/kevin-zf1123/star/blob/master/"
    (package / "README.md").write_text(guide.replace("](../../", "](" + link), encoding="utf-8")
    if sdk.android:
        shutil.copy2(mobile_app, package)
        return Path(mobile_app.name)
    if sdk.ios:
        shutil.copytree(mobile_app, package / "STAR.app", symlinks=True)
        return Path("STAR.app/STAR")
    source = ROOT / "sdk/advanced-time-sheet"
    shutil.copyfile(source / "LICENSE.txt", notices / "AdvancedTimeSheet.txt")
    for name in ("README.md", "README.zh.md"):
        shutil.copyfile(source / name, package / name.replace("README", "AdvancedTimeSheet"))
    if sdk.apple:
        run(sys.executable, ROOT / "tools/macos/package_studio.py", app, package / "star",
            "--sdk", sdk.prefix, "--notices", sdk.notices)
        stage_timesheet(app, package / "star/plugins", app / "star_sdk_host")
        return Path("star/STAR.app/Contents/MacOS/STAR")
    suffix = ".exe" if sdk.windows else ""
    for exe in ("STAR", "retas_render_worker", "retas_extension_host"):
        shutil.copy2(app / (exe + suffix), package)
    (package / "locales").mkdir()
    for lang in ("en", "ja", "zh-Hans"):
        shutil.copyfile(app / "locales" / (lang + ".msgpack"), package / "locales" / (lang + ".msgpack"))
    if sdk.windows:
        stage_timesheet(app, package / "plugins", app / "star_sdk_host.exe")
        run(sys.executable, source / "build_editor.py", package / "advanced-time-sheet")
        shutil.copy2(sdk.prefix / "bin/SDL3.dll", package)
        for dll in runtime_dlls():
            shutil.copy2(dll, package)
        for cmd in ("STAR-CPU.cmd", "STAR-Compatible.cmd", "STAR-Check.cmd"):
            text = (ROOT / "tools/windows" / cmd).read_text(encoding="ascii")
            (package / cmd).write_bytes(text.replace("\n", "\r\n").encode("ascii"))
    else:
        run(sys.executable, ROOT / "sdk/python/star_plugin.py", "pack",
            app / "sdk/advanced-time-sheet/plugin/advanced-time-sheet.retas-plugin.json",
            package / "advanced-time-sheet.zip", "--host", app / "star_sdk_host")
    return Path("STAR" + suffix)


def verify(path, executable, sdk, temporary, *, with_sources=False):
    extracted = temporary / "unpacked"
    with zipfile.ZipFile(path) as bundle:
        if len(set(bundle.namelist())) != len(bundle.namelist()) or bundle.testzip() is not None:
            raise ValueError("Duplicate or damaged ZIP entries")
        required = ["README.md", "LICENSE/STAR.txt", "LICENSE/spiderUI.txt", "LICENSE/PhotoSpider.txt",
                    "LICENSE/HoverPlanePicker.txt", "CHANGELOG", executable.as_posix()]
        if not sdk.mobile:
            required.extend(("LICENSE/AdvancedTimeSheet.txt", "AdvancedTimeSheet.md", "AdvancedTimeSheet.zh.md"))
            if sdk.windows or sdk.apple:
                prefix = "star/plugins/" if sdk.apple else "plugins/"
                originals = [n for n in bundle.namelist() if n.startswith(prefix) and n.endswith("/.star-original.zip")]
                if len(originals) != 1:
                    raise ValueError("Expected one bundled manager package")
                required.append(originals[0])
            else:
                required.append("advanced-time-sheet.zip")
            if sdk.windows:
                required.extend(("advanced-time-sheet/AdvancedTimeSheet.exe",
                                 "advanced-time-sheet/AdvancedTimeSheetRecent64.dll",
                                 "advanced-time-sheet/AdvancedTimeSheet.Aqua.zip", "advanced-time-sheet/LICENSE.txt"))
        if with_sources:
            required.extend(("sourcecode/CMakeLists.txt", "sourcecode/external/spiderUI/src/window.cpp",
                             "sourcecode/external/photospider/LICENSE", "sourcecode/tools/ci/build.py"))
        elif any(n.startswith("sourcecode/") for n in bundle.namelist()):
            raise ValueError("Runtime ZIP includes a source checkout")
        for item in required:
            if not bundle.getinfo(item).file_size:
                raise ValueError(f"Empty package entry {item}")
        for entry in bundle.infolist():
            if entry.filename.startswith("sourcecode/"):
                continue
            file = Path(bundle.extract(entry, extracted))
            if not sdk.windows:
                file.chmod(stat.S_IMODE(entry.external_attr >> 16))
    program = extracted / executable
    if sdk.android:
        with zipfile.ZipFile(program) as apk:
            if apk.testzip() or not apk.getinfo("lib/arm64-v8a/libmain.so").file_size:
                raise ValueError("Invalid Android native payload")
        return
    if sdk.ios:
        info = plistlib.loads((program.parent / "Info.plist").read_bytes())
        if info["CFBundleExecutable"] != program.name or not os.access(program, os.X_OK):
            raise ValueError("Invalid Apple mobile app entry point")
        if (program.parent / "_CodeSignature").exists():
            run("codesign", "--verify", "--strict", program.parent)
        return
    env = os.environ.copy()
    env["PATH"] = os.pathsep.join(
        p for p in env.get("PATH", "").split(os.pathsep) if not Path(p).is_relative_to(sdk.prefix)
    )
    if sdk.apple:
        run("codesign", "--verify", "--deep", "--strict", extracted / "star/STAR.app")
        if not (extracted / "star/plugins").is_dir():
            raise ValueError("Missing plugin directory next to STAR.app")
    if sdk.windows:
        verify_windows_runtime(program.parent)
        # Nothing from the developer shell or the SDK may mask a missing DLL.
        # Windows os.environ is case-insensitive, its plain dict copy is not.
        system32 = Path(os.environ["SystemRoot"]) / "System32"
        env["PATH"] = os.pathsep.join([str(program.parent), str(system32)])
    for worker in ("retas_render_worker", "retas_extension_host"):
        binary = program.with_name(worker + (".exe" if sdk.windows else ""))
        result = subprocess.run([binary], env=env, cwd=temporary, timeout=30)
        if result.returncode != 2:
            raise RuntimeError(f"Packaged {worker} did not reject a missing channel ({result.returncode})")
    catalogs = program.parent.parent / "Resources/locales" if sdk.apple else program.parent / "locales"
    for locale in ("en", "ja", "zh-Hans"):
        if not (catalogs / (locale + ".msgpack")).stat().st_size:
            raise RuntimeError("Missing translation catalog")
    diagnostics = temporary / "startup.txt"
    run(program, "--diagnostics", diagnostics, "--help", cwd=temporary, env=env, timeout=30)
    if "launcher.complete" not in diagnostics.read_text(encoding="utf-8"):
        raise RuntimeError("Application did not complete startup")
    if sys.platform.startswith(("linux", "freebsd")) and os.getenv("STAR_TEST_VULKAN") == "1":
        display = ["xvfb-run", "-a"] if sys.platform.startswith("linux") else []
        run(*display, program, "--fresh-profile", "--check-startup", "--vulkan",
            "--diagnostics", temporary / "vulkan.txt", cwd=temporary, env=env, timeout=120)


def package(sdk, version, mobile_app=None, *, with_sources=False):
    system = "freebsd" if sys.platform.startswith("freebsd") else sys.platform
    platform = sdk.target + "-arm64" if sdk.mobile else {
        "win32": "windows-x64", "darwin": "macos-arm64", "linux": "linux-x64", "freebsd": "freebsd-x64"
    }[system]
    artifacts = sdk.build / "artifacts"
    artifacts.mkdir(exist_ok=True)
    target = artifacts / f"STAR-{version}-{platform}.zip"
    with tempfile.TemporaryDirectory(dir=sdk.build) as directory:
        temp = Path(directory)
        root = temp / "distribution"
        executable = stage(sdk, root, mobile_app, with_sources=with_sources)
        built = temp / target.name
        with zipfile.ZipFile(built, "x", zipfile.ZIP_DEFLATED, compresslevel=6) as bundle:
            for item in sorted(root.rglob("*")):
                if item.name == ".DS_Store" or item.name.startswith("._"):
                    continue
                if item.is_symlink():
                    raise ValueError(f"Unexpected symlink in package {item}")
                if item.is_file() or (item.is_dir() and item == root / "star/plugins"):
                    bundle.write(item, item.relative_to(root).as_posix())
            if with_sources:
                add_sources(bundle)
        verify(built, executable, sdk, temp, with_sources=with_sources)
        built.replace(target)
    print(f"Verified {target}", flush=True)
