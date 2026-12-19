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
UI = ROOT / "external/spiderUI"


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
        self.sources = self.build / "sources"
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
        build = self.build / "deps" / name
        self.configure(source, build, *flags)
        self.compile(build, "install")

    def prepare(self):
        self.build.mkdir(parents=True, exist_ok=True)
        # Only archives are shared between CI runs. Validate each digest before
        # extracting, and keep configured SDK paths local to this checkout.
        names = ["sdl", "zlib", "libpng", "libjpeg-turbo", "json"]
        if self.windows:
            names += ["compiler-rt", "Imath", "openexr"]
        if self.android:
            names.append("sqlite")
        with ThreadPoolExecutor(max_workers=min(4, self.jobs)) as pool:
            downloads = {name: pool.submit(fetch, name, self.sources) for name in names}
            for name, task in downloads.items():
                setattr(self, name.lower().replace("-", "_"), task.result())
        if self.simulator:
            simulated = self.build / "deps" / ("simulated-" + self.sdl.name)
            if not simulated.exists():
                simulated.parent.mkdir(parents=True, exist_ok=True)
                run(sys.executable, UI / "tools/prepare_simulator_sdl.py", self.sdl, simulated)
            self.sdl = simulated
        shared_sdl = self.windows or self.android
        flags = ["-DSDL_TESTS=OFF", "-DSDL_EXAMPLES=OFF", "-DSDL_INSTALL=ON",
                 "-DSDL_SHARED=" + ("ON" if shared_sdl else "OFF"),
                 "-DSDL_STATIC=" + ("OFF" if shared_sdl else "ON")]
        if self.apple:
            flags += ["-DSDL_OPENGL=OFF", "-DSDL_OPENGLES=OFF", "-DSDL_METAL=ON"]
        else:
            flags += ["-DSDL_VULKAN=ON"]
        self.install("sdl", self.sdl, *flags)
        self.libs = []
        if self.windows:
            self.libs += [f"-DFETCHCONTENT_SOURCE_DIR_STAR_COMPILER_RT={self.compiler_rt}"]
            self.install("zlib", self.zlib, "-DZLIB_BUILD_EXAMPLES=OFF")
            self.libs += [f"-DZLIB_LIBRARY={self.prefix}/lib/zlibstatic.lib",
                          f"-DZLIB_INCLUDE_DIR={self.prefix}/include"]
        self.install("png", self.libpng, "-DPNG_STATIC=ON", "-DPNG_SHARED=OFF", "-DPNG_TESTS=OFF",
                     "-DPNG_TOOLS=OFF", "-DPNG_EXECUTABLES=OFF", *self.libs)
        self.install("jpeg", self.libjpeg_turbo, "-DENABLE_SHARED=OFF", "-DENABLE_STATIC=ON",
                     "-DWITH_TURBOJPEG=OFF", "-DWITH_TOOLS=OFF", "-DWITH_TESTS=OFF",
                     "-DWITH_SIMD=" + ("OFF" if self.windows else "ON"))
        png = "libpng16_static.lib" if self.windows else "libpng16.a"
        jpeg = "jpeg-static.lib" if self.windows else "libjpeg.a"
        self.libs += [f"-DPNG_LIBRARY={self.prefix}/lib/{png}", f"-DPNG_PNG_INCLUDE_DIR={self.prefix}/include",
                      f"-DJPEG_LIBRARY={self.prefix}/lib/{jpeg}", f"-DJPEG_INCLUDE_DIR={self.prefix}/include"]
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
        if self.android:
            self.libs += [f"-DSTAR_SQLITE_SOURCE={self.sqlite}"]
        self.libs += [f"-DSDL3_DIR={self.prefix}/lib/cmake/SDL3"]
        ui_flags = [self.libs[-1]]
        if self.shaders:
            ui_flags.append(f"-DSPIDERUI_SPIRV_DIR={self.shaders}")
            self.libs += [f"-DSTAR_EXPOSURE_SPIRV={self.shaders}/exposure.comp.spv",
                          f"-DSTAR_WARP_SPIRV={self.shaders}/warp.comp.spv"]
        self.install("spiderUI", UI, *ui_flags)
        self.libs += [f"-DspiderUI_DIR={self.prefix}/lib/cmake/spiderUI"]
        self.notices = self.build / "notices"
        self.notices.mkdir(exist_ok=True)
        licenses = {"SDL3": self.sdl / "LICENSE.txt", "libpng": self.libpng / "LICENSE",
                    "libjpeg-turbo": self.libjpeg_turbo / "LICENSE.md", "README.ijg": self.libjpeg_turbo / "README.ijg",
                    "nlohmann-json": self.json / "LICENSE.MIT", "zlib": self.zlib / "LICENSE"}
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
            + ("SDL Metal is adapted for the Apple2 simulator GPU.\n" if self.simulator else ""),
            encoding="utf-8")
