# Export artwork, animation and timing

[中文](zh/exports.zh.md) · [Studio guide](studio.md) · [Drawing format and effects](spider-effects.md)

## Choose a destination

Use **File → Export**. In compact mode, tap with four fingers or press **Tab** to reveal the menu. On a wide screen the **Export** button opens the same format list, including when a single drawing has no timeline. Use **Project → Export project** to go straight to track selection and packaging.

A still uses the active drawing, a timed export reads a captured frame range, and a recording plays completed drawing steps. Saving an editable document and rendering a deliverable have different ownership rules. Export leaves the working path, exposures, history and original layer pixels intact.

| Target | Input and result |
| --- | --- |
| JPEG, PNG, TIFF, TGA | Open the still dialog with that encoder selected. The TGA shortcut starts with binary line processing enabled. |
| Single image | Also offers BMP, WebP, SGI and PIC. Choose this route for a still WebP. |
| PSD, CLIP, DGA | Render affected stacks into raster layers in an independent file. CLIP also accepts a cut. |
| GIF, animated WebP, APNG | Use the selected timing and image settings. These containers carry no audio in STAR. |
| Video | Queue a drawing recording, Xsheet animation or selected playback composition. |
| Image sequence | Use the finish controls for per-drawing processing, names, folder or ZIP. |
| OpenToonz scene | Write a scene and relative PNG levels into a new directory. |
| Timeline | Send timing as CSV, XDTS, ATS or SXF. |
| Export project | Hand off selected tracks and their drawing files together. |

The [menu builder](../src/studio/app/export_menu.cpp) checks the active drawing, Xsheet, recording and current interaction. A blank exposure cannot supply a still. Finish transient edits before capturing a source. A recorder can provide a movie with no active Xsheet. A recording and a playback range give different sequences even when they come from the same cut.

## Still processing

The [dialog](../src/studio/app/image_dialog.cpp) owns an immutable source, editable settings and a preview generation. The worker prepares a render, then scales the preview for display. Once settings change, the dialog ignores older results. Preview the image to check framing, transparency and line treatment. The preview shows the rendering before lossy compression. A final write uses the selected options at output size.

1. Select the canvas, current selection, nonempty content, active layer, base frame, drawing frame or action frame. A selection uses its actual coverage within its bounding box. Frame regions need corresponding paper settings. The active-layer choice isolates that layer from its folder and clipping base.
2. Choose whether to include drafts, text, frame artwork and shadow indications. For binary TGA, adjust vector and raster levels separately and enable line joining if needed. This processing runs before the output color mode. Monochrome thresholding acts on the resulting image.
3. Set crop margins in source pixels, ordered left, top, right and bottom. Cropping precedes resampling. Empty output is an error. A percent scale uses the cropped dimensions. An explicit width or height determines the other dimension proportionally when omitted. Two explicit dimensions control both axes. DPI records physical resolution independently of pixel count.
4. Pick nearest for hard pixel boundaries, linear for a small sampling footprint, bicubic for general scaling, area for downsampling or Lanczos 3 or Mitchell to change the trade-off between sharp edges and ringing. The [resampler](../src/studio/media/resample.cpp) takes alpha into account.
5. Keep the working profile or convert to sRGB, Display P3, Adobe RGB, Rec. 709 or Rec. 2020. Conversion uses the working color and excludes the monitor proof. A required transform that cannot be prepared aborts the job. Profile embedding is separate and applies to PNG, TIFF, JPEG and WebP. Choose RGB, gray or thresholded output. JPEG, PIC and exports with alpha disabled composite onto white.
6. Choose the output name and directory. The encoder validates the suffix. Use a new path for independent output. Invalid dimensions, unresolved content and unavailable formats are reported before a completed file is published.

The [source API](../src/studio/app/image_export.hpp) separates capture, rendering and encoding so the UI can release its project selection before the worker finishes. Call `still::Source::capture(project)` on the editing thread. Hand the result to a worker by value or as immutable shared storage. The following C++23 function uses the STAR source include paths.

```cpp
#include "studio/app/image_export.hpp"

retas::Bytes scaled_png(const retas::studio::still::Source& snapshot,
                        std::stop_token stop) {
    namespace out = retas::studio::still;
    out::Options options;
    options.format = out::Format::Png;
    options.area = out::Region::Content;
    options.width = 1024;
    options.sampler = retas::studio::media::ScaleFilter::Lanczos;
    options.compression = 4;
    const auto frame = out::process(snapshot, options, stop);
    return out::encode(frame, options, stop);
}
```

The [processor](../src/studio/app/image_export.cpp) bounds source and destination samples at 128 × 1024² each and output axes at 65,535. The [encoders](../src/studio/app/image_codecs.cpp) restrict profiles to 16 MiB and check the RGBA length. PNG filters and compresses independent horizontal stripes, joins byte-aligned DEFLATE streams and combines their checksums. TIFF prepares independent strips. JPEG uses a quality setting and splits large ICC data into numbered segments. WebP supports quality and lossless modes. TGA packs scanlines in parallel and publishes them from bottom to top. The still encoder uses the rendered RGBA surface directly. A sequence can read tiled drawing rows through the same packet writer. Both paths keep each run within its scanline and limit a packet to 128 pixels. BMP, SGI and PIC share the native raster conversion. Compression can run in parallel with other work, so reserve memory for the source, result, scratch buffers and encoded bytes.

### Color profiles in the file

Apple builds use ColorSync. Builds with Little CMS construct RGB profiles from D65 primaries. Display P3 uses the sRGB transfer curve, Adobe RGB uses a 563/256 decoding exponent, and the Rec. 709 and Rec. 2020 choices represent SDR display light with gamma 2.4. See [CSS Color 4](https://www.w3.org/TR/css-color-4/#predefined), [ICC BT.709](https://registry.color.org/rgb-registry/bt709) and [ICC BT.2020](https://registry.color.org/rgb-registry/bt2020). A build without a color engine offers the source profile and sRGB only. Converting a tagged source requires a supported transform.

Selecting sRGB with embedding enabled requests an actual sRGB profile from the color engine. Disabling embedding keeps the transformed pixels. JPEG stores density in the JFIF segment and inserts ICC data at a marker boundary. All parts of a multipart profile use the same count and one-based sequence numbers. For acceptance, decode the image and compare the reconstructed profile with the requested bytes.

## Working files and delivery copies

A working `.spider` binds graphs to the storage tree. Ordinary CEL and DGA saves attach editable stacks alongside native data. Supported CLIP saves use a STAR extension for overrides and preserve native records. Supported layered Photoshop saves carry STAR effects in an image resource. External applications that ignore these attachments can show just the native image. Keep a working file if the recipient will need the graph again.

[Delivery baking](../src/studio/media/bake.cpp) visits a snapshot in composition order. A filtered leaf becomes a raster layer. A filtered folder becomes one raster of its children with the folder's visibility and placement. An adjustment depends on the composite below it, so that span of siblings becomes one raster. Independent supported siblings retain their own representation. A target can require additional flattening for masks, clipping or blend behavior it cannot represent. The delivered pixels include each applied effect once. The renderer does not leave a second live stack on the baked layer.

## Moving images

[Movie capture](../src/studio/app/movie_panel.cpp) freezes source identity, inclusive range, track selection, frame rate and output options before the queue starts. Use the exposure source for production timing. Select the playback source for the workspace ordering, selected layer views and enabled media underlays. Specify the full sheet, playback range or custom endpoints. A drawing recording follows the recorded step order and its own sampling rate. When its dimensions change, the recorder stores separate segments and centers them unscaled within the largest output rectangle.

The [writer](../src/studio/media/movie_writer.cpp) can resample to a specified width and height. Set both dimensions or leave both at source size. Bitrate is a target in kilobits per second. The encoder and container determine which settings can be honored. CPU mode selects MJPEG. The system MP4 path on Apple and Windows uses even dimensions. Automatic mode can use the portable encoder when the native path is unavailable. An explicit hardware request reports failure when unavailable. AVI and MKV use the portable path. Use the background task panel to inspect progress or cancel. A failed or cancelled job leaves no completed target under the requested name.

[Animated image writers](../src/studio/media/animated_image.cpp) preserve holds with frame durations. GIF uses a palette and centiseconds. WebP uses millisecond timestamps. APNG uses frame delay fractions. Computing times from cumulative frame positions prevents the same rounding error from being added at every frame. Test thin ink against the target background when choosing between palette output and full color.

## Exchange timing

[Interchange](../src/studio/app/interchange.cpp) separates drawing delivery from timing data. CSV starts with a UTF-8 byte order mark, uses one-based frame numbers and carries held labels until a blank exposure. It preserves the two inbetween symbols. XDTS writes the selected bank and its exchange metadata. SXF encodes the sheet. ATS uses the production assignment path. These formats retain their own timing vocabulary. Workspace layout and folder or camera objects stay in their supported stores.

OpenToonz export walks the exposure stage in order. Each artwork track in the selected bank becomes a level. The exporter evaluates the drawing, camera placement and inherited opacity for every frame, shares equal drawing and transform pairs and represents adjacent holds as one cell run. It writes a `.tnz` file, PNG levels in `drawings`, a relative `scenes.xml` pointer and a project descriptor named `<cut>_otprj.xml`. The pointer lets the receiving compositor find the project even on a fresh installation. Move the directory as a unit. This is a raster scene exchange. Editable STAR graphs, reference audio and live camera controls remain in the original project.

[Output tests](../tests/studio/output.cpp) exercise alpha-aware scaling, single images, layered copies, timing and packaged output. Open sample files with the intended recipient application when native layer effects, ICC interpretation or scene behavior matter.
