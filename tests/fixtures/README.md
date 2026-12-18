# Fixture provenance

These small PaintMan and Stylos files exercise format readers and writers.
They contain no application executable. A successful round trip checks the
fields covered by the corresponding test. Brush behaviour, filter output and
device input have separate checks.

| File | Scenario |
| --- | --- |
| `blank_001.cel` | Blank cel |
| `brush_b_guard_repair.cel` | Raster brush edit |
| `tile_bottom_edge_mark_2340x1654_144dpi.cel` | Mark on a partially occupied last tile |
| `tile_adjacent_marks_2340x1654_144dpi.cel` | Marks on adjacent tiles |
| `stylos_blank_1280x960.tga` | A blank 144 dpi drawing exported as 24-bit RLE Targa with a host tail |
| `score_synthetic.sxf` | A 24-frame Score at 24 fps with primary and derived layers A through F and an A1 exposure |

The SXF sample contains no bound audio or annotations. Its 3,358 bytes were
written by PaintMan after selecting a 24-frame sheet and setting A1 to 1.
The corresponding tests edit the sheet in memory before reopening it.
