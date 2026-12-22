#!/usr/bin/env python3
"""Convert selected CSP subtools into a private Studio brush library.

Requires Python 3 and msgpack. Keeps the active and reset variants distinct
and packages the material files in memory. Never edits the source database.
"""
import argparse
import io
import json
import math
from pathlib import Path
import re
import sqlite3
import struct
import tarfile
import zlib
import msgpack

BE = struct.Struct(">I")
PARAM = "Parameter".encode("utf-16be")
BEGIN = "BlockDataBeginChunk".encode("utf-16be")
END = "BlockDataEndChunk".encode("utf-16be")
MATERIAL = re.compile(r"\.:[A-Za-z0-9:-]+:material(?:_\d+)?\.layer")
USER = Path.home() / "Library/CELSYS"
DEFAULT_DB = USER / "CLIPStudioPaintVer1_5_0/Tool/EditImageTool.todb"
ROOTS = (USER / "CLIPStudioCommon/Material",
         Path("/Library/Application Support/CELSYS/CLIPStudio/Common/Material"))


def varint(b, pos):
    value = 0
    for i in range(9):
        byte = b[pos]
        pos += 1
        if i == 8:
            return value * 256 + byte, pos
        value = value * 128 + (byte & 127)
        if byte < 128:
            return value, pos


def inline_bytes(size, page_size):
    if size <= page_size - 35:
        return size
    minimum = (page_size - 12) * 32 // 255 - 23
    local = minimum + (size - minimum) % (page_size - 4)
    return minimum if local > page_size - 35 else local


def complete_leaves(data, base, page_size, count):
    """Count page ends that agree with the cell directory, including overflow pointers."""
    hits = 0
    for index in range((5120+page_size-1)//page_size, count):
        start = base + index * page_size
        if data[start] != 13 or data[start+7] > 60:
            continue
        cells, low = struct.unpack_from(">HH", data, start + 3)
        if not cells or not 8 + 2*cells <= low < page_size:
            continue
        offsets = struct.unpack_from(f">{cells}H", data, start + 8)
        if min(offsets) < low or max(offsets) >= page_size-1:
            continue
        last = start + max(offsets)
        try:
            size, pos = varint(data, last)
            _, pos = varint(data, pos)
        except IndexError:
            continue
        if not 0 < size <= page_size*count - 5120:
            continue
        local = inline_bytes(size, page_size)
        if pos + local + (4 if local < size else 0) == start + page_size:
            hits += 1
    return hits


def records(data, base, page_size, count):
    """Read exposed SQLite table leaf payloads, following overflow page links."""
    def page(index):
        start = base + (index - 1) * page_size
        return data[start:start + page_size]

    for index in range(1 + (5120+page_size-1)//page_size, count + 1):
        leaf = page(index)
        if len(leaf) != page_size or leaf[0] != 13:
            continue
        cells = int.from_bytes(leaf[3:5], "big")
        if not 0 < cells <= (page_size - 8) // 2:
            continue
        for off, in struct.iter_unpack(">H", leaf[8:8 + cells * 2]):
            if off < 8 + 2 * cells or off >= page_size - 1:
                continue
            try:
                size, pos = varint(leaf, off)
                _, pos = varint(leaf, pos)
            except IndexError:
                continue
            if not 0 < size <= len(data):
                continue
            local = inline_bytes(size, page_size)
            if pos + local > page_size:
                continue
            body = bytearray(leaf[pos:pos + local])
            if local < size:
                link = int.from_bytes(leaf[pos + local:pos + local + 4], "big")
                seen = set()
                while 5120 <= (link-1)*page_size and link <= count and link not in seen and len(body) < size:
                    seen.add(link)
                    extra = page(link)
                    body.extend(extra[4:])
                    link = BE.unpack_from(extra)[0]
            if len(body) >= size:
                yield bytes(body[:size])


def tile(block, size, tip=False):
    if size not in (8192, 16384, 65536, 131072, 327680):
        raise ValueError("Unsupported material block depth")
    dec = zlib.decompressobj()
    raw = dec.decompress(block, size + 1)
    if not dec.eof or len(raw) != size or dec.unused_data:
        raise ValueError("Incomplete material tile")
    if tip and size == 131072:
        return raw[:65536], raw[65536:]
    if tip and size == 327680:
        rgb = bytearray(3 * 65536)
        for i in range(3):
            rgb[i::3] = raw[65538-i::4]
        return raw[:65536], rgb
    if size in (8192, 16384):
        bits = [bytes(255 if n & (128 >> j) else 0 for j in range(8)) for n in range(256)]
        coverage = b"".join(bits[v] for v in raw[:8192])
        if size == 8192:
            return coverage
        tone = b"".join(bits[v] for v in raw[8192:])
        if tip:
            return coverage, tone
        return bytes(a if not v else 0 for a, v in zip(coverage, tone))
    if size == 131072:
        return bytes(a * (255 - g) // 255 for a, g in zip(raw[:65536], raw[65536:]))
    if size == 65536:
        return raw
    # Planar alpha followed by BGRx. Convert a paper source to its ink mask.
    alpha = raw[:65536]
    return bytes((a * (255 - ((29*b + 150*g + 77*r + 128) >> 8)) + 127) // 255
                 for a, b, g, r in zip(alpha, raw[65536::4], raw[65537::4], raw[65538::4]))


def mask(row, tip=False):
    fields = row.find(PARAM)
    if fields < 0 or BEGIN not in row:
        return None
    width, height, columns, rows = struct.unpack_from(">4I", row, fields + len(PARAM))
    chunks = [m.start() for m in re.finditer(BEGIN, row)]
    if not width or not height or (width+255)//256 != columns or (height+255)//256 != rows:
        return None
    if len(chunks) != columns*rows:
        return None
    blocks = {}
    for off in chunks:
        index, size, w, h, present, payload = struct.unpack_from(">6I", row, off + len(BEGIN))
        if index >= len(chunks) or w != 256 or h != 256 or present not in (0, 1):
            raise ValueError("Bad brush tile header")
        if not present:
            continue
        pos = off + len(BEGIN) + 28
        n = int.from_bytes(row[pos-4:pos], "little")
        if n + 4 != payload or row[pos+n+4:pos+n+4+len(END)] != END:
            raise ValueError("Bad brush tile length")
        if index in blocks:
            raise ValueError("Duplicate brush tile")
        decoded = tile(row[pos:pos+n], size, tip)
        blocks[index] = decoded if isinstance(decoded, tuple) else (decoded, b"")
    if not blocks:
        return None
    depths = {len(colors)//65536 for _, colors in blocks.values()}
    if len(depths) != 1:
        raise ValueError("Inconsistent brush color planes")
    depth = depths.pop()
    buf = bytearray(width*height)
    tones = bytearray([255]) * (depth*width*height)
    for index, (raw, colors) in blocks.items():
        x, y = index % columns * 256, index // columns * 256
        span = min(256, width-x)
        for j in range(min(256, height-y)):
            start = (y+j)*width+x
            buf[start:start + span] = raw[j*256:j*256+span]
            if depth:
                tones[start*depth:(start+span)*depth] = colors[j*256*depth:(j*256+span)*depth]
    image = {"width": width, "height": height, "pixels": zlib.compress(buf)}
    if depth:
        image.update({"channels": depth, "tones": zlib.compress(tones)})
    return image


def layer(data, tip=False):
    if data[:8] != b"\x89C2F\r\n\x1a\n":
        raise ValueError("Not a C2F layer")
    cursor = 8
    chunks = []
    while cursor + 12 <= len(data):
        length, kind = struct.unpack_from("<I4s", data, cursor)
        end = cursor + length + 12
        if end > len(data):
            raise ValueError("Truncated material layer")
        if kind == b"dATA":
            chunks.append((cursor + 8, length))
        cursor = end
    if len(chunks) != 2 or cursor != len(data) or chunks[0][1] != 5130:
        raise ValueError("Unknown C2F container layout")
    # Only the uncompressed records of the second data chunk are needed.
    base = chunks[1][0] + 2 - 5120
    payload = chunks[1][1] - 2 + 5120
    layouts = {size: complete_leaves(data, base, size, payload//size)
               for size in (4096, 1024, 2048, 8192) if not payload % size}
    for size, evidence in layouts.items():
        if evidence < max(layouts.values()):
            continue
        best = None
        for row in records(data, base, size, payload//size):
            result = mask(row, tip)
            if result and (not best or result["width"]*result["height"] > best["width"]*best["height"]):
                best = result
        if best:
            return best
    raise ValueError("No material raster in this layer")


def dynamics(blob):
    if not blob:
        return {}
    head = BE.unpack_from(blob)[0]
    if head not in (40, 44, 48) or len(blob) < head:
        raise ValueError("Unknown effector header")
    h = struct.unpack_from(">10i", blob)
    result = {"flags": h[1] & h[2], "minimum": h[3], "tiltMin": h[4], "speedMin": h[5],
              "randomMin": h[6], "tiltMax": struct.unpack_from(">i", blob, 40)[0] if head >= 44 else 100}
    pos = head
    for name, length in zip(("pressure", "tilt", "speed"), h[8:10] + ((BE.unpack_from(blob, 44)[0] if head == 48 else 0),)):
        if not length:
            continue
        if length < 12 or pos + length > len(blob):
            raise ValueError("Invalid curve length")
        offset, count, stride = struct.unpack_from(">3I", blob, pos)
        if stride != 16 or offset < 12 or offset + stride*count > length:
            raise ValueError("Invalid curve record")
        pts = list(struct.iter_unpack(">dd", blob[pos+offset:pos+offset+count*stride]))
        if not all(math.isfinite(x) and math.isfinite(y) for x, y in pts):
            raise ValueError("Invalid dynamics point")
        result[name] = pts
        pos += length
    return result


def paths(blob):
    if not blob:
        return []
    result = []
    for value in MATERIAL.findall(blob.decode("utf-16le", errors="ignore")):
        path = value[2:].replace(":", "/").removeprefix("Install2/").removeprefix("Install/")
        if path.startswith("Paint"):
            path = "Install/" + path
        if path.startswith("/") or "//" in path:
            raise ValueError("Invalid material path")
        result.append(path)
    if not result:
        raise ValueError("Unknown material link")
    return result


class MissingMaterial(ValueError):
    pass


def material(path, db, embedded):
    """Read a named material and keep its original package for re-export."""
    parts = Path(path).parts
    if len(parts) < 3 or parts[-2] != "data" or not re.fullmatch(r"material(?:_\d+)?\.layer", parts[-1]):
        raise ValueError("Unexpected material path")
    member = "/".join(parts[-2:])
    if embedded:
        # An external .sut may never cause a lookup in the local catalog.
        key = tuple(parts[-3:])
        source = None
        if not db.execute("PRAGMA table_info(MaterialFile)").fetchone():
            raise MissingMaterial("No embedded material table")
        for entry in db.execute("SELECT * FROM MaterialFile"):
            row = dict(entry)
            name = row["OriginalPath"]
            if tuple(name.replace(":", "/").split("/")[-3:]) != key:
                continue
            if source is not None and source["FileData"] != row["FileData"]:
                raise ValueError("Ambiguous material member")
            if source is None:
                source = row
        if source is None:
            raise MissingMaterial("Missing material " + path)
        archive = source["FileData"]
        name = source["OriginalPath"]
        package = {"path": name, "catalog": source.get("CatalogPath") or name.rsplit(":data:", 1)[0],
                   "uuid": source.get("MaterialUuid") or "", "folder": source.get("InstallFolder") or 0,
                   "legacy": source.get("OldMaterial") or 0, "data": archive}
        with tarfile.open(fileobj=io.BytesIO(archive), mode="r:") as tar:
            for item in tar:
                if item.isfile() and item.name == member and 0 < item.size <= len(archive):
                    return tar.extractfile(item).read(), package
        raise MissingMaterial("Missing layer in " + path)
    if len(parts) != 5 or not re.fullmatch(r"[a-fA-F0-9-]{16,}", parts[-3]):
        raise ValueError("Invalid catalog reference")
    for root in ROOTS:
        base = root.joinpath(*parts[:-2])
        if not (base / member).is_file():
            continue
        if base.resolve() != root.resolve().joinpath(*parts[:-2]):
            raise ValueError("Unexpected catalog directory")
        stream = io.BytesIO()
        image = None
        with tarfile.open(fileobj=stream, mode="w:", format=tarfile.USTAR_FORMAT) as tar:
            for rel in ("catalog.zip", "info.zip", member, "thumbnail/thumbnail.png", "icedata/layerData.xml"):
                file = base / rel
                if not file.exists():
                    continue
                if not file.is_file() or file.resolve() != base.resolve() / rel:
                    raise ValueError("Unexpected catalog member")
                data = file.read_bytes()
                if rel == member:
                    image = data
                info = tarfile.TarInfo(rel)
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
        if image is not None:
            return image, {"path": ".:" + ":".join(parts), "catalog": ".:" + ":".join(parts[:-2]),
                           "uuid": "", "folder": 0, "legacy": 0, "data": stream.getvalue()}
    raise MissingMaterial("Missing material " + path)


FIELDS = json.loads((Path(__file__).resolve().parents[2] / "resources/studio/brush-import.json").read_text(encoding="utf-8"))
PARAMS = FIELDS["settings"]
DYNAMIC = FIELDS["dynamics"]


def style_settings(db, row, library, assets, normal, embedded, name):
    config = {dest: row[key] for key, dest in PARAMS.items() if row.get(key) is not None}
    if row.get("BrushUseWaterColor2") is not None:
        config["mix"] = row["BrushUseWaterColor2"]
    config.setdefault("adaptiveWindow", 1)
    if "size" not in config:
        raise ValueError(f"{name} has no brush size")
    config["sourceBlend"] = config.get("blend", 0)
    if name in normal:
        config["blend"] = 0
    config["dynamics"] = {dest: dynamics(row[key]) for key, dest in DYNAMIC.items() if row.get(key)}
    points = row.get("BrushSprayFixedPointArray")
    if points:
        offset, n, step = struct.unpack_from(">3I", points)
        if step != 16 or offset + step*n > len(points):
            raise ValueError("Unknown spray point format")
        config["particlesXY"] = list(struct.iter_unpack(">dd",points[offset:offset+n*step]))
    targets = row.get("BrushInOutTarget")
    if targets:
        offset, n, step = struct.unpack_from(">3I", targets)
        if step != 12 or offset + step*n > len(targets):
            raise ValueError("Unknown taper setting")
        config["taper"] = {str(prop): amount for prop, enabled, amount in
                           struct.iter_unpack(">3i", targets[offset:offset+n*step]) if enabled}
    for key, field in (("BrushPatternImageArray","tips"), ("TextureImage","paper")):
        config[field] = []
        for path in paths(row.get(key)):
            identity = (tuple(path.split("/")[-3:]), field)
            if identity not in assets:
                data, package = material(path, db, embedded)
                result = layer(data, field == "tips")
                result["material"] = package
                assets[identity] = len(library["assets"])
                if "tones" in result:
                    library["version"] = 2
                library["assets"].append(result)
            config[field].append(assets[identity])
    if row.get("BrushUsePatternImage") == 0 and config["tips"]:
        config["roundTip"] = True
    if row.get("BrushUsePatternImage") and not config["tips"]:
        config["missingTip"] = True
        print(f"{name}: no image in the active variant, using its procedural tip")
    return config


def read_settings(db, row, library, assets, normal, embedded, name):
    config = style_settings(db, row, library, assets, normal, embedded, name)
    dual_taper = {}
    if "taper" in config:
        dual_taper = {str(int(k) - 50000): v for k, v in config["taper"].items() if int(k) >= 50000}
        config["taper"] = {k: v for k, v in config["taper"].items() if int(k) < 50000}
    if config.get("dualEnabled") or (row.get("DualSize") or 0) > 0:
        second = {}
        for field in [*PARAMS, *DYNAMIC, "BrushPatternImageArray", "TextureImage", "BrushUsePatternImage",
                      "BrushSprayFixedPointArray"]:
            if field.startswith(("Dual", "UseDual", "ChangeRGB", "SyncDual")):
                continue
            key = "Dual" + field.removeprefix("Brush")
            if key not in row and key in ("DualPatternOrderType2", "DualTextureScale2"):
                key = key[:-1]
            if row.get(key) is not None:
                second[field] = row[key]
        try:
            dual = style_settings(db, second, library, assets, (), embedded, name)
        except MissingMaterial:
            if config.get("dualEnabled"):
                raise
            return config
        dual["taper"] = dual_taper
        if row.get("DualBlendPatternByDarken2") is not None:
            dual["darkenOverlap"] = row["DualBlendPatternByDarken2"]
        for key in ("start", "end", "startLength", "endLength", "startUnit", "endUnit", "taperType",
                    "taperSpeed", "startRatio", "endRatio"):
            if key in config:
                dual[key] = config[key]
        config["dual"] = dual
    return config


def variant(values):
    return {k: value for k, value in sorted(values.items())
            if k not in ("_PW_ID", "VariantID") and not k.startswith(("Node", "Star")) and value is not None}


def convert(db, row, library, assets, normal, embedded):
    name = row["NodeName"].strip(" \r\n\t")
    if not name or row.get("NodeOutputOp") not in (0, 10, 11, 12, None):
        raise ValueError("Expected a drawing or eraser subtool")
    config = read_settings(db, row, library, assets, normal, embedded, name)
    initial = {}
    reset_id = row.get("NodeInitVariantID")
    if reset_id and reset_id > 0:
        original = db.execute("SELECT * FROM Variant WHERE VariantID=?", (reset_id,)).fetchone()
        if original is not None:
            initial = dict(original)
    attributes = {"NodeInputOp": "Input", "NodeOutputOp": "Output", "NodeRangeOp": "Range",
                  "NodeIcon": "Icon", "NodeIconColor": "IconColor", "NodeCustomIcon": "CustomIcon",
                  "NodeLock": "Lock", "NodeInstalledVersion": "InstalledVersion"}
    node = dict(sorted((dest, row[name]) for name, dest in attributes.items() if row.get(name) is not None))
    uuid = row["NodeUuid"]
    ident = uuid.hex() if isinstance(uuid, bytes) else str(uuid)
    item = {"id": "csp-"+ident,"title":name,"settings":config}
    item["nativeSource"] = {"node": node, "current": variant(row), "initial": variant(initial)}
    if initial.get("BrushSize") is not None:
        try:
            item["initial"] = read_settings(db, initial, library, assets, normal, embedded, name)
        except MissingMaterial:
            # Keep the reset row even when only the active material was bundled.
            pass
    if row.get("NodeOutputOp")==12:
        item["eraserTool"]=True
        if row.get("CompositeMode") is None:
            config["blend"]=27
    kind = row.get("NodeInputOp") or 0
    gestures = {0: "Brush", 10: "Brush", 11: "Brush", 12: "Brush", 31: "Lasso",
                32: "Curve" if row.get("LineCurveKind") else "Line",
                33: "Cubic" if row.get("PolylineCurveKind") == 3 else "Curve" if row.get("PolylineCurveKind") else "Polyline"}
    form = ({0: "Box", 1: "Ellipse", 2: "Polygon"}.get(row.get("FixedShapeKind") or 0)
            if kind == 30 else gestures.get(kind))
    if not form:
        raise ValueError("Unsupported brush input")
    if form != "Brush":
        item["gesture"] = "studioTools.input." + form
    if any(p["id"] == item["id"] for p in library["presets"]):
        raise ValueError("Duplicate subtool")
    library["presets"].append(item)
    print(f"{name}  {config['size']:g}  blend {config['sourceBlend']} → {config.get('blend',0)}"
          f"  tips {len(config['tips'])}  paper {len(config['paper'])}")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--database", type=Path, default=DEFAULT_DB)
    cli.add_argument("--variant", type=int, action="append", default=[])
    cli.add_argument("--name", action="append", default=[])
    cli.add_argument("--sut", type=Path, action="append", default=[])
    cli.add_argument("--normal", action="append", default=[], help="Use normal mode for this subtool")
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    if not (args.variant or args.name or args.sut):
        cli.error("Select one or more --variant, --name or --sut")
    library = {"version": 1, "presets": [], "assets": []}
    assets = {}
    def load(file, sut):
        db = sqlite3.connect(file.resolve().as_uri()+"?mode=ro", uri=True)
        db.row_factory = sqlite3.Row
        try:
            db.execute("pragma query_only=on")
            db.execute("pragma trusted_schema=off")
            query = ("SELECT n.*,v.* FROM Node n JOIN Variant v "
                     "ON v.VariantID=n.NodeVariantID ")
            def read(where, values):
                rows=db.execute(query+where,values).fetchall()
                if not rows or (where and len(rows)!=1):
                    raise ValueError(f"Expected a unique active variant for {values!r}")
                for row in rows:
                    convert(db,dict(row),library,assets,args.normal,sut)
            if sut:
                read("",())
            else:
                for ident in args.variant:
                    read("WHERE n.NodeVariantID=?",(ident,))
                for name in args.name:
                    read("WHERE n.NodeName=?",(name,))
        finally:
            db.close()
    if args.variant or args.name:
        load(args.database,False)
    for file in args.sut:
        load(file,True)
    args.output.parent.mkdir(parents=True,exist_ok=True)
    with args.output.open("xb") as stream:
        msgpack.pack(library,stream,use_bin_type=True)
    print(len(library["presets"]),"presets,",len(library["assets"]),"shared material images")


if __name__=="__main__":
    main()
