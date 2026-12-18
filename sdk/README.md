# RETAS Studio extension SDK

[中文](README.zh.md) · [ABI header](include/retas/plugin.h) · [C example](examples/guides.c) · [Manifest template](examples/pen-guide.json.in)

A desktop extension is a native shared library and a UTF-8 manifest in a directory chosen by the user. The host reads manifests during discovery. Enabling a module starts a dedicated extension process and inserts its controls. A separate, explicit trust choice loads it in the editor for the current activation. The ABI uses C types so extensions can be built without the editor sources, the window library or Qt.

## Build the sample outside the editor

Run these commands in the SDK directory with CMake 3.25 or newer, Ninja and a C11 compiler targeting the same platform and architecture as the editor.

```sh
cmake -S . -B build/sdk -G Ninja -DCMAKE_INSTALL_PREFIX="$PWD/build/prefix"
cmake --build build/sdk --target install
cmake -S examples -B build/example -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/prefix"
cmake --build build/example
```

In the editor choose **扩展 > 选择目录**, select `build/example/plugins`, review the capabilities and choose **独立启用** for **Pen guide**. The example can switch drawings and commit a horizontal or vertical line to an editable DGA. Each line is an ordinary pen transaction. **全部控件** lists controls that do not fit in the visible panels. The command-line equivalent is `RetasStudio --plugins /path/to/plugins --enable-plugin studio.sample.guides`.

For a C++ project use `find_package(RetasSDK 1 CONFIG REQUIRED)`, link your module privately to `RetasSDK::Plugin` and define `RETAS_PLUGIN_IMPLEMENTATION` while compiling its entry point. Include `<retas/plugin.h>` before the definition. Export exactly this function with C linkage.

```cpp
extern "C" RETAS_EXPORT int32_t RETAS_CALL
retas_plugin_load(const retas_host_v1* host, retas_plugin_v1* result);
```

## Discovery and activation

The host scans direct children ending in `.retas-plugin.json`. The example generates the actual library name for the target OS. A manifest for a DLL can look like this.

```json
{
  "abi": 1,
  "id": "studio.sample.guides",
  "title": "Pen guide",
  "library": "pen-guide.dll",
  "capabilities": ["ui", "commands", "draw"]
}
```

IDs are nonempty, unique within the chosen directory and use ASCII letters, digits, dots, underscores or hyphens. The library must be a regular file beside the manifest. The loader rejects path components, absolute paths and symbolic links. A successful rescan shuts down loaded modules and replaces the catalog. A malformed manifest rejects the scan and leaves the active catalog intact.

| Capability | Entry points | Lifetime |
| --- | --- | --- |
| `ui` | `add_control` | During load, register buttons, sliders and dropdowns in the tool panel or inspector. |
| `commands` | `command` | During activation, request next, previous, undo, redo or a supported tool change. |
| `draw` | `get_context`, `pen` | During activation, query the current target and send one pressure-bearing DGA stroke. |

The user grants the declared capabilities when enabling a module. The default path starts one `retas_extension_host` per extension. The editor passes a checked library path and capabilities, and the child rechecks the catalog before loading code. The host copies control descriptions and serializes commands, context values and pen samples over a local channel. It checks permissions, drawing generation and plane identities again on the editing thread. When a call detects a broken channel the editor removes that module and its controls. It never automatically retries the interrupted edit.

**进程内…** asks for explicit trust for the current activation. The corresponding startup option is `--trusted-plugin id`. A missing helper never triggers an automatic switch to this mode. An in-process failure can bring down the editor. Process separation protects against a module exiting unexpectedly, but the two processes run as the same OS user. It provides no filesystem or network sandbox. Install code only from sources you trust.

## Ownership and failure handling

1. Check `host->abi`, `host->size` and `result->size` before reading or filling the tables. Populate `result` with its size, ABI, an opaque state pointer, an activation callback and an optional shutdown callback. Release partial state yourself on initialization failure.
2. Use nonzero control IDs unique within the module. The host copies labels, tips and menu strings during registration. A slider needs finite ordered endpoints and an in-range initial value. A dropdown sends zero-based integer indices. Callback arguments are borrowed for that call. Keep the host table only through shutdown.
3. ABI callbacks are synchronous on the owning thread of the selected process. The editor runs the corresponding application actions on its window thread and waits for activation to finish. Return a `retas_status` value at every boundary. Catch C++ exceptions inside the module. A blocked handler stalls input and presentation. The manager rejects nested management operations.
4. Before a pen call, initialize `retas_context_v1::size` and obtain the current context. Pass it back unchanged. The host checks the drawing ID, generation, layer and plane identities. A switch, undo or edit can invalidate an old context. On `RETAS_STALE`, discard that gesture and query the current target for the next action. Blank exposures and read-only images have no writable target.
5. Sample coordinates are document pixels. Pressure is finite in `[0, 1]`. Width follows the Stylos pixel setting, rounded to an integer from 1 through 100. Color is an unsigned 64-bit value with 16 bits each of red, green, blue and alpha, from least to most significant. `0xffff00000000ffff` is opaque red.
6. Before returning from shutdown, stop work owned by the module and remove every external callback that could enter its code. The host releases its controls and unloads the library. Calls back into editing APIs outside an active callback are denied.

The SDK does not transfer ownership of application documents, window objects, GPU handles or allocator-managed C++ objects across the ABI. The [host implementation](../src/studio/plugins/manager.cpp) and [behavior tests](../tests/studio/plugins.cpp) show the validation and rollback paths.
