# STAR

解压整个 ZIP，再从下面的入口启动。第一次试画可以打开内置示例。请保留程序旁的辅助进程和语言资源。打开已有工程前，建议先用副本试画，已命名的工程可自动写回原文件。

Extract the complete ZIP before launching STAR. Start with **Project > Open sample**. Keep the helpers and translations beside the application. Use a copy for your first test because autosave can write back to named projects.

| 平台 / Platform | 启动 / Launch |
| --- | --- |
| macOS arm64 | Open `star/STAR.app`. Requires macOS 14 or newer and Metal. This build is ad hoc signed. |
| Windows x64 | Run `STAR.exe` with a working Vulkan driver. `STAR-Check.cmd` checks startup and writes a local diagnostic report. |
| Linux x64 | Run `./STAR` in an X11 or Wayland session with Vulkan. The package targets Ubuntu 24.04. Use `ldd ./STAR` to identify missing system libraries. |
| FreeBSD amd64 | Run `./STAR` in a graphical session with a Vulkan driver and fonts. Use `ldd ./STAR` to check shared libraries. The [guest setup](../../tools/ci/freebsd.sh) lists the build packages for FreeBSD 15.1. |
| Android arm64 | Install the test APK on an Android 10 or newer device with Vulkan. Open a project to edit a local copy. Under **On this device**, select the saved project and choose **Save a copy in Files** to export it. |
| iOS and iPadOS | Simulator bundles run in the matching Apple silicon simulator. Device builds require a valid signature and provisioning profile for that device. |

在 macOS 上将整个 `star` 文件夹复制到 `/Applications` 或其他位置。移动时将 `STAR.app` 和同级的 `plugins/` 一起移动。升级应用时保留原有 `plugins/`。个人偏好保存在 `~/Library/Application Support/STAR/`。

On macOS copy the whole `star` folder to `/Applications` or another location. Move `STAR.app` with its sibling `plugins/` folder. Keep the existing plugins when updating the app. Personal preferences live in `~/Library/Application Support/STAR/`.

桌面版附带 richard 的高级摄影表插件。在「环境设置 > 插件」中启用并确认权限。Windows 请保留 `STAR.exe` 旁的 `advanced-time-sheet/` 目录，编辑器需要 .NET Framework 4.8。Linux 和 FreeBSD 请用插件管理器安装 `advanced-time-sheet.zip`。

Desktop builds include the Advanced Time Sheet plugin by richard. Enable it in **Settings > Plugins** and review its permissions. On Windows keep `advanced-time-sheet/` beside `STAR.exe`. The editor requires .NET Framework 4.8. On Linux and FreeBSD install `advanced-time-sheet.zip` through Plugin Manager.

操作步骤见[中文指南](../../docs/zh/studio.zh.md)。常规分发包包含程序、资源和许可文件。需要源码时，请使用递归检出，或在干净的仓库中用 `--package --with-sources` 生成含两个子模块的分发包。

See the [English guide](../../docs/studio.md) and [build instructions](../../README.md). Runtime ZIPs contain the programs, resources and notices. To include both submodules under `sourcecode/external/`, use `--package --with-sources` from a clean checkout.

See [CHANGELOG](../../CHANGELOG) for changes and [LICENSE/](../../LICENSE) for STAR and component notices. This software is based in part on the work of the Independent JPEG Group.
