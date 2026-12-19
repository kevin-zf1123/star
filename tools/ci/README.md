# STAR

解压整个 ZIP，再从下面的入口启动。第一次试画可以打开内置示例。请保留程序旁的辅助进程和语言资源。打开已有工程前，建议先用副本试画，已命名的工程可自动写回原文件。

Extract the complete ZIP before launching STAR. Start with **Project > Open sample**. Keep the helpers and translations beside the application. Use a copy for your first test because autosave can write back to named projects.

| 平台 / Platform | 启动 / Launch |
| --- | --- |
| macOS arm64 | Open `STAR.app`. Requires macOS 14 or newer and Metal. This build is ad hoc signed. |
| Windows x64 | Run `STAR.exe` with a working Vulkan driver. `STAR-Check.cmd` checks startup and writes a local diagnostic report. |
| Linux x64 | Run `./STAR` in an X11 or Wayland session with Vulkan. The package targets Ubuntu 24.04. Use `ldd ./STAR` to identify missing system libraries. |
| FreeBSD amd64 | Run `./STAR` in a graphical session with a Vulkan driver and fonts. Use `ldd ./STAR` to check shared libraries. The [guest setup](../../tools/ci/freebsd.sh) lists the build packages for FreeBSD 15.1. |
| Android arm64 | Install the test APK on an Android 10 or newer device with Vulkan. Open a project to edit a local copy. Under **On this device**, select the saved project and choose **Save a copy in Files** to export it. |
| iOS and iPadOS | Simulator bundles run in the matching Apple silicon simulator. Device builds require a valid signature and provisioning profile for that device. |

阅读[中文指南](../../docs/zh/studio.zh.md)或 [English guide](../../docs/studio.md)。编译步骤见 [Build instructions](../../README.md)。`sourcecode/external/` 已包含与程序对应的两个子模块。

The [build instructions](../../README.md) apply from inside `sourcecode/`. The two submodules are already populated. Use `python3 tools/ci/build.py desktop --test` to build and test from this copy. Creating a new release ZIP requires a Git checkout.

See [CHANGELOG](../../CHANGELOG) for changes and [LICENSE/](../../LICENSE) for STAR and component notices. This software is based in part on the work of the Independent JPEG Group.
