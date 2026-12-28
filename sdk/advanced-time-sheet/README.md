# Advanced Time Sheet for STAR

The plugin by **richard** links the current cut to an ATS file. Use it to check production progress and find unfinished drawings on the native STAR timeline. The Windows package also includes the standalone Advanced Time Sheet editor.

## Start with an existing cut

1. In **Settings > Plugins**, find **高级摄影表 · Advanced Time Sheet** by author or the `ATS` tag. Enable it, review the permissions and apply the changes. The plugin starts disabled.
2. Open the cut in STAR. If the cut has no linked sheet, open the plugin's **Sheet connection** settings, turn on **Choose an ATS file** and select the matching `.ats.json`. Apply the settings.
3. In the plugin panel, click **Link and refresh**. STAR checks the layer order, duration and frame rate. A linked project retains its identity. Use STAR's production controls to deliberately switch to a different project.
4. **Progress** reports the completed count and the current drawing's owner and status when available. **Next unfinished** uses the drawing type and wrap settings. It skips the current task, ambiguous matches and repeated exposures.

The macOS distribution places the managed plugin beside `STAR.app`. On Windows, extract the complete folder. STAR checks a chosen or existing personal plugin directory before the distributed `plugins` directory. If another directory is active, import the original ZIP from the distributed `plugins/<package ID>.star-plugin/` folder in Plugin Manager. On Linux and FreeBSD, install `advanced-time-sheet.zip` in Plugin Manager. Personal settings and authorizations stay in the local STAR profile.

## Work in both applications on Windows

Open an identified, saved ATS alongside its SXF outside a packaged cut. Use **Open editor** in the plugin panel or the production panel. The plugin starts `advanced-time-sheet/AdvancedTimeSheet.exe` beside `STAR.exe` and connects to the same cut. The editor requires .NET Framework 4.8. Keep the helper DLL, theme and notices together. You can also run the editor independently and select STAR as its drawing application.

The editor checks its session, project and file before refreshing the link. It follows the matched drawing and exchanges light table registrations with STAR. Use the same SXF and unique drawing assets on both sides for drawing navigation. Assignment and completion changes travel through the saved ATS. Let the editor finish saving before switching applications. If the file changes underneath a save, reload the current sheet and check the affected fields before retrying. Refresh an externally edited file manually on other desktops.

Disabling the plugin closes its connection. Save any open editor work separately. The connection also expires after 15 minutes of inactivity. Close the disconnected editor and use **Open editor** to reconnect. Removing the plugin removes the STAR integration. The independent Windows application and the user's ATS files remain available.

## Build from source

Build the desktop targets `star_advanced_time_sheet` and `star_sdk_host`. The generated manifest and library are in `sdk/advanced-time-sheet/plugin` under a single-configuration build directory. Use the SDK's `star_plugin.py pack` tool to create a manager ZIP. The native module uses the ABI 2 declarations and receives its preferences through `params.settings`.

For Windows packaging, run this command in a 64-bit developer shell with Git, Python, clang-cl, the Windows SDK, the .NET SDK and the .NET Framework 4.8 targeting pack. Use a fresh output directory beside the staged STAR executable.

```sh
python sdk/advanced-time-sheet/build_editor.py dist/advanced-time-sheet
```

The script reads the pinned source tree from [retas-patches](https://github.com/kevin-zf1123/retas-patches), applies the session adapter in a temporary directory and compiles the editor, native SXF reader and 64-bit toolbar. Pass `--repository` to use a local Git object store. Cross builds use `--mingw` with the LLVM-MinGW bin directory and Mono's `mcs`. Use `--framework` to specify the 4.8 reference assembly directory. The editor carries the contributors' license and the Aqua and Lucide notices. The optional artwork archive includes its own license and editable sources.
