#!/usr/bin/env python3
"""Bundle the Windows x64 client, its workers and locale catalogs in a new ZIP."""
import argparse
from pathlib import Path
import struct
import zipfile


def x64(file):
    data = file.read_bytes()
    if data[:2] != b"MZ":
        raise ValueError(f"{file.name} is not an executable image")
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[pe:pe+6] != b"PE\0\0\x64\x86":
        raise ValueError(f"{file.name} is not an x64 image")
    return data


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("build", type=Path)
    cli.add_argument("destination", type=Path)
    cli.add_argument("--notices", type=Path, required=True, help="Third-party license directory")
    cli.add_argument("--brushes", type=Path, help="Optional redistributable brush library")
    cli.add_argument("--portable-sdl", type=Path, help="SDL build with MoltenVK portability support")
    opts = cli.parse_args()
    root = opts.build
    settings = (root / "CMakeCache.txt").read_text(encoding="utf-8").splitlines()

    def setting(name):
        return next(line.split("=", 1)[1] for line in settings if line.startswith(name + ":"))

    files = {exe: x64(root / exe) for exe in ("STAR.exe", "retas_render_worker.exe", "retas_extension_host.exe")}
    files["SDL3.dll"] = x64(opts.portable_sdl or root / "SDL3.dll")
    for lang in ("zh-Hans", "en", "ja"):
        entry = "locales/" + lang + ".msgpack"
        files[entry] = (root / entry).read_bytes()
    if opts.brushes:
        files["brushes.msgpack"] = opts.brushes.read_bytes()
    for item in opts.notices.iterdir():
        if item.is_file() and not item.is_symlink() and (item.suffix == ".txt" or item.name == "README.ijg"):
            files["Licenses/" + item.name] = item.read_bytes()
    source = Path(__file__).resolve().parents[2]
    files["Licenses/STAR.txt"] = (source / "LICENSE").read_bytes()
    files["Licenses/spiderUI.txt"] = (source / "external/spiderUI/LICENSE").read_bytes()
    files["Licenses/HoverPlanePicker.txt"] = (source / "src/studio/extensions/hover_picker/LICENSE.txt").read_bytes()
    files["Licenses/PhotoSpider.txt"] = (root / "PhotoSpider.txt").read_bytes()
    if not all("Licenses/" + n in files for n in ("SDL3.txt", "LLVM.txt", "zlib.txt", "README.ijg")):
        cli.error("Missing required third-party notices")
    for name in ("STAR-CPU.cmd", "STAR-Compatible.cmd", "STAR-Check.cmd"):
        files[name] = Path(__file__).with_name(name).read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii")
    version = setting("RETAS_STUDIO_MARKETING_VERSION")
    build = setting("RETAS_STUDIO_BUILD_NUMBER")
    guide = [
        f"STAR · {version} ({build}) · Windows x64",
        "先解压整个文件夹，再运行 STAR.exe。请保留同目录的两个辅助程序、SDL3.dll 和 locales 文件夹。",
        "如打开任意工程都会退出，双击 STAR-Check.cmd。它会分别切换玻璃、预取、配置、曝光合成和兼容模式来运行示例。",
        "每轮会自动结束，完成后记事本打开本机报告。日志不会自动上传。",
        "STAR-CPU.cmd 只关闭 GPU 曝光合成，界面仍用 Vulkan，个人配置仍然有效。",
        "STAR-Compatible.cmd 暂时停用个人配置、后台预取、GPU 曝光合成和磁盘缓存。此时请手动保存，不提供会话恢复。",
        "钢笔跟手性检查可用同一支笔画四笔，两笔关闭手抖修正，两笔使用平常的修正等级。",
        "在环境设置 → 画笔 → 采样详情中导出 CSV。文件只含计数、耗时和显示参数，不会自动上传。",
        "Run STAR.exe from the extracted directory. Keep the workers, SDL3.dll and locales together.",
        "To compare pen delay, draw twice with stabilization off and twice at the usual level.",
        "Use Preferences > Brushes > Input details > Export CSV. This local file contains no paths or artwork.",
        "This software is based in part on the work of the Independent JPEG Group.",
        "SQLite is in the public domain. See https://sqlite.org/copyright.html",
        "See Licenses for additional notices including the LLVM runtime and graphics libraries.",
    ]
    if opts.portable_sdl:
        guide += ["The supplied SDL3 build is modified to allow the Apple MoltenVK portability driver in CrossOver.",
                  "Device feature, presentation and queue checks are retained."]
    files["Credits.txt"] = ("\r\n".join(guide) + "\r\n").encode("utf-8-sig")
    if opts.destination.suffix.lower() != ".zip":
        cli.error("Choose a new ZIP destination")
    with zipfile.ZipFile(opts.destination, "x", zipfile.ZIP_DEFLATED, compresslevel=6) as out:
        for n, data in files.items():
            out.writestr("STAR/" + n, data)
    with zipfile.ZipFile(opts.destination) as out:
        for n, data in files.items():
            if out.read("STAR/" + n) != data:
                raise ValueError(f"Output mismatch for {n}")
    print(opts.destination, version, build, len(files), "files")


if __name__ == "__main__":
    main()
