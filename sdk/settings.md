# Declare settings and distribute a STAR plugin

[中文](settings.zh.md) · [SDK guide](README.md) · [Settings schema](settings.schema.json) · [Drawing lab manifest](examples/workbench.json.in) · [C++ implementation](examples/workbench.cpp)

Add `settings` to an ABI 2 manifest and request `ui`. STAR renders the pages in **Settings > Plugins**, validates edits, saves each plugin's values under its ID and passes them in `params.settings`. A provider can use this interface without linking spiderUI or registering a window.

## Declare a page

Use this object as the value of `settings`. The editor chooses a toggle for `adjust`. Turning it off disables the slider but preserves its value. The two labels for `width` map to integer values that remain integers on the wire.

```json
{
  "version": 1,
  "title": {"en": "Ink", "zh-Hans": "墨线", "ja": "ペン"},
  "panels": [{
    "id": "pressure",
    "title": {"en": "Pressure", "zh-Hans": "压感", "ja": "筆圧"},
    "sections": [{
      "title": "Response",
      "items": [
        {"key": "adjust", "title": "Adjust pressure", "type": "boolean", "default": true},
        {
          "key": "weight", "title": "Strength", "type": "integer",
          "default": 50, "min": 0, "max": 100, "step": 5,
          "ux": {"control": "slider", "unit": "%", "enabledWhen": {"key": "adjust", "equals": true}}
        },
        {
          "key": "width", "title": "Width", "type": "integer", "default": 2,
          "choices": [{"title": "Fine", "value": 1}, {"title": "Wide", "value": 2}],
          "ux": {"control": "segments", "help": "Applies to new strokes."}
        }
      ]
    }]
  }]
}
```

Use stable ASCII IDs of 1–128 letters, digits, dots, underscores or hyphens for the plugin, panels and keys. The plugin owns one key space across all its pages. The positive integer `settings.version` identifies the layout of stored values. It is independent of both the package release and contribution versions.

A title or help string can be plain text or a nonempty object with `en`, `zh-Hans` and/or `ja`. The editor tries the active language, English and then an available translation. Each title allows 256 UTF-8 bytes, a panel `description` or `ux.help` 512, `ux.placeholder` 160 and `ux.unit` 24.

| Type and default control | Other controls | Constraints |
| --- | --- | --- |
| `boolean`, `toggle` | `select` or `segments` with choices | Use JSON booleans. |
| `integer` or `number`, `number` | `slider`, `select`, `segments` | Bounds are inclusive within ±10⁹. A slider needs `min` and `max`. Steps start at `min` or zero and must divide a slider's range. Integer bounds and steps are integers. |
| `string`, `text` | `color`, `file`, `folder`, `select`, `segments` | Default maximum is 4096 UTF-8 bytes. Set `maxLength` to a smaller positive limit and `required:true` for nonempty text. Colors use `#RRGGBB`. A path picker requires `file.read` or `file.write`. |

Each item requires `key`, `title`, `type` and a valid `default`. An array of `choices` selects a dropdown unless `ux.control` selects segments. Use unique, typed `value` entries. A dropdown holds up to 128 choices and segments up to six. A unit belongs to a numeric field without choices. Placeholders are hints for text, numeric entry and path fields.

Both `ux.visibleWhen` and `ux.enabledWhen` compare one boolean or choice key to a valid `equals` value. A referenced key may live on another page. Cycles, unknown references and incompatible controls reject the declaration. An item that becomes hidden or disabled keeps its last valid value.

The host accepts up to 16 panels, 32 sections per panel, 128 items per section and 256 items in total. Each list is nonempty. The encoded `{version,values}` record must fit in 65,536 bytes. Use the [schema](settings.schema.json) for structural editing and `star_sdk_host --check` for byte limits, types, key references, grants and value checks.

## Link a button and receive changes

Add these two entries to `contributes` to jump to the page and receive notifications. The button uses `ui`. The event also requires `events`. Both entries are optional. The button targets one of this plugin's panel IDs and an additive slot. Omit `command`, `args` and `replace` from that button.

```json
[
  {"kind":"button","id":"openInk","title":"Ink preferences","slot":"star.panel.tools","settingsPanel":"pressure"},
  {"kind":"event","id":"inkChanged","title":"Ink settings","topic":"settings.changed"}
]
```

Ordinary invocations also carry the plugin's resolved settings. A notification after changing the slider to 75 has this shape.

```json
{
  "method": "invoke",
  "params": {
    "id": "inkChanged",
    "kind": "event",
    "input": {"topic": "settings.changed"},
    "settings": {"version": 1, "values": {"adjust": true, "weight": 75, "width": 2}}
  }
}
```

Read the values when handling `invoke`. A module without a declaration receives the usual `id,kind,input`. The host resolves missing or invalid keys from defaults and starts with all defaults on a schema version mismatch. Keep the version for compatible additions. Change it when old values would acquire a different meaning.

The editor keeps drafts when the user switches pages. **Cancel** discards them. Saving or applying only for this session publishes the validated snapshot after the edit succeeds. A `settings.changed` callback runs only for the affected active module when its resolved snapshot changes. It has no editor grants. Use it to refresh local state. A running background job or stream keeps its opening snapshot. The [WAV decoder](examples/media.cpp) uses the new packet size on the next open.

`system.describe` reports `settings.schema`, `editor`, `bytes` and `controls` under `settings`. The batch host accepts `--settings /absolute/path/to/settings.json` to read `pluginSettings` from a STAR profile. Use explicit `--enable-plugin` and `--plugin-grants` for activation. Settings are ordinary local JSON and can travel in backups. Keep credentials outside them.

## Describe a package and its dependencies

Merge these members into a manifest for a macOS arm64 build. Use [Drawing review](examples/pipeline.json.in) and [Drawing lab](examples/workbench.json.in) as a working pair.

```json
{
  "version": "2.3.1",
  "authors": ["Art tools team"],
  "tags": ["Drawing", "Review"],
  "description": "Review drawings and send approved work to an archive.",
  "installHint": "Choose an archive folder before binding a drawing.",
  "platforms": ["macos-arm64"],
  "requires": [
    {"plugin": "studio.sample.workbench", "id": "stats", "version": 1,
     "ranges": [{"minimum": "1.0", "maximum": "2.0"}]},
    {"plugin": "studio.example.archive", "optional": true,
     "ranges": [{"minimum": "3.1", "maximum": "3.5", "includeMaximum": true}, {"minimum": "4"}]}
  ],
  "conflicts": ["studio.example.legacy-review"]
}
```

- The release defaults to 1. Use a positive integer or one to three dot-separated unsigned decimal components. The manager compares numbers and pads missing components with zero. A contribution's own `version` stays a positive integer.
- `author` names one author. `authors` and `tags` are string arrays. Each label is a complete UTF-8 string, including any spaces and punctuation. The manager combines tags and authors within each include or exclude group. It stores personal tags under `pluginManager.tags` in the local profile and carries them in plugin backups. They do not change the manifest or its fingerprint. `platforms` restricts the package to listed build targets, for example `macos-arm64`, `windows-x64`, `linux-x64` or `freebsd-x64`. Omit it for a compatible native binary whose platform the loader can infer.
- A requirement always names a `plugin`. To require a published service, supply its `id` and exact interface `version` together. A `ranges` entry has a minimum, maximum or both. The lower bound is inclusive and the upper bound exclusive by default. Set `includeMinimum` and `includeMaximum` to override them. Matching any range suffices.
- Enabling a consumer stages compatible required providers first. Disabling or removing a provider disables its required dependents. Optional dependencies leave the consumer runnable. Calls to an optional service outside a declared range return `STAR_UNSUPPORTED`. Conflicting IDs, competing replacements and required cycles block simultaneous activation.

## Package and install

Run these commands from the SDK directory after [building the examples](README.md). Choose a new output path.

```sh
star_sdk_host --check --plugins build/client/providers
python3 python/star_plugin.py pack build/client/providers/workbench.retas-plugin.json build/lab.zip
```

Distribute one UTF-8 `*.retas-plugin.json` and its native library as sibling files in a ZIP. Use a plain library filename. For a collection, put each original ZIP in an enclosing ZIP. A collection of individual manifest/library pairs is repacked per plugin. The manager reads regular unencrypted stored or deflated entries. Paths must be relative and unique without case distinctions. Keep ancillary documentation in the archive and arrange runtime dependencies independently. The loader maps a private copy of the verified library.

Open **Plugin Manager > Install from ZIP** or drop the ZIP on the manager. Select the row and click **Enable** as needed. Inspect dependencies and choose **Apply changes > Apply**. New packages start disabled unless explicitly enabled. Review the grants for each new activation. STAR saves the approved code identity, manifest, grants and execution mode in the local profile as a fingerprint and mode-specific grant record. Changing the code, manifest, permissions or trust mode requires renewed approval. A full backup carries a requested state and mode. Only local approval authorizes execution.

Each import accepts up to 256 files and 256 packages. A ZIP has up to 1024 entries. Keep one plugin ZIP and its native library within 128 MiB each, a manifest within 1 MiB and the total selected file size and unpacked plugin payloads within 256 MiB each. A shared read budget also counts nested and repeated decompression. Split larger distributions into smaller groups.
