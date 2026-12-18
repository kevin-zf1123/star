# Resource accounting

The core, image codecs, command-line tools and desktop application accept work according to the input representation and available memory. This contract takes precedence over fixed resource estimates in individual feature descriptions. It covers logical byte totals, cumulative work, projected geometry, stroke samples, record counts and raster area.

A large work estimate alone does not invalidate a drawing. The same saved Line planes use the same accounting rules for display, motion checks and output. Hidden planes still participate in validation. Each caller keeps its rendering order, sampling and clipping rules.

## Representation and allocation

- A counter must be able to represent the accumulated work. A contiguous buffer must fit the addressable range of its container. See [capacity.hpp](../include/retas/capacity.hpp).
- The archive reader validates signed counts and the remaining bytes for each record. Writers check field widths, including 16-bit strings and 32-bit sections. Each Score bank has its own section length.
- Geometry must fit the coordinate arithmetic of the selected renderer. A document coordinate expressed in sixteenths of a pixel must fit a signed 32-bit word. Tile layouts, reference identities, supported formats and tool-specific value ranges remain subject to validation.
- A caller can still supply a cancellation token, a work allowance or a memory allocator. Allocation can fail. Callers must follow the entry point's existing error and publication rules.

Large inputs can take longer and use more memory. For example, several planes with over a million projected outline points each can render to a small clipped page. Conversely, a large dense output may exhaust memory despite having few input records.

## Preferences and comparisons

The Studio preview target and undo depth are explicit [workspace choices](studio.md#preferences-and-command-line-options). The default preview working set follows the current drawing, light-table references and neighboring exposures. Evicting a displayed image does not release its drawing or undo history. A cache target cannot decide whether a file is valid.

A comparison must identify the producer, the representation and the operation. For example, the [DGA check](../tests/studio/cut_check.cpp) compares ordered line identities, original coordinate integers, width bit patterns and decoded pixel channels. It applies the receiving plane’s replay color before comparing an undone line. [Point matching](../include/retas/numeric.hpp) implements the strict bounds used at the listed Win32 sites. Those bounds apply to that native branch only. A different renderer needs its own documented reference inputs and comparisons. Report mismatches directly when no source establishes an allowed difference.

[Chinese translation](zh/resource-accounting-contract.zh.md)
