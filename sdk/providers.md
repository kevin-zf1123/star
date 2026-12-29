# Implement a STAR provider

[中文](providers.zh.md) · [Build](README.md) · [Editor methods](operations.md) · [Remote tasks](remote.md)

A provider receives `invoke` with `params:{id,kind,input,settings?}`. Modules with [declared preferences](settings.md) receive their current `settings.values` on every call. Jobs and media streams use the snapshot from startup. Return one object and, for binary methods, a byte slice. The C++17 adapter [star_provider.hpp](include/retas/star_provider.hpp) constructs a provider with `const star_host_v2&` and calls its `star::Result invoke(star::Packet)` method. It copies the input, catches exceptions and destroys the object on shutdown. [Sheet inspector](examples/sheet.cpp) shows a complete implementation.

Use a top-level `session` in every client request on this page. To select a provider, put `plugin,id,version` at the top level too. These three fields identify a particular interface. Use `extensions.list` for discovery. A client can call a public provider with the corresponding grant. The editor can invoke private contributions through their declared UI. A version mismatch returns status 7. When a target, input or activation expires, discard the result and read fresh state.

## Inspect and edit timing

Use `timeline.read` and take `timeline,timingRevision,bank,track,frame,frames` from `project.get`. Send `timingRevision` as `revision`. Each window starts at zero-based `first` and includes `count` cells, from 1 to 512. `timeline.get` includes authored marks, labels and resolved drawing IDs. Marks are 0 for hold, 1 for drawing, 2 for inbetween, 4 for reverse and 8 for an explicit blank. A hold can resolve to the same drawing as several earlier cells.

`timeline.media {first,count}` returns the active page's media tracks, sheet audio presence, direction, dialogue and overlapping motion annotations. Track starts and trims are in project frames. `soundStart` falls back to the clip start. Source length and optional duration are seconds. Annotations keep both original endpoints, including reverse arrows. Playback paths stay in the editor.

Call `timeline.preview` with a provider, `timeline,revision,bank,track,first,count,options?`. The provider receives the window, track and timing metadata, plus `options`. A cue provider also gets `media`. The result contains `kind,timeline,revision,preview`. The workbench's timing menu displays the provider's window around the playhead. The user can seek to a row or run a playback sequence. Closing or unloading the provider removes the preview. Only a separate authored edit changes exposures.

| Kind | Required callback result |
| --- | --- |
| `column,track,review,cue` | `{markers:[{frame,last?,label,rgba?}]}` with up to 2048 labels, each up to 256 UTF-8 bytes. Last is inclusive. Color is an unsigned RRGGBBAA word. |
| `playback` | `{frames:[...]}` with 1 to 4096 frame indices inside the window. Repeats are allowed. |
| `interpolation` | `{values:[...]}` with one finite value per cell in ascending frame order. |
| `onion` | `{references:[{frame,opacity}]}` with up to 32 distinct resolved frames. Opacity ranges from 0 to 1. |
| `inbetween` | `{proposals:[{frame,drawing}]}` with distinct target frames and drawing IDs present in the window. |

This Python example uses the demo host, an enabled `studio.sample.sheet` and the `timeline.read` grant. The host and client share the listener settings in the [launch guide](README.md).

```python
from star_sdk import Client

star = Client(41972, "demo.sheet")
ctx = star.context()
page = star.request("timeline.preview", plugin="studio.sample.sheet", id="holds",
                    version=1, bank="derived", track=0, first=0, count=12,
                    timeline=ctx["timeline"], revision=ctx["timingRevision"])
print(page["preview"]["markers"])
```

For an authored change, read `timeline.plan` with `timeline,revision,bank,op,origin`. Each point is `[track,frame]`. For `move` or `copy` include `target` and optionally up to 512 selected points in `cells`. For `resize` include `edge` set to `first` or `last` and the new `frame`. STAR expands holds to whole spans and reports `spans,overwrite`. Use the original input with `timeline.move` and `timeline.write` to publish. The host recomputes the plan. Only send `replace:true` after the destination overlap is acceptable.

Copying and crossing tracks also require `document.read,document.write`. Undo and redo that alter the drawing catalog require these grants too. Use `timeline.newDrawing {timeline,revision,bank,track,frame,number,vector}` with both document and timeline read/write grants for an empty exposure. It creates and focuses a native drawing. Use `project.drawings {offset?,limit?,revision?}` with `document.read` to enumerate the catalog. Carry the catalog revision into every later page. `Client.drawings()` handles pagination.

## Produce an image

A client starts `image.start` with `jobs,filters,document.read`, a provider, the existing `target` and `x,y,width,height`. Optional fields are `surface,parameters,inputs`. The default surface is the active RGBA8 plane. A renderer defaults to `composite`, the visible layers in paper coordinates, including vector ink and excluding the paper background. The host runs the operator in a fresh helper without editor callbacks.

The worker receives `x,y,width,height,format,surface,parameters,sources`. Descriptors in `sources` give `offset,bytes,width,height,surface` into the shared input. All tiles use tightly packed straight RGBA8. A generator gets zero source bytes. A blend requires two equal-size tiles. The workbench chooses the closest preceding different drawing on the same track and skips held repeats and blanks. A client chooses additional input frames using the `document.capture` request shape in `inputs`. These inputs also require `timeline.read`.

Return `{format:"rgba8"}` and exactly four bytes per output pixel. The host also checks optional `width,height,stride,bytes`. The combined input and the result each have a 16 MiB limit. Use smaller regions for larger work.

1. Save the returned `job` and poll `job.poll {job}` until it leaves `running`. A JSON client sends `metadataOnly:true`. Native callers can preview the returned pixels.
2. For `complete`, choose `image.apply {job}` with `document.write` or `job.release {job}`. Apply rechecks every source and uses the captured pixels, rectangle and destination. A successful apply consumes the job. A preview of a composite can only be written to an eligible paint plane.
3. Cancel active work with `job.cancel`. Release cancelled, failed and discarded jobs. Each cut retains up to four jobs. A job expires after 300 seconds without access. Changing the active cut discards the workbench's filter preview.

## Decode an image or stream media

`file.probe` supplies the selected format, codec or container with the first 4096 bytes at most, `operation:"probe"`, total file size and `options`. Return `confidence` in the range 0 to 1. `file.thumbnail` supplies a thumbnail provider with the file bytes, `operation:"thumbnail",maxWidth,maxHeight,options`. The input file is limited to 16 MiB. Select bounds from 1 to 2048 pixels per side. Return `width,height,format` and a tightly packed RGBA8 image within those bounds. A JSON client requests `metadataOnly:true`. Both methods take `path` and require `formats,file.read`. `file.export` supports `surface:"composite"` for a rendered drawing.

For streaming set `stream:true` on a `codec` or `container`. [Streaming media](examples/media.cpp) implements canonical PCM16 WAV and SRV1, a lossless sequence with a four-byte signature followed by little-endian 32-bit width, height, integer frame rate and contiguous RGBA8 frames. The WAV example accepts the basic 44-byte header. Both examples require contiguous timestamps starting at zero.

### Client lifecycle

`stream.open` takes a provider, `mode,path,options?` and an encoder `spec`. It returns `stream,spec`. Each stream has its own helper, file and provider handle. Each subsequent operation takes `stream` and the same owner and session. Use `formats` throughout, plus `file.read` for `decode` or `file.write` for `encode`.

| Media | Spec and time base |
| --- | --- |
| `video` | `{media:"video",format:"rgba8",width,height,rate}`. One frame per packet. Rate in frames per second. |
| `audio` | `{media:"audio",format:"pcm_s16le",channels,rate}`. Interleaved signed 16-bit little-endian samples. Rate in samples per second per channel. |

- `stream.write {stream,pts,samples}` accepts one raw packet. Timestamps are nonnegative integers. A packet must start at or after the end of the preceding packet. For video, send `samples:1`. Instead of bytes, pass `target` with document read permission or `source:{timeline,revision,bank,track,frame}` with both document and timeline read permission. The default is a composite. Set `onBlank:"transparent"` for explicit blanks. Unresolved numbers still fail. On close, STAR rechecks the source timing and drawing generations.
- `stream.read {stream}` returns `state` equal to `more`, `packet` or `end`. A packet includes `pts,samples,bytes`. Use `binary:true` through the native ABI or [binary loopback packets](editing.md#exchange-binary-packets-and-follow-changes). Plain JSON requests reject this option before consuming a packet. `stream.apply {stream,pts,target}` writes the last decoded video frame at the top left of a checked paint plane with document read/write permission.
- `stream.close` finalizes the codec. STAR publishes a nonempty output with exclusive creation after closing the staged file. A file appearing at the destination wins. `stream.cancel` abandons the stream. Close and cancel consume the handle. A codec error during transfer, unload or 300 seconds of inactivity can also invalidate it. Each cut supports four simultaneous streams. Individual packets are subject to the 16 MiB limit.

Enable `studio.sample.media` on the demo host with `--plugin-grants formats,ui`. Grant the client `formats,file.write,document.read,timeline.read` and choose a new absolute destination. The WAV settings page selects 1024, 2048 or 4096 samples per channel for the next decoder. The host and client can have different working directories.

```python
from pathlib import Path
from star_sdk import Client

star = Client(41972, "demo.frames")
encoder = dict(plugin="studio.sample.media", id="frames", version=1)
print(star.export_frames(encoder, str(Path("cut.srv").resolve()), range(12)))
```

### Codec callbacks

The host opens the file and sends `operation:"open"` with `mode,options`. An encoder also receives `spec` and returns `{handle}` with optional header bytes. A decoder receives `size` and up to 4096 probe bytes. It returns `{handle,spec,consumed,want}`. Consumed counts the header bytes. Want specifies the next block length from 1 to 16 MiB. The provider handle is a private identifier.

Each `write` receives the handle, `pts,samples` and raw data. Return an empty object and any encoded bytes. Each `read` receives the handle, up to the requested bytes and `eof`. Consume the entire block. Return `{state:"packet",pts,samples,want}` with a complete raw packet or `{state:"more",want}` without bytes. On an empty block at end of file return `{state:"end"}`. A partial final packet is an error. The `close` callback can append a trailer or use `replaceHeader:true` with exactly the original header size. Release all state on module shutdown even if close was skipped.

## Services, resources and review

Declare exact service versions in `requires`. Enable [Drawing lab](examples/workbench.cpp) before [Drawing review](examples/pipeline.cpp). The latter consumes a required statistics service and runs with an optional archive service absent. `services.call` takes the provider reference and `input`. Required dependencies are checked at activation. A call after dependency unload returns unavailable. Re-entry and cycles return busy.

| Method with `services` | Provider contract |
| --- | --- |
| `resources.list` | Input `operation:"list",query,limit,cursor?,revision?`. Return `items,revision,next`. Up to 128 items per page, each `{key,title,mediaType,bytes}`. Send the same query, revision and returned cursor for the next page. Null ends enumeration. |
| `resources.read` | Input `operation:"read",key,revision`. Return `item,revision` and the exact resource bytes. A JSON caller can request metadata only with `metadataOnly:true`. |
| `checks.run` | Input `context,options`. Return up to 1024 `findings`, each with `code,severity,message`. Severity is `info,warning,error`. Optional `drawing` or `cell:{bank,track,frame}` must be visible under the effective grants. |
| `workflow.plan` | Input `context,options`. Also requires `commands`. Return up to 256 `steps` using the `actions.run` shape. The host validates each command reference and its arguments. The client can review the plan before running it. |

Checks and workflows see only the read grants common to the caller and provider. They cannot run commands while preparing their results. A command executed later through `actions.run` uses the caller's current authority. Earlier successful actions remain published if a later step fails.
