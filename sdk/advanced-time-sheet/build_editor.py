#!/usr/bin/env python3
"""Build the 64-bit Advanced Time Sheet companion from the reviewed source revision."""
import argparse
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
REPOSITORY = "https://github.com/kevin-zf1123/retas-patches.git"
REVISION = "982fe02e2c2b9edb1a9183f3baf5b5088a01f02d"
SHEET = "stylos/advanced-time-sheet"
READER = "stylos/motion-check/worker/rebuild"


def run(*command, cwd=None):
    subprocess.run(command, cwd=cwd, check=True)


def sources(work, repo):
    if not repo:
        repo = work / "source.git"
        run("git", "init", "--quiet", "--bare", repo)
        run("git", "-C", repo, "fetch", "--quiet", "--no-tags", "--depth=1", REPOSITORY, REVISION)
    # Read the pinned tree, including when the developer has a dirty checkout.
    # These PNGs are regular Git blobs despite the upstream LFS attribute.
    # Keep extraction offline when building from an existing object store.
    data = subprocess.check_output(["git", "-C", repo, "-c", "filter.lfs.process=", "-c", "filter.lfs.smudge=",
                                    "-c", "filter.lfs.required=false", "archive", REVISION, "LICENSE", SHEET, READER])
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        for member in archive:
            if member.isdir():
                continue
            path = work / member.name
            if not member.isfile() or not path.resolve().is_relative_to(work):
                raise ValueError("Unexpected source entry")
            path.parent.mkdir(parents=True, exist_ok=True)
            content = archive.extractfile(member).read()
            if path.suffix == ".png" and not content.startswith(b"\x89PNG\r\n\x1a\n"):
                raise ValueError("Missing PNG payload")
            path.write_bytes(content)
    root = work / SHEET
    manifest = json.loads((root / "plugin.json").read_text(encoding="utf-8"))
    if manifest["id"] != "advanced-time-sheet" or manifest["version"] != "1.6.54":
        raise ValueError("Unexpected Advanced Time Sheet sources")
    run("git", "apply", "--no-index", HERE / "editor.patch", cwd=root)
    return root


def native(root, work, output, tools):
    rebuild = work / READER
    reader = work / "AdvancedTimeSheetSxf.exe"
    toolbar = output / "AdvancedTimeSheetRecent64.dll"
    files = [root / "native/SxfRead.cpp", *(rebuild / "src" / name for name in
             ("io/score.cpp", "io/score_objects.cpp", "io/score_csv.cpp", "core/byte_storage.cpp"))]
    overlay = root / "native/RecentToolbarDx.c"
    shutil.copyfile(root / "assets/app-icon/AdvancedTimeSheet.ico", work / "app.ico")
    shutil.copyfile(root / "native/AdvancedTimeSheet.manifest", work / "app.manifest")
    (work / "app.rc").write_text('1 24 "app.manifest"\n1 ICON "app.ico"\n', encoding="ascii")
    if tools:
        def compiler(name):
            return tools / ("x86_64-w64-mingw32-" + name)
        run(compiler("clang++"), "-std=c++23", "-O2", "-static", "-s", "-municode", "-I", rebuild / "include",
            *files, "-o", reader, cwd=work)
        run(compiler("clang"), "-O2", "-shared", "-s", overlay, "-o", toolbar, "-ldxguid", "-luuid", "-luser32",
            "-lgdi32", cwd=work)
        run(compiler("windres"), "-O", "res", "-i", "app.rc", "-o", "app.res", cwd=work)
    else:
        run("clang-cl", "/nologo", "/std:c++latest", "/utf-8", "/O2", "/MT", "/EHsc", "/I", rebuild / "include",
            *files, "/Fe" + str(reader), cwd=work)
        run("clang-cl", "/nologo", "/O2", "/MT", "/LD", overlay, "/Fe" + str(toolbar),
            "/link", "/IMPLIB:toolbar.lib", "dxguid.lib", "uuid.lib", "user32.lib", "gdi32.lib", cwd=work)
        run("rc", "/nologo", "/fo", "app.res", "app.rc", cwd=work)
    return reader


def editor(root, work, output, reader, framework):
    if os.name == "nt":
        framework = framework or Path(os.environ["ProgramFiles(x86)"]) / (
            "Reference Assemblies/Microsoft/Framework/.NETFramework/v4.8")
        sdk = subprocess.check_output(["dotnet", "--list-sdks"], text=True).strip().splitlines()[-1]
        version, base = sdk.rstrip("]").split(" [")
        compiler = ["dotnet", Path(base) / version / "Roslyn/bincore/csc.dll"]
    else:
        framework = framework or Path("/Library/Frameworks/Mono.framework/Versions/Current/lib/mono/4.8-api")
        compiler = ["mcs"]
    refs = ("mscorlib", "System", "System.Core", "System.Web.Extensions", "System.Runtime.Serialization",
            "System.Xml", "System.IO.Compression", "System.Windows.Forms", "System.Drawing", "System.Data")
    license_file = output / "LICENSE.txt"
    notices = (work / "LICENSE", root / "AQUA-LICENSE.txt", root / "assets/lucide/LICENSE")
    license_file.write_text("Advanced Time Sheet by richard\n\n" +
                            "\n".join(p.read_text(encoding="utf-8") for p in notices), encoding="utf-8")
    assets = root / "assets"
    resources = [(reader, "AdvancedTimeSheet.Native.AdvancedTimeSheetSxf.exe"),
                 (license_file, "AdvancedTimeSheet.LICENSE"),
                 (assets / "recent-memo.json", "AdvancedTimeSheet.RecentMemo.json"),
                 (work / "app.ico", "AdvancedTimeSheet.AppIcon.ico"),
                 (assets / "app-icon/AdvancedTimeSheet.png", "AdvancedTimeSheet.AppIcon.png")]
    resources.extend((p, "Lucide." + p.name) for p in sorted((assets / "lucide").glob("*.png")))
    # The editor's built-in preview commands share code with these partial classes.
    parts = [root / "tests" / name for name in ("GlassSmoke.cs", "Revision12Smoke.cs",
                                                "Revision15Smoke.cs", "AquaSmoke.cs")]
    run(*compiler, "/noconfig", "/nostdlib+", "/nologo", "/optimize+", "/codepage:65001", "/platform:x64",
        "/target:winexe", "/win32res:app.res", "/out:" + str(output / "AdvancedTimeSheet.exe"),
        *("/r:" + str(framework / (name + ".dll")) for name in refs),
        *("/resource:" + str(path) + "," + name for path, name in resources),
        *sorted(root.glob("*.cs")), *parts, HERE / "StarSession.cs", cwd=work)
    # Preserve the independent artwork archive with its licenses and editable sources.
    theme = assets / "aqua-cheetah"
    shutil.copy2(theme / "AdvancedTimeSheet.Aqua.zip", output)
    shutil.copy2(theme / "NOTICE.md", output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New folder beside STAR.exe named advanced-time-sheet")
    parser.add_argument("--repository", type=Path, help="Local retas-patches repository containing the pinned commit")
    parser.add_argument("--mingw", type=Path, help="LLVM-MinGW bin directory for cross compilation")
    parser.add_argument("--framework", type=Path, help=".NET Framework 4.8 reference assemblies")
    args = parser.parse_args()
    if os.name != "nt" and not args.mingw:
        parser.error("Cross compilation requires --mingw")
    target = args.output.resolve()
    if target.exists():
        parser.error("Use a new output folder")
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as directory:
        work = Path(directory).resolve()
        root = sources(work, args.repository)
        output = work / "companion"
        output.mkdir()
        reader = native(root, work, output, args.mingw.resolve() if args.mingw else None)
        editor(root, work, output, reader, args.framework.resolve() if args.framework else None)
        output.rename(target)


if __name__ == "__main__":
    main()
