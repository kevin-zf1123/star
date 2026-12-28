#!/usr/bin/env python3
"""Build STAR and its SDK for a desktop, an Apple mobile target or Android."""
import argparse
import os
from pathlib import Path
import plistlib
import re
import sys

from dependencies import ROOT, SDK, run

TESTS = (
    "paintman_document_history_contracts", "paintman_native_storage_contracts", "paintman_layer_plane_contracts",
    "retas_studio_appearance", "retas_studio_window", "retas_studio_package", "retas_studio_session",
    "retas_studio_effects", "retas_studio_spider", "retas_studio_output",
    "retas_studio_clip", "retas_studio_decoder", "retas_studio_gesture",
    "retas_studio_processing", "retas_studio_timeline_move", "retas_studio_versions", "retas_studio_ink",
    "retas_studio_workbench", "retas_studio_configuration", "retas_studio_score_audio",
    "star_sdk_timesheet", "star_sdk_manager",
)


def version():
    if os.getenv("GITHUB_REF_TYPE") == "tag":
        tag = os.environ["GITHUB_REF_NAME"]
        value = re.fullmatch(r"v([0-9]+\.[0-9]+\.[0-9]+)(?:-([0-9A-Za-z][0-9A-Za-z.-]*))?", tag)
        if not value:
            raise ValueError("Use a release tag such as v0.5.48 or v0.5.49-rc.1")
        return value[1], tag[1:]
    project = (ROOT / "cmake/Studio.cmake").read_text(encoding="utf-8")
    default = re.search(r'set\(RETAS_STUDIO_MARKETING_VERSION "([0-9.]+)"', project)[1]
    return default, default


def build(options):
    sdk = SDK(options)
    marketing, release = version()
    sdk.prepare()
    app = sdk.build / "app"
    arguments = [
        "-DRETAS_BUILD_STUDIO=ON", "-DSTAR_PLATFORM_TEXT=ON",
        "-DPAINTMAN_BUILD_TESTS=" + ("ON" if options.test else "OFF"),
        f"-DFETCHCONTENT_SOURCE_DIR_STAR_ZIP_SOURCES={sdk.zlib}", f"-DSTUDIO_PYTHON={sys.executable}",
        f"-DRETAS_STUDIO_MARKETING_VERSION={marketing}", *sdk.libs,
    ]
    generator = "Ninja"
    if sdk.windows or sdk.apple or sdk.android:
        arguments.append("-DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON")
    if sdk.ios:
        family = "2" if options.target.startswith("ipados") else "1,2"
        arguments += [f"-DSTAR_APPLE_FAMILY={family}", f"-DRETAS_STUDIO_NOTICES={sdk.notices}"]
        if options.team:
            generator = "Xcode"
            arguments += [f"-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM={options.team}",
                          "-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE=Automatic"]
    sdk.configure(ROOT, app, *arguments, generator=generator)
    # Report independent translation unit failures in one hosted run.
    extra = ("--", "-k", "0") if options.test and generator == "Ninja" else ()
    sdk.compile(app, "retas_studio_app", *(TESTS if options.test else ()), extra=extra)
    if options.test:
        display = []
        if sys.platform == "linux" and os.getenv("STAR_TEST_VULKAN") == "1":
            display = ["xvfb-run", "-a", "-s", "-screen 0 1920x1080x24"]
        run(*display, "ctest", "--test-dir", app, "-C", "Release", "--output-on-failure", "--no-tests=error",
            "--parallel", min(options.jobs, 3), "--timeout", "420", "-R", "^(" + "|".join(TESTS) + ")$")
    mobile_app = None
    if sdk.ios:
        bundle = app / ("Release-iphoneos" if options.team else "") / "STAR.app"
        info = plistlib.loads((bundle / "Info.plist").read_bytes())
        if info["UIDeviceFamily"] != [int(x) for x in family.split(",")]:
            raise RuntimeError("Incorrect phone/tablet device family")
        for resource in ("STAR", "Licenses/STAR.txt", "Licenses/spiderUI.txt", "Licenses/PhotoSpider.txt",
                         "locales/en.msgpack", "locales/ja.msgpack", "locales/zh-Hans.msgpack"):
            if not (bundle / resource).is_file():
                raise RuntimeError(f"Missing app resource {resource}")
        if sdk.simulator:
            run("codesign", "--force", "--sign", "-", "--timestamp=none", bundle)
        if sdk.simulator or options.team:
            run("codesign", "--verify", "--strict", bundle)
        mobile_app = bundle
        print(bundle)
    elif sdk.android:
        from apk import assemble
        mobile_app = assemble(sdk, marketing)
    if options.package:
        from package import package
        package(sdk, release, mobile_app, with_sources=options.with_sources)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=["desktop", "ios", "ipados", "ios-simulator", "ipados-simulator", "android"])
    parser.add_argument("--directory", type=Path, help="Dedicated build directory for this target")
    hosted = os.environ.get("GITHUB_ACTIONS") == "true"
    parser.add_argument("--jobs", type=int, default=min(6, os.cpu_count() or 3) if hosted else 3)
    parser.add_argument("--test", action="store_true", help="Run the desktop behavior tests")
    parser.add_argument("--package", action="store_true", help="Check and create a runtime ZIP with component notices")
    parser.add_argument("--with-sources", action="store_true", help="Also include the indexed source and pinned submodules")
    parser.add_argument("--shaders", type=Path, help="Directory of precompiled SPIR-V files")
    parser.add_argument("--team", help="Sign an iOS or iPadOS device build with an installed Xcode development team")
    options = parser.parse_args()
    if options.jobs < 1 or (options.target != "desktop" and options.test):
        parser.error("Use positive parallelism. --test applies to desktop builds only.")
    if options.team and options.target not in ("ios", "ipados"):
        parser.error("--team requires an iOS or iPadOS device build")
    if options.with_sources and not options.package:
        parser.error("--with-sources requires --package")
    if options.package and options.target == "desktop":
        options.test = True
    if options.directory is None:
        suffix = "-signed" if options.team else ""
        options.directory = ROOT / "build" / ("ci-" + options.target + suffix)
    build(options)


if __name__ == "__main__":
    main()
