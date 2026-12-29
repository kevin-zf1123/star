# STAR desktop SDK

[中文](README.zh.md) · [Editing a cut](editing.md) · [Methods and payloads](operations.md) · [Providers](providers.md) · [Settings and packages](settings.md) · [Remote tasks](remote.md) · [C ABI](include/retas/star.h) · [C++ wrapper](include/retas/star.hpp) · [Python client](python/star_sdk.py)

Install a ZIP in **Plugin Manager** or select a directory containing a native library and its UTF-8 manifest. On macOS the default `plugins/` directory is beside the running app bundle. Personal preferences stay in the user's STAR profile. STAR also accepts local calls from a separate application when the user starts a listener. Both paths operate on the same focused cut. The headless program `star_sdk_host` opens one cut for automation.

The [Advanced Time Sheet integration](advanced-time-sheet/README.md) shows a production panel, typed settings and a Windows editor that connects to an open cut. Windows uses the distributed `plugins` folder when no explicit or personal plugin directory takes precedence.

## Build the examples

From the source SDK directory, use CMake 3.25 or later, Ninja and a C11 compiler for the editor's platform and architecture. The ABI 2 examples also use C++17 and the CMake package for nlohmann_json 3.11 or later. Without that package the examples build only the C pen guide. The public C and C++ headers have no JSON dependency.

```sh
cmake -S . -B build/sdk -G Ninja -DCMAKE_INSTALL_PREFIX="$PWD/build/prefix"
cmake --build build/sdk --target install
cmake -S build/prefix/share/star-sdk/examples -B build/client -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/prefix"
cmake --build build/client
```

If dependencies are installed elsewhere, add their prefixes to `CMAKE_PREFIX_PATH` separated by semicolons. Use `find_package(RetasSDK 1.1 CONFIG REQUIRED)`, link `RetasSDK::Plugin` privately and define `RETAS_PLUGIN_IMPLEMENTATION` for the module. The standalone install provides headers, CMake targets, examples and the Python client. The two host executables come from a desktop STAR build. Put its `bin` directory on PATH for the commands below.

| Directory in the client build | Module | What to try |
| --- | --- | --- |
| `plugins` | [Pen guide](examples/guides.c) | Change drawings and commit a pressure-bearing DGA line with the ABI 1 controls. |
| `providers` | [Drawing lab](examples/workbench.cpp) | Inspect a drawing, change opacity, route the pressure processor to a pen, preview a negative or round-trip the sample RGBA file. |
| `providers` | [Sheet inspector](examples/sheet.cpp) | Navigate exposures, review holds and blanks or preview a playback list. |
| `providers` | [Streaming media](examples/media.cpp) | Read and write PCM16 WAV or a lossless RGBA sequence. |
| `providers` | [Drawing review](examples/pipeline.cpp) | Enable Drawing lab first. Browse ink colors, locate blank exposures and validate suggested commands. |
| `providers` | [Remote drawing tasks](examples/remote.cpp) | Bind an asset to a personal branch and queue checkpoint files for a separate transfer service. |

Check a directory without loading code. In **Plugin Manager**, choose **Plugin folder** to select a directory of loose modules. Select a row, click **Enable** and choose **Apply changes > Apply**. Approve the requested grants. The editor starts the module in a separate process by default and remembers the approval for unchanged code, grants, manifest, execution mode and folder selection. Open the extension panel to select a contributed panel. Registered commands are available through the menu, shortcut editor and automatic actions.

```sh
star_sdk_host --plugins build/client/providers --check
STAR --demo --plugins build/client/providers
```

For explicit startup activation pass `--enable-plugin studio.sample.workbench` and `--plugin-grants ui,commands,document.read,document.write,production.read,events,tools,filters,formats,services,jobs,storage`. A saved enablement flag alone cannot grant an ABI 2 module more authority. `--trusted-plugin` requests in-process loading for the current activation. Either mode runs native code under the same OS account. A separate process isolates a crash but provides no file or network sandbox. Install code only from trusted sources.

Open **Settings > Plugins** or double-click an enabled plugin with preferences in **Plugin Manager**. The [declaration guide](settings.md) describes pages, typed choices, conditional controls, installation, dependencies and consent. See [Drawing lab](examples/workbench.json.in), [Streaming media](examples/media.json.in) and [Remote drawing tasks](examples/remote.json.in) for working declarations. Use `star_sdk_host --settings /absolute/path/to/settings.json` to test saved values in a batch invocation.

### Start a C module

The [project tool](python/star_plugin.py) generates a small ABI 2 module with one public command. Run these commands from the SDK directory after installing. The destination source directory and ZIP must be new. Packaging checks the catalog with `star_sdk_host` and stores only the selected library and manifest. Ship additional dependencies and licenses separately.

```sh
python3 python/star_plugin.py new build/my-plugin studio.example.inspect
cmake -S build/my-plugin -B build/my-plugin-build -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/prefix"
cmake --build build/my-plugin-build
python3 python/star_plugin.py pack build/my-plugin-build/plugins/studio.example.inspect.retas-plugin.json build/inspect.zip
```

## Call STAR from another application

This example uses an in-memory cut with 15 drawings and a repeated exposure. Start the Python client in another process with the same environment variable. This shell example starts a private local child, queries it and closes it. It writes no project file.

```sh
export STAR_SDK_TOKEN="$(python3 -c 'import secrets; print(secrets.token_hex(32))')"
star_sdk_host --demo --sdk-port 41972 --sdk-grants production.read,commands,events &
host=$!
python3 - <<'PY'
import sys, time
sys.path.insert(0, "build/prefix/share/star-sdk/python")
from star_sdk import Client
client = Client(41972, "sheet")
for attempt in range(100):
    try:
        print(client.context())
        break
    except ConnectionRefusedError:
        if attempt == 99:
            raise
        time.sleep(0.05)
PY
kill "$host"
wait "$host"
unset STAR_SDK_TOKEN
```

For a running editor, start `STAR` with the same `--sdk-port` and `--sdk-grants` options and open the desired project. The listener binds only 127.0.0.1. Every holder of the token has the configured authority. Client names separate receipts and echoes. Use a fresh secret of 32 to 4096 bytes, supplied through the environment. STAR removes it from the environment before starting helpers. Omit the port to keep the listener off.

For a one-shot check, pipe one request per line. This host fills in the session when omitted. A binary response reports its byte count on standard output. Read the bytes through the native ABI or the local listener with `Client.packet`.

```sh
printf '%s\n' '{"method":"timeline.get","params":{"bank":"derived","track":0,"first":0,"count":6}}' |
  star_sdk_host --demo --sdk-grants timeline.read
```

Use `--project path` instead of `--demo` to open an existing cut. Production writes affect the attached ATS. Drawing edits remain in memory until explicitly exported. The CLI supports repeated `--enable-plugin` options and a shared `--plugin-grants` allowlist. Each enabled module receives only its declared grants.

## ABI 2 ownership

The optional [C++17 provider adapter](include/retas/star_provider.hpp) implements packet copying, shutdown and exception handling for a class with an invocation method. See [provider contracts](providers.md) for the data passed to each kind.

Include `<retas/star.h>` for a C module or `<retas/star.hpp>` for C++. Export the entry with C linkage. A module checks the ABI and both table sizes, sets the result size, ABI, state pointer, invoke and optional shutdown callbacks, and returns `RETAS_OK` on success. See [the example manifest](examples/workbench.json.in) for stable contribution IDs.

```cpp
#include <retas/star.hpp>

extern "C" RETAS_EXPORT int32_t RETAS_CALL
star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* result);
```

The module owns its state and releases partial initialization on failure. The host lends the function table through shutdown. Packet pointers are valid only for the current call. Reply synchronously exactly once on success and at most once on failure. Catch exceptions before returning across C. The wrapper copies the response into a `star::Result`. Call the host only from an invocation on the owner thread. Finish module-owned work and detach callbacks before shutdown returns.

Interactive calls share the editor's latency budget. The helper allows 400 ms for synchronous tool, widget, overlay and cursor calls. Loading and other synchronous invocations have a ten-second deadline. At shutdown STAR allows a brief graceful exit and then terminates a stuck helper. In-process callbacks can block or crash the editor. Use `job.start` for detached computation. Never retry an interrupted edit before reconciling the target.

## ABI 1

[The original header](include/retas/plugin.h) and [manifest](examples/pen-guide.json.in) use `retas_plugin_load`. The catalog scans loose `*.retas-plugin.json` files and managed `*.star-plugin` directories. Each ID is unique. Libraries are regular files beside their manifests. The loader rejects path components and symlinks. A failed scan retains the active catalog. A successful scan unloads it. Missing helpers never trigger in-process fallback.

- With `ui`, register buttons, sliders and dropdowns during load. Use unique nonzero IDs. The host copies labels, tips and menu strings. Slider limits are finite and increasing. Dropdown indices start at zero.
- With `commands`, request previous, next, undo, redo, pen, eraser or bucket from an activation.
- With `draw`, initialize the context size, query the current drawing and pass the unchanged context back with a stroke. Use document pixels, pressure in [0,1] and a width of 1 to 100 pixels. Pack 16-bit red, green, blue and alpha in ascending order from the low bits. A stale context requires a fresh gesture. Blank exposures and reference-only drawings have no writable target.

The SDK passes neither editor-owned C++ objects nor pointers to widgets or GPU resources. Mobile builds omit desktop native modules and the external listener.
