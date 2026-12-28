# STAR

STAR is a C++23 workspace for drawing, painting and timing animation. Choose **File > Open sample** to draw on a cel, change an exposure and export a cut. For a single illustration, choose **New Drawing** and select the working format. A Spider drawing keeps editable layers, vectors and filter graphs.

[Download a desktop build](https://github.com/kevin-zf1123/star/releases) · [Changes](CHANGELOG) · [Build status](https://github.com/kevin-zf1123/star/actions/workflows/ci.yml)

[Studio guide](docs/studio.md) · [工作台指南](docs/zh/studio.zh.md) · [Architecture](docs/architecture.md) · [中文架构](docs/zh/architecture.zh.md) · [Extension SDK](sdk/README.md) · [Documentation](docs/README.md) · [文档索引](docs/zh/README.zh.md) · [Verification](docs/verification.md) · [Contributing](CONTRIBUTING.md)

[Interface design](docs/interface.md) · [界面设计](docs/zh/interface.zh.md) · [Workspace design](docs/workspace-design.md) · [工作区设计](docs/zh/workspace-design.zh.md) · [Spider and effects](docs/spider-effects.md) · [单张与滤镜](docs/zh/spider-effects.zh.md) · [Export targets](docs/exports.md) · [导出](docs/zh/exports.zh.md)

## Get the source

```sh
git clone --recurse-submodules https://github.com/kevin-zf1123/star.git
cd star
```

After switching revisions, run `git submodule update --init --recursive`. STAR pins [PhotoSpider](https://github.com/kevin-zf1123/photospider) and [spiderUI](https://github.com/kevin-zf1123/spiderUI). GitHub's automatic source archives omit submodule contents. Use a recursive checkout for a build, or choose `--package --with-sources` to include both checkouts under `sourcecode/external/`.

The core library, command-line programs and their tests build without a GUI SDK. Install CMake 3.25 or newer, Ninja, a C++23-capable Clang toolchain and zlib. The selected PhotoSpider numeric operators require Clang. Use Apple Clang on macOS, Clang and a current C++ standard library on Linux, or clang-cl in an x64 Visual Studio developer shell on Windows.

```sh
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/core --target paintman_inspect paintman_document_history_contracts
ctest --test-dir build/core -R '^paintman_document_history_contracts$' --output-on-failure
```

## Build and run Studio

The workbench uses the spiderUI 0.9.1 window interface. Both the dependency script and direct CMake builds can prepare a private copy of the pinned submodule with the [design](tools/ci/spiderui-design.patch) and [window](tools/ci/spiderui-window.patch) patches. You can also supply a matching installed package or set `STAR_SPIDERUI_SOURCE_DIR` to a local checkout. The [interface guide](docs/interface.md) covers these paths.

The [build script](tools/ci/build.py) downloads the [pinned dependencies](tools/ci/sources.json), checks their SHA-256 digests and builds an SDK per target. Use Python 3.12, CMake, Ninja, curl and glslang. Apple builds also use spirv-cross and librsvg. The [desktop workflow](.github/workflows/ci.yml) lists the development packages for Ubuntu. On Linux set `CC=clang-18` and `CXX=clang++-18` in the environment. On Windows set `CC=clang-cl` and `CXX=clang-cl` in the developer shell.

```sh
python3 -m pip install msgpack==1.2.2
python3 tools/ci/build.py desktop --test
```

The executable is in `build/ci-desktop/app/`. Use `--package` in place of `--test` to run the desktop checks, bundle the runtime and its notices, then extract and test the application and its helpers. For a source-inclusive ZIP use `--package --with-sources` from a clean checkout with the pinned submodules. Find the ZIP in `build/ci-desktop/artifacts/`.

The desktop workflow compiles the shared SPIR-V shaders once. Linux x64, Windows x64 and macOS arm64 jobs cache dependency archives and compiler results. A separate job runs the [FreeBSD build](tools/ci/freebsd.sh) inside a FreeBSD 15.1 amd64 guest with Xvfb. Only a version tag such as `v0.6.0` publishes a GitHub Release, after all four builds pass. Tags with a suffix such as `v0.6.0-rc.1` create prereleases. Each asset follows `STAR-{version}-{platform}.zip`, with a top-level [quick start](tools/ci/README.md), `LICENSE/`, `CHANGELOG`, and application files.

### Use a prebuilt SDK

The Studio preset uses spiderUI 0.9.1 with SDL3 3.4. Use a 64-bit desktop target and install nlohmann_json and Python 3 with the `msgpack` package for the [translation compiler](tools/compile_catalogs.py). Install libpng and libjpeg for PNG and JPEG input. Supply the WebP CMake package with the `WebP::webp` and `WebP::libwebpmux` targets for still and animated output. The [backend configuration](cmake/Backends.cmake) enables these codecs as a pair. The [Studio build](cmake/Studio.cmake) uses the MiniZip sources from zlib for ZIP-based `.star` projects.

```sh
export STUDIO_SDK_PREFIX=/absolute/path/to/installed/sdk
cmake --preset studio
cmake --build --preset studio
build/studio/STAR --demo
```

On macOS, copy the extracted `star` folder into `/Applications` or another location. Keep `STAR.app` and `plugins/` next to one another when moving or updating the installation. Personal settings stay under `~/Library/Application Support/STAR/`. See [plugin installation and backups](docs/reference/preferences.md#manage-desktop-plugins).

On macOS, open `build/studio/STAR.app` for the development launcher. It includes the render worker and the extension host and uses the build machine's runtime libraries. On Windows use a 64-bit developer shell, set `STUDIO_SDK_PREFIX` to the SDK prefix and make the target runtime DLLs available. On Linux select an SDL video driver supported by the current session. The [Studio guide](docs/studio.md) covers files, input, project checks and extensions.

[PhotoSpider](cmake/PhotoSpider.cmake) is a pinned submodule. The build selects the storage code and the image operators used by the canvas. It needs no separate PhotoSpider installation. Use matching [spiderUI headers and binaries](docs/architecture.md) for the window interface, event data and frame callbacks. The mobile build script prepares the matching SDL pen adapter. On Android, package its Java classes and native library together.

The SDK prefix can be a CMake list of installation directories. Studio uses spiderUI for text shaping and SDL3 for score audio. The CPU renderer constructs source artwork. A filter preview can retain its source and intermediate textures on the GPU. Motion playback can combine and reduce rendered tracks there.

| Feature | Build requirements |
| --- | --- |
| GPU exposures, interactive liquify and live layer effects | Provide host `glslangValidator` or `glslang`, or point `STAR_EXPOSURE_SPIRV` and `STAR_WARP_SPIRV` to the two compiled shaders and `STAR_EFFECTS_SPIRV_DIR` to a directory of `fx_*.comp.spv` files. Apple builds also need `spirv-cross`. A CPU renderer handles unavailable kernels. |
| Reference media on Apple platforms | AVFoundation, Image I/O and SQLite from the platform SDK. ColorSync supplies display and proof transforms. |
| Reference media on Windows | Both MSVC and LLVM use Media Foundation and Windows Imaging Component. MSVC links WinSQLite3. Other Windows toolchains use the target SQLite3 package. Installed system codecs determine the supported streams. |
| Unix desktop | SQLite and OpenSSL Crypto. [Portable media](cmake/PortableMedia.cmake) detects OpenH264, FDK-AAC, miniaudio, TIFF, AVIF and libhevc individually. Use the configure output to check the selected libraries. |
| Non-Apple image options | Install OpenEXR 3.1.11 or newer for EXR and Little CMS 2 for ICC proof transforms. |

When packaging a desktop build, keep both helper executables, the three compiled catalogs and all dynamically linked codecs accessible. Build the UI library for the same architecture and platform as its consumer. Keep private input files, device profiles, external media and brush libraries outside version control.

For mobile builds, set `STAR_SDK_HOME` to keep installed libraries outside the checkout and `STAR_BUILD_CACHE` to reuse dependency sources and build files. Each root gets a separate directory per target, such as `ipad-arm64`, `ipad-simulator-arm64` or `android-arm64`. Without these variables the script keeps the SDK and dependencies in the target's build directory. The app, artifacts and Android signing key stay in the build directory in either case.

## Apple builds

On Apple silicon, `ios` builds for both iPhone and iPad. Use `ipados` to target iPad alone. A device build without `--team` is unsigned. For installation, supply a development team configured in Xcode. The signing identity and provisioning profile stay on the Mac. Simulator builds are separate and do not use a team.

```sh
python3 tools/ci/build.py ios-simulator
python3 tools/ci/build.py ipados-simulator
python3 tools/ci/build.py ios --team "$APPLE_TEAM_ID"
python3 tools/ci/build.py ipados --team "$APPLE_TEAM_ID"
```

On a Mac with an arm64 build and static SDL3, PNG and JPEG libraries, [package_studio.py](tools/macos/package_studio.py) assembles a local ad hoc signed app. It requires `rsvg-convert`, `iconutil`, the matching dependency licenses and a new output path. Use `python3 tools/macos/package_studio.py --help` for the inputs. The optional input preset travels inside the signed bundle. Keep personal settings out of a public build.

To build for iPad, select an SDK prefix containing spiderUI 0.9.1, SDL3 and WebP built for the destination. Use an iOS build of the image codecs. Keep device and simulator libraries in different prefixes. The Xcode generator accepts a development team at build time. The optional `RETAS_STUDIO_INPUT_PRESET` and `RETAS_STUDIO_BRUSH_PRESET` cache variables accept a local input JSON and a brush library in MessagePack. The app icon is compiled when `rsvg-convert` is available.

```sh
cmake -S . -B build/ipad -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 -DCMAKE_PREFIX_PATH="$IPAD_SDK_PREFIX" \
  -DRETAS_BUILD_STUDIO=ON -DPAINTMAN_BUILD_TESTS=OFF \
  -DSTAR_PLATFORM_TEXT=ON \
  -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON -Dnlohmann_json_DIR="$JSON_CMAKE_DIR" \
  -DSTUDIO_PYTHON="$(command -v python3)"
```

For a simulator build, use a separate build directory with `iphonesimulator` and its matching prefix. Install the simulator app on a test iPad simulator, then run the [XCTest cases](tests/ipad/RSUITests.swift). These tests create local samples under the simulator's Documents directory. They exercise the actual touch and menu paths. Physical Pencil pressure, double-tap and squeeze need a device.

```sh
xcrun simctl install "$SIMULATOR_ID" "$SIMULATOR_APP"
xcodebuild test -project tests/ipad/RSUITests.xcodeproj -scheme RSUITests \
  -destination "platform=iOS Simulator,id=$SIMULATOR_ID" \
  -derivedDataPath "$PWD/build/pad-ui-test" -parallel-testing-enabled NO
```

## Android test APK

Use a host with Python, CMake, Ninja, glslang, librsvg, a JDK (17 or newer), Android SDK Platform 36, Build Tools 36.0.0 and NDK r30. Set `ANDROID_HOME` and `ANDROID_NDK_HOME` to the installed SDK and NDK directories.

```sh
python3 tools/ci/build.py android
```

The script builds a signed ARM64 test APK under `build/ci-android/artifacts/` for Android 10 or later with Vulkan. Keep `build/ci-android/signing/` private and reuse it for upgrades. Removing the key prevents installation over a previous test signed with it. Documents selected through the Android file picker are imported into local storage. To send a saved `.star` or ZIP to another device, open **On this device**, choose the project, then select **Save a copy in Files**.

Add `--package` to any mobile build command to include the APK or Apple app in a ZIP with component notices and a quick start. Use `--package --with-sources` to include source files. Keep development-signed Apple builds with their intended testers. Only desktop ZIPs are released by the tag workflow.

## Other entry points

- The [command-line programs](docs/command-line.md) use `retas_core`. Build `paintman_inspect` and `paintman_process` to inspect files and run the documented commands. To enable offscreen fonts without the workbench, set `STAR_PLATFORM_TEXT=ON` and provide the spiderUI SDK. Select `--text-font-backend system` on commands that accept a font provider.
- The `macos-arm64`, `windows-msvc-x64` and `studio` presets build the STAR workbench. They read `STUDIO_SDK_PREFIX` at configure time.

## Change and verify a feature

1. Start with the [guide for your task](docs/README.md). Trace the editor action or CLI command to the code that changes the drawing. Test the target layer, tool and file operation together.
2. Keep core declarations in [include/retas](include/retas) and register core implementations in the owning module's `src/<module>/CMakeLists.txt`. [Studio targets](cmake/Studio.cmake) separate project logic, the render worker, the frontend and the SDK.
3. Register behavioral checks by entry point in [Studio](tests/studio.cmake), [core](tests/core.cmake), [rendering](tests/render.cmake) or [CLI](tests/cli.cmake). Build the selected targets before running CTest.

```sh
cmake --build --preset studio-tests
ctest --preset studio
```

[Native fixtures](tests/fixtures/README.md), generated cases, a live input device and the original application establish different kinds of evidence. A match between parallel and serial rebuild rendering establishes internal consistency for the compared input. Original pixel, file and tablet behavior require their own comparisons.

## Contributing and license

Read the contribution guide in [English](CONTRIBUTING.md#english), [中文](CONTRIBUTING.md#中文) or [日本語](CONTRIBUTING.md#日本語). See [Contributors](CONTRIBUTORS.md) for credits.

STAR is distributed under the [BSD 3-Clause License](LICENSE). Copyright (c) 2026, Zhu Feng and all STAR contributors.

Keep the [hover plane picker notice](src/studio/extensions/hover_picker/LICENSE.txt), [spiderUI license](https://github.com/kevin-zf1123/spiderUI/blob/master/LICENSE) and [PhotoSpider license](https://github.com/kevin-zf1123/photospider/blob/ops-specs/LICENSE) with their respective components. Binary distributions also need the applicable notices for the libraries they include.
