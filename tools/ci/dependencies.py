"""Fetch verified source releases and build a separate, target-specific SDK."""
import hashlib
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
SOURCES = json.loads(Path(__file__).with_name("sources.json").read_text(encoding="utf-8"))
UI = Path(os.environ.get("STAR_SPIDERUI_SOURCE_DIR") or ROOT / "external/spiderUI").expanduser().resolve()


def run(*args, **kwargs):
    print("+", *map(str, args), flush=True)
    subprocess.run(list(map(str, args)), check=True, **kwargs)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def fetch(name, directory):
    """Use immutable revisions. Only a verified download can enter the source directory."""
    pin = SOURCES[name]
    destination = directory / (name + "-" + pin["sha256"][:12])
    if destination.is_dir():
        return destination
    directory.mkdir(parents=True, exist_ok=True)
    is_zip = pin["url"].endswith(".zip")
    extension = ".zip" if is_zip else ".tar.xz" if pin["url"].endswith(".tar.xz") else ".tar.gz"
    archive = directory / (name + extension)
    with tempfile.TemporaryDirectory(dir=directory) as temporary:
        work = Path(temporary)
        if not archive.exists() or digest(archive) != pin["sha256"]:
            download = work / "download"
            run("curl", "--fail", "--silent", "--show-error", "--location", "--proto", "=https",
                "--retry", "3", "--connect-timeout", "30", "--output", download, pin["url"])
            if digest(download) != pin["sha256"]:
                raise ValueError(f"Source digest mismatch for {name} {pin['version']}")
            download.replace(archive)
        if is_zip:
            with zipfile.ZipFile(archive) as z:
                z.extractall(work)
        else:
            with tarfile.open(archive) as tar:
                tar.extractall(work, filter="data")
        # Finder can create .DS_Store in the extraction directory while a
        # large dependency is being unpacked. Only select the source folder.
        folders = [entry for entry in work.iterdir() if entry.is_dir() and not entry.is_symlink()]
        if len(folders) != 1:
            raise ValueError(f"Invalid source tree for {name}")
        folders[0].rename(destination)
    return destination


def studio_ui(directory, source=UI):
    """Prepare the UI sources without changing a checked-out submodule."""
    def ready(root):
        return all((root / "include/spiderui" / name).is_file() for name in ("design.hpp", "motion.hpp"))

    design = ready(source)
    if design and "title_menu(" in (source / "include/spiderui/window.hpp").read_text(encoding="utf-8"):
        return source
    if not design and source != ROOT / "external/spiderUI":
        raise ValueError("STAR_SPIDERUI_SOURCE_DIR needs a spiderUI 0.9 checkout")
    if not (source / "CMakeLists.txt").is_file():
        raise ValueError("Initialize external/spiderUI or select a spiderUI 0.9 checkout")
    patches = ["spiderui-window.patch"] if design else ["spiderui-design.patch", "spiderui-window.patch"]
    directory = directory.resolve()
    directory.mkdir(exist_ok=True, parents=True)
    target = directory / "spiderUI-design"
    # Keep changed source files newer than their objects without forcing a
    # complete UI rebuild on every reconfigure. This also works in source ZIPs.
    with tempfile.TemporaryDirectory(dir=directory) as temporary:
        tree = Path(temporary) / "ui"
        shutil.copytree(source, tree, ignore=shutil.ignore_patterns(".git", "build", "build-*", ".DS_Store"))
        for name in patches:
            patch = Path(__file__).with_name(name).resolve()
            subprocess.run(["git", "apply", "--no-index", str(patch)], cwd=tree, check=True,
                           env={**os.environ, "GIT_CEILING_DIRECTORIES": str(tree.parent)})
        if not ready(tree):
            raise ValueError("Incomplete spiderUI 0.9 sources")
        for file in tree.rglob("*"):
            if not file.is_file():
                continue
            dest = target / file.relative_to(tree)
            if not dest.is_file() or file.read_bytes() != dest.read_bytes():
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, dest)
    return target


def adapted_sdl(source, directory, adapter):
    """Build input adapters on a private copy of the pinned SDL sources."""
    patch = Path(__file__).with_name(f"sdl-{adapter}.patch").resolve()
    pen = adapter != "wayland"
    target = directory / (("pen-" if pen else "wayland-") + source.name)
    marker = target / (".star-pen.patch" if pen else ".star-wayland.patch")
    events = patch.with_name("sdl-pen-batch.h")
    header = target / "src/events/STAR_pen_batch.h"
    if (marker.is_file() and marker.read_bytes() == patch.read_bytes()
            and (not pen or (header.is_file() and header.read_bytes() == events.read_bytes()))):
        return target
    # A copy also works for source distributions without a .git directory.
    # Stop git from treating the SDK build directory as part of a parent checkout.
    marker.unlink(missing_ok=True)
    shutil.copytree(source, target, dirs_exist_ok=True, copy_function=shutil.copy)
    run("git", "apply", "--no-index", patch, cwd=target,
        env={**os.environ, "GIT_CEILING_DIRECTORIES": str(directory.resolve())})
    if pen:
        shutil.copyfile(events, header)
    shutil.copyfile(patch, marker)
    return target


class SDK:
    def __init__(self, options):
        self.target = options.target
        self.windows = self.target == "desktop" and sys.platform == "win32"
        self.apple = sys.platform == "darwin" and self.target != "android"
        self.mobile = self.target != "desktop"
        self.simulator = self.target.endswith("-simulator")
        self.ios = self.target.startswith(("ios", "ipados"))
        self.android = self.target == "android"
        self.jobs = options.jobs
        self.build = options.directory.resolve()
        self.prefix = self.build / "sdk"
        cache = self.build
        if self.mobile:
            platform = self.target.replace("ipados", "ipad") + "-arm64"
            if home := os.getenv("STAR_SDK_HOME"):
                self.prefix = Path(home).expanduser().resolve() / platform
            if home := os.getenv("STAR_BUILD_CACHE"):
                cache = Path(home).expanduser().resolve() / platform
        self.sources = cache / "sources"
        self.deps = cache / "deps"
        self.shaders = options.shaders.resolve() if options.shaders else None
        self.compiler = []
        if self.ios and not self.apple:
            raise ValueError("An Apple SDK and Xcode are required for iPhone and iPad")
        if self.ios:
            self.compiler += ["-DCMAKE_SYSTEM_NAME=iOS", "-DCMAKE_SYSTEM_PROCESSOR=arm64",
                              "-DCMAKE_OSX_SYSROOT=" + ("iphonesimulator" if self.simulator else "iphoneos"),
                              "-DCMAKE_OSX_DEPLOYMENT_TARGET=17.0", "-DCMAKE_OSX_ARCHITECTURES=arm64"]
        elif self.apple:
            self.compiler += ["-DCMAKE_OSX_DEPLOYMENT_TARGET=14.0", "-DCMAKE_OSX_ARCHITECTURES=arm64"]
        if self.android:
            ndk = os.getenv("ANDROID_NDK_HOME") or os.getenv("ANDROID_NDK_ROOT")
            if not ndk:
                raise ValueError("Set ANDROID_NDK_HOME to an installed NDK (tested with r30)")
            self.ndk = Path(ndk).resolve(strict=True)
            self.compiler += [f"-DCMAKE_TOOLCHAIN_FILE={self.ndk}/build/cmake/android.toolchain.cmake",
                              "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-29",
                              "-DANDROID_STL=c++_static", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"]
        if self.windows:
            if not shutil.which("cl"):
                raise ValueError("Use an x64 Visual Studio developer shell")
            os.environ["PATH"] = str(self.prefix / "bin") + os.pathsep + os.environ["PATH"]
        if not (UI / "LICENSE").exists() or not (ROOT / "external/photospider/LICENSE").exists():
            raise ValueError("Initialize submodules with git submodule update --init --recursive")

    def configure(self, source, build, *flags, generator="Ninja"):
        run("cmake", "-S", source, "-B", build, "-G", generator,
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
            f"-DCMAKE_INSTALL_PREFIX={self.prefix}", f"-DCMAKE_PREFIX_PATH={self.prefix}",
            "-DCMAKE_INSTALL_LIBDIR=lib", *self.compiler, *flags)

    def compile(self, path, *targets, extra=()):
        run("cmake", "--build", path, "--config", "Release", "--parallel", self.jobs,
            "--target", *targets, *extra)

    def install(self, name, source, *flags):
        build = self.deps / name
        self.configure(source, build, *flags)
        self.compile(build, "install")

    def prepare(self):
        self.build.mkdir(parents=True, exist_ok=True)
        ui_source = studio_ui(self.sources)
        # CI keeps dependencies inside its build directory. Local mobile
        # builds can reuse a separate installation and cache for each target.
        names = ["sdl", "zlib", "libpng", "libjpeg-turbo", "json", "webp"]
        if self.android or self.windows:
            names.append("lcms2")
        if self.windows:
            names += ["compiler-rt", "Imath", "openexr"]
        if self.android:
            names += ["sqlite", "libtiff"]
        with ThreadPoolExecutor(max_workers=min(4, self.jobs)) as pool:
            downloads = {name: pool.submit(fetch, name, self.sources) for name in names}
            for name, task in downloads.items():
                setattr(self, name.lower().replace("-", "_"), task.result())
        if self.simulator:
            simulated = self.deps / ("simulated-" + self.sdl.name)
            if not simulated.exists():
                simulated.parent.mkdir(parents=True, exist_ok=True)
                run(sys.executable, ui_source / "tools/prepare_simulator_sdl.py", self.sdl, simulated)
            self.sdl = simulated
        shared_sdl = self.windows or self.android
        wayland = not self.mobile and not self.windows and not self.apple
        if shared_sdl or self.ios:
            self.sdl = adapted_sdl(self.sdl, self.deps, "pencil" if self.ios else "pen")
        elif wayland:
            self.sdl = adapted_sdl(self.sdl, self.deps, "wayland")
        flags = ["-DSDL_TESTS=OFF", "-DSDL_EXAMPLES=OFF", "-DSDL_INSTALL=ON",
                 "-DSDL_SHARED=" + ("ON" if shared_sdl else "OFF"),
                 "-DSDL_STATIC=" + ("OFF" if shared_sdl else "ON")]
        if self.apple:
            flags += ["-DSDL_OPENGL=OFF", "-DSDL_OPENGLES=OFF", "-DSDL_METAL=ON"]
        else:
            flags += ["-DSDL_VULKAN=ON"]
        self.install("sdl-pen" if shared_sdl or self.ios else "sdl-wayland" if wayland else "sdl", self.sdl, *flags)
        self.libs = []
        if self.windows:
            self.libs += [f"-DFETCHCONTENT_SOURCE_DIR_STAR_COMPILER_RT={self.compiler_rt}"]
            self.install("zlib", self.zlib, "-DZLIB_BUILD_EXAMPLES=OFF")
            self.libs += [f"-DZLIB_LIBRARY={self.prefix}/lib/zlibstatic.lib",
                          f"-DZLIB_INCLUDE_DIR={self.prefix}/include"]
        self.install("png", self.libpng, "-DPNG_STATIC=ON", "-DPNG_SHARED=OFF", "-DPNG_TESTS=OFF",
                     "-DPNG_TOOLS=OFF", "-DPNG_EXECUTABLES=OFF", *self.libs)
        # FreeBSD ports (including the system TIFF codec) use libjpeg v8.
        # The static archive must agree with callers built against those headers.
        jpeg8 = self.target == "desktop" and sys.platform.startswith("freebsd")
        self.install("jpeg", self.libjpeg_turbo, "-DENABLE_SHARED=OFF", "-DENABLE_STATIC=ON",
                     "-DWITH_JPEG8=" + ("ON" if jpeg8 else "OFF"),
                     "-DWITH_TURBOJPEG=OFF", "-DWITH_TOOLS=OFF", "-DWITH_TESTS=OFF",
                     "-DWITH_SIMD=" + ("OFF" if self.windows else "ON"))
        png = "libpng16_static.lib" if self.windows else "libpng16.a"
        jpeg = "jpeg-static.lib" if self.windows else "libjpeg.a"
        self.libs += [f"-DPNG_LIBRARY={self.prefix}/lib/{png}", f"-DPNG_PNG_INCLUDE_DIR={self.prefix}/include",
                      f"-DJPEG_LIBRARY={self.prefix}/lib/{jpeg}", f"-DJPEG_INCLUDE_DIR={self.prefix}/include"]
        webp_tools = ("ANIM_UTILS", "CWEBP", "DWEBP", "GIF2WEBP", "IMG2WEBP", "VWEBP",
                      "WEBPINFO", "WEBPMUX", "EXTRAS")
        self.install("webp", self.webp, "-DBUILD_SHARED_LIBS=OFF", "-DWEBP_BUILD_LIBWEBPMUX=ON",
                     *(f"-DWEBP_BUILD_{tool}=OFF" for tool in webp_tools))
        self.libs += [f"-DWebP_DIR={next(self.prefix.rglob('WebPConfig.cmake')).parent}"]
        self.install("json", self.json, "-DJSON_BuildTests=OFF", "-DJSON_Install=ON")
        json_config, = self.prefix.rglob("nlohmann_jsonConfig.cmake")
        self.libs += [f"-Dnlohmann_json_DIR={json_config.parent}"]
        if self.windows:
            # OpenEXR's _MSC_VER branch emits SSE4.1 intrinsics without the
            # target flags required by clang-cl. Build these two libraries with
            # the native VS compiler, keeping the same CRT and C++ ABI as STAR.
            common = ["-DBUILD_SHARED_LIBS=OFF", "-DBUILD_TESTING=OFF",
                      "-DCMAKE_C_COMPILER=cl", "-DCMAKE_CXX_COMPILER=cl"]
            self.install("imath", self.imath, *common)
            self.install("openexr", self.openexr, *common, "-DOPENEXR_BUILD_TOOLS=OFF", "-DOPENEXR_INSTALL_TOOLS=OFF",
                         "-DOPENEXR_BUILD_EXAMPLES=OFF", "-DOPENEXR_BUILD_PYTHON=OFF", "-DOPENEXR_TEST_LIBRARIES=OFF")
        if self.android or self.windows:
            self.install("lcms2", self.lcms2, "-DLCMS2_BUILD_SHARED=OFF", "-DLCMS2_BUILD_STATIC=ON",
                         "-DLCMS2_BUILD_TESTS=OFF", "-DLCMS2_BUILD_TOOLS=OFF", "-DCMAKE_INSTALL_LIBDIR=lib")
            name = "lcms2.lib" if self.windows else "liblcms2.a"
            self.libs += [f"-DSTUDIO_LCMS_INCLUDE={self.prefix}/include",
                          f"-DSTUDIO_LCMS_LIBRARY={self.prefix}/lib/{name}"]
        if self.android:
            self.install("tiff", self.libtiff, "-DBUILD_SHARED_LIBS=OFF", "-Dtiff-install=ON",
                         "-Dtiff-tools=OFF", "-Dtiff-tests=OFF", "-Dtiff-contrib=OFF", "-Dtiff-docs=OFF",
                         "-Dtiff-cxx=OFF", "-Djpeg=ON", "-Djpeg-prefer-standard=ON", "-Dzlib=ON",
                         "-Dlibdeflate=OFF", "-Dlzma=OFF", "-Dzstd=OFF", "-Dwebp=OFF", "-Dlerc=OFF",
                         "-Djbig=OFF", "-DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON",
                         f"-DJPEG_INCLUDE_DIR={self.prefix}/include", f"-DJPEG_LIBRARY={self.prefix}/lib/{jpeg}")
            self.libs += [f"-DSTAR_SQLITE_SOURCE={self.sqlite}", f"-DTIFF_INCLUDE_DIR={self.prefix}/include",
                          f"-DTIFF_LIBRARY_RELEASE={self.prefix}/lib/libtiff.a"]
        self.libs += [f"-DSDL3_DIR={self.prefix}/lib/cmake/SDL3"]
        ui_flags = [self.libs[-1]]
        if self.shaders:
            ui_flags.append(f"-DSPIDERUI_SPIRV_DIR={self.shaders}")
            self.libs += [f"-DSTAR_EXPOSURE_SPIRV={self.shaders}/exposure.comp.spv",
                          f"-DSTAR_WARP_SPIRV={self.shaders}/warp.comp.spv",
                          f"-DSTAR_EFFECTS_SPIRV_DIR={self.shaders}"]
        self.install("spiderUI", ui_source, *ui_flags)
        self.libs += [f"-DspiderUI_DIR={self.prefix}/lib/cmake/spiderUI"]
        self.notices = self.build / "notices"
        self.notices.mkdir(exist_ok=True)
        licenses = {"WebP": self.webp / "COPYING", "WebP-Patents": self.webp / "PATENTS",
                    "SDL3": self.sdl / "LICENSE.txt", "libpng": self.libpng / "LICENSE",
                    "libjpeg-turbo": self.libjpeg_turbo / "LICENSE.md", "README.ijg": self.libjpeg_turbo / "README.ijg",
                    "nlohmann-json": self.json / "LICENSE.MIT", "zlib": self.zlib / "LICENSE"}
        if self.android or self.windows:
            licenses["LittleCMS"] = self.lcms2 / "LICENSE"
        if self.android:
            licenses["libtiff"] = self.libtiff / "LICENSE.md"
        if self.windows:
            licenses.update({"LLVM": self.compiler_rt / "LICENSE.TXT",
                             "Imath": self.imath / "LICENSE.md", "OpenEXR": self.openexr / "LICENSE.md",
                             "OpenJPH": self.openexr / "external/OpenJPH/LICENSE",
                             "libdeflate": self.openexr / "external/deflate/COPYING",
                             "zstd": self.openexr / "external/zstd/LICENSE"})
        for name, source in licenses.items():
            shutil.copyfile(source, self.notices / (name if name == "README.ijg" else name + ".txt"))
        (self.notices / "Credits.txt").write_text(
            "This software is based in part on the work of the Independent JPEG Group.\n"
            "SQLite is in the public domain. See https://sqlite.org/copyright.html\n"
            + ("SDL Metal is adapted for the Apple2 simulator GPU.\n" if self.simulator else "")
            + ("STAR adapts SDL window drag notifications on Wayland.\n" if wayland else "")
            + ("STAR adapts SDL pen input to retain sample history and timestamps.\n" if shared_sdl or self.ios else ""),
            encoding="utf-8")


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4) or sys.argv[1] != "--spiderui-source":
        raise SystemExit("usage: dependencies.py --spiderui-source BUILD_DIRECTORY [SOURCE_DIRECTORY]")
    source = Path(sys.argv[3]).expanduser().resolve() if len(sys.argv) == 4 and sys.argv[3] else UI
    print(studio_ui(Path(sys.argv[2]), source).as_posix())
