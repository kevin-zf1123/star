"""Native editing through the loopback client, using isolated demo cuts."""

import json
import math
import socket
import wave

GRANTS = ("commands,document.read,document.write,production.read,production.write,events,"
          "timeline.read,timeline.write,file.read,file.write,storage,tools,formats,protection,filters,jobs")


def lights(client, peer, fails):
    ids = {int(r["number"]): r["drawing"] for r in client.drawings() if r["track"] == "A"}
    seek = lambda n: client.request("project.seek", drawing=ids[n])
    seek(2)
    table = client.lights()
    table = client.edit_lights(table, [
        dict(op="add", drawing=ids[8], scope="drawing"),
        dict(op="add", drawing=ids[5], scope="shared"),
        dict(op="follow", slot="moving", mode="relative", offset=-1, set={"opacity": 30}),
        dict(op="follow", slot="fixed", mode="fixed", drawing=ids[5], set={"opacity": 50}),
    ])
    assert client.lights(1)["references"] == table["references"]
    assert not peer.lights()["follows"]
    first = table["references"]
    assert [(r["scope"], r["drawing"]) for r in first] == [
        ("drawing", ids[8]), ("drawing", ids[1]), ("drawing", ids[5]), ("shared", ids[5])]
    cursor = client.request("events.read")["cursor"]
    seek(3)
    # The drawing's table changed even without a native registration edit.
    fails(3, peer.request, "light.add", scope="drawing", revision=table["revision"], drawing=ids[9])
    fails(3, client.edit_lights, table, [dict(op="set", opacity=10)])
    for n in (3, 4):
        for at in (2 * n - 2, 2 * n - 1):
            client.request("project.seek", frame=at, bank="derived", track=0)
            rows = client.lights()["references"]
            assert [(r["drawing"], r["opacity"]) for r in rows if r["scope"] == "drawing"] == [
                (ids[n - 1], 30), (ids[5], 50)]
    seek(2)
    now = client.lights()
    assert now["references"] == first
    fails(3, client.edit_lights, table, [dict(op="set", opacity=10)])
    observed = peer.request("events.read", cursor=cursor)["events"]
    topics = {e["topic"] for e in observed}
    assert {"light.changed", "project.navigationChanged"} <= topics
    assert any(e["topic"] == "project.navigationChanged" and e["frame"] == 5 for e in observed)
    key = dict(scope="drawing", registration=first[0]["registration"], drawing=ids[8])
    props = dict(visible=False, opacity=37, flipX=True, multiply=False, tint=0x1099CC, mode="monotone",
                 pose=[1, 0, 19, 23], warp=[1, 0, 0, 0, 1, 12, 0, 0, 1])
    changed = client.edit_lights(now, [dict(op="update", **key, set=props),
                                       dict(op="replace", **key, replacement=ids[9])])
    row = changed["references"][0]
    assert row["drawing"] == ids[9] and row["registration"] == key["registration"]
    assert all(row[k] == value for k, value in props.items())
    assert peer.lights()["references"][0] == row
    key["drawing"] = ids[9]
    fails(1, client.edit_lights, changed, [dict(op="remove", **key), dict(op="add", drawing=ids[2], scope="drawing")])
    assert client.lights() == changed
    fails(1, client.edit_lights, changed, [dict(op="update", **key, set={"warp": [0] * 9})])
    assert client.lights() == changed
    changed = client.edit_lights(changed, [dict(op="move", **key, to="shared", gap=0),
                                          dict(op="set", opacity=54, working=dict(opacity=78, half=True),
                                               onion=False, steps=[-2, 1])])
    moved = next(r for r in changed["references"] if r["registration"] == key["registration"])
    assert moved["scope"] == "shared" and moved["index"] == 0 and moved["opacity"] == 37
    assert changed["opacity"] == 54 and changed["working"]["half"] and changed["steps"] == [-2, 1]
    disabled = client.edit_lights(changed, [dict(op="follow", slot=s, mode="off") for s in ("moving", "fixed")])
    assert not disabled["follows"]
    empty = client.edit_lights(disabled, [dict(op="clear", all=True)])
    assert empty["references"] == [] and empty["canRestore"]
    restored = client.edit_lights(empty, [dict(op="restore")])
    assert restored["references"] == disabled["references"]


def prepared_tables(client, fails):
    client.request("project.seek", drawing=2)
    before = client.request("document.get")["target"]
    original = client.lights()
    ops = [dict(op="add", table=n, scope="drawing", drawing=source, set=dict(opacity=40))
           for n in (2, 3, 4) for source in (n - 1, 5)]
    fails(1, client.edit_lights, original, ops + [dict(op="add", table=4, scope="drawing", drawing=4)])
    assert all(not client.lights(drawing=n)["references"] for n in (2, 3, 4))
    client.edit_lights(original, ops)
    assert client.request("document.get")["target"] == before
    for n in (2, 3, 4):
        rows = client.lights(1, drawing=n)
        assert rows["owner"] == 2 and rows["table"] == n
        assert [row["drawing"] for row in rows["references"]] == [n - 1, 5]
    remote = client.lights(drawing=3)
    key = {field: remote["references"][0][field] for field in ("drawing", "scope", "registration")}
    remote = client.edit_lights(remote, [
        dict(op="update", **key, set=dict(pose=[1, 0, 12, 7])),
        dict(op="move", **key, to="drawing", gap=2),
        dict(op="set", working=dict(above=1, opacity=72)),
    ])
    assert remote["working"]["above"] == 1 and remote["references"][1]["drawing"] == 2
    page = client.request("light.page", table=3, registration=key["registration"])
    assert page["transform"] == [1, 0, 12, 0, 1, 7, 0, 0, 1]
    fails(3, client.request, "light.page", table=4, registration=key["registration"])
    client.edit_lights(remote, [dict(op="clear", scope="drawing")])
    assert not client.lights(drawing=3)["references"] and len(client.lights()["references"]) == 2
    client.request("project.seek", drawing=4)
    assert [r["drawing"] for r in client.lights()["references"]] == [3, 5]


def inbetween(client, fails):
    def xy(p):
        return [p.real, p.imag]

    def image(row, p):
        a, b, x, y = row["pose"]
        return complex(a, b) * p + complex(x, y)

    # Choose two known source landmarks that meet at the relocated cross.
    # Recover the same point at several ratios without using STAR's solver.
    pin = 51 + 29j
    points = [24 + 68j, 88 + 40j]
    factors = [complex(.83, .61), complex(1.15, -.28)]
    client.request("project.seek", drawing=2)
    ops = [dict(op="add", scope="drawing", drawing=drawing,
                set={"pose": xy(mul) + xy(pin - mul * point)})
           for drawing, point, mul in zip((1, 5), points, factors)]
    table = client.edit_lights(client.lights(), ops)
    pair = [{k: row[k] for k in ("scope", "drawing", "registration")} for row in table["references"]]
    q = factors[0] / factors[1]
    center = (points[1] - q * points[0]) / (1 - q)
    for t in (0, 1 / 3, .5, 1):
        expected = center + q ** t * (points[0] - center)
        preview = client.request("light.alignment", revision=table["revision"], pair=pair, fraction=t)
        first, last = preview["references"]
        assert abs(image(first, points[0]) - expected) < 1e-7
        assert abs(image(last, points[1]) - expected) < 1e-7
        assert abs(image(first, points[0] + 9 / factors[0]) - image(last, points[1] + 9 / factors[1])) < 1e-7
        assert math.isclose(abs(complex(*first["pose"][:2])), abs(q) ** t)
        reverse = client.request("light.alignment", pair=pair[::-1], fraction=1 - t)
        assert abs(image(reverse["references"][0], points[1]) - expected) < 1e-7
    assert client.lights() == table
    fails(1, client.request, "light.align", pair=[pair[0]] * 2, fraction=.5, revision=table["revision"])
    reference = client.request("light.alignment", pair=pair, fraction=.5)
    # A common shift, turn and scaling of the two papers cancels. Express
    # one placement in a previously stored warp with rounded coefficients.
    common = complex(.8, -.6)
    moved = []
    for i, row in enumerate(table["references"]):
        a, b, x, y = row["pose"]
        m = complex(a, b) * common
        d = complex(x, y) * common + complex(-31, 70)
        if i == 0:
            residual = [m.real, -m.imag, d.real, m.imag, math.nextafter(m.real, 2), d.imag, 0, 0, 1]
            updated = dict(pose=[1, 0, 0, 0], warp=residual)
        else:
            updated = dict(pose=xy(m) + xy(d))
        moved.append(dict(op="update", **pair[i], set=updated))
    table = client.edit_lights(table, moved)
    applied = client.request("light.align", pair=pair, fraction=.5, revision=table["revision"])
    repeated = client.request("light.alignment", pair=pair, fraction=.5)
    for basic, prior, new in zip(reference["references"], applied["references"], repeated["references"]):
        assert prior["warp"] == [1, 0, 0, 0, 1, 0, 0, 0, 1]
        for row in (prior, new):
            assert all(abs(x - y) < 1e-8 for x, y in zip(basic["pose"], row["pose"]))
    auto = client.request("light.alignment", pair=pair, fraction=.5, points=[[0, 0], [4, 4], [6, 8], [10, 12]])
    assert image(auto["references"][0], 0) == image(auto["references"][1], 6 + 8j) == 3 + 4j


def relative_pairs(client):
    for left, right, expected in [
            (dict(mode="relative", offset=-1), dict(mode="relative", offset=1), [(1, 3), (2, 4), (3, 5)]),
            (dict(mode="fixed", drawing=1), dict(mode="relative", offset=1), [(1, 3), (1, 4), (1, 5)])]:
        client.request("project.seek", drawing=2)
        client.edit_lights(client.lights(), [dict(op="follow", slot="left", **left),
                                              dict(op="follow", slot="right", **right)])
        for n, pair in enumerate(expected, start=2):
            client.request("project.seek", drawing=n)
            assert tuple(r["drawing"] for r in client.lights()["references"]) == pair


def timing(client, fails, directory):
    def at(method, **args):
        return client.at_time(method, client.context(), **args)

    initial = client.context()
    report = at("timeline.report")
    assert report["numbered"] == report["resolved"] and report["missing"] == []
    query = dict(bank="derived", track=0, first=0, count=1)
    sheet = client.request("timeline.get", **query)
    at("timeline.editSheet", op="rename", track=0, name="检查 01")
    renamed = client.request("timeline.get", **query)
    assert renamed["tracks"][0]["name"] == "检查 01" and renamed["cells"] == sheet["cells"]
    at("timeline.editSheet", op="track.append", name="道具 2")
    assert client.request("timeline.get", **query)["tracks"][-1]["name"] == "道具 2"
    at("timeline.history", redo=False)
    at("timeline.history", redo=False)
    assert client.request("timeline.get", **query)["tracks"] == sheet["tracks"]
    near = at("timeline.adjacent", track=0, bank="derived", frame=3)
    assert near["drawing"] == 2 and near["previous"]["drawing"] == 1 and near["next"]["drawing"] == 3
    lane = at("timeline.draft", op="add", name="Draft")["track"]
    at("timeline.draft", op="set", track=lane, frame=2, drawing=4)
    fails(3, client.at_time, "timeline.protect", initial, bank="derived", track=lane, locked=True)
    protect = dict(bank="derived", track=lane)
    at("timeline.protect", **protect, locked=True)
    fails(2, lambda: at("timeline.draft", op="set", track=lane, frame=4, drawing=3))
    assert at("timeline.drafts", track=lane)["drafts"][0]["keys"] == [{"frame": 2, "drawing": 4}]
    at("timeline.protect", **protect, locked=False)
    at("timeline.draft", op="remove", track=lane)
    assert not at("timeline.drafts")["drafts"]
    at("timeline.editSheet", op="voice", first=1, values=["hi", "y"])
    at("timeline.editSheet", op="direction", text="Camera note")
    at("timeline.annotation", op="set", kind=2, first=1, last=2, lane=16, text="turn")
    assert at("timeline.annotations")["items"][0]["text"] == "turn"
    assert client.request("timeline.sheet")["direction"] == "Camera note"
    at("timeline.annotation", op="remove", index=0)
    assert not at("timeline.annotations")["items"]
    cells = dict(bank="primary", track=0, frame=0,
                 columns=[[dict(mark=1, label="1"), dict(mark=2), dict(mark=1, label="2")]])
    at("timeline.writeCells", **cells)
    preview = at("timeline.transcription", track=0, frame=0, tracks=1, frames=3)
    assert [x["label"] for x in preview["columns"][0]] == ["1", "2", "3"]
    at("timeline.transcribe", track=0, frame=0, tracks=1, frames=3)
    at("timeline.history", redo=False)
    at("timeline.protect", locked=True)
    fails(2, lambda: at("timeline.writeCells", **cells))
    at("timeline.protect", locked=False)
    place = dict(track=0, frame=0, bank="derived")
    f = at("film.edit", op="bind", owner=1, image=2, stage="chief")["version"]
    at("film.edit", op="update", id=f["id"], set=dict(name="rev", person="B", complete=True))
    assert at("film.get", owner=1)["versions"][0]["complete"]
    at("film.display", track=0, frame=0, stage="chief", image=2, version=f["id"])
    cell = at("timeline.mapping", **place)
    assert cell["displayed"] == 2 and cell["drawing"] == 1
    at("film.display", clear=True)
    at("film.edit", op="unbind", id=f["id"])
    assert not at("film.get", owner=1)["versions"]
    clip = directory / "timing.wav"
    with wave.open(str(clip), "wb") as wav:
        wav.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
        wav.writeframes(bytes(44100 * 2))
    media = at("media.add", path=str(clip), info=dict(seconds=1, width=0, height=0, audio=True))["id"]
    at("media.update", id=media, set=dict(name="line", start=3, gain=.5, muted=True))
    at("media.protect", id=media, locked=True)
    fails(2, at, "media.remove", id=media)
    item = at("media.get", id=media)["items"][0]
    assert item["muted"] and item["start"] == 3 and item["gain"] == .5 and "file" not in item
    at("media.protect", id=media, locked=False)
    changed = directory / "voice-relinked.wav"
    changed.write_bytes(clip.read_bytes())
    at("media.relink", id=media, path=str(changed), info=dict(seconds=1, width=0, height=0, audio=True))
    assert at("media.get", id=media)["items"][0]["gain"] == .5
    at("media.remove", id=media)
    assert not at("media.get")["items"]
    made = at("timeline.newDraft", track=lane, frame=2, name="Draft frame")
    assert at("timeline.drafts", track=lane)["drafts"][0]["keys"][0]["drawing"] == made["drawing"]
    correction = at("film.correction", owner=1, stage="supervisor")["version"]
    assert correction["image"] != 1 and correction["stage"] == "supervisor"
    role = dict(stage="key", target=dict(bank="derived", track=0))
    at("film.assignTrack", bank="primary", track=0, role=role)
    assert at("film.track", bank="primary", track=0)["role"]["stage"] == "key"


def stage(client):
    def key(**kwargs):
        return client.request("stage.key", revision=client.request("stage.get")["revision"], **kwargs)

    def edit(**kwargs):
        return client.request("stage.edit", revision=client.request("stage.get")["revision"], **kwargs)

    edit(op="add", kind="artwork", name="A", bank="derived", track=0)
    node = client.request("stage.get")["nodes"][-1]["id"]
    edit(op="update", node=node, set={"opacity": 45, "mode": "monotone", "tint": 0xAABBCC,
                                     "eye": dict(first=1, end=3, visible=False)})
    key(node=node, axis="x", value=17, op="base")
    assert client.request("stage.sample", node=node, frame=4)["channels"]["x"] == 17
    key(node=node, axis="x", frame=4, value=30, interpolation="bezier", incoming=3, outgoing=-1, left=.35, right=.55)
    pose = client.request("stage.get")["nodes"][0]
    assert pose["channels"]["x"]["keys"][0]["incoming"] == 3
    assert pose["look"]["changes"] == [[1, 0], [3, -1]]
    assert client.request("stage.sample", node=node, frame=4)["channels"]["x"] == 30
    key(node=node, axis="x", op="remove", frame=4)
    # The last native key becomes the new base to retain the visible placement.
    channel = client.request("stage.get")["nodes"][0]["channels"]["x"]
    assert channel == {"base": 30, "keys": []}
    edit(op="group", nodes=[node], name="G")
    grouped = client.request("stage.get")["nodes"]
    assert len(grouped) == 2 and next(r for r in grouped if r["id"] == node)["parent"]
    edit(op="remove", node=node)
    assert len(client.request("stage.get")["nodes"]) == 1


def plane_content(client, serve, fails, directory):
    def edit(method, **args):
        target = client.request("document.get")["target"]
        return client.request("document." + method, target=target, **args)

    edit("stroke", points=[[12, 35, 1], [50, 32, 1], [105, 42, 1]], width=4, color=0xffff000000000000)
    before = edit("vectors")["lines"]
    fails(1, edit, "transform", matrix=[0] * 9, whole=True)
    assert edit("vectors")["lines"] == before
    edit("transform", whole=True, matrix=[1, 0, 3, 0, 1, 6, 0, 0, 1])
    x, y = before[0]["spans"][0]["start"]
    assert edit("vectors")["lines"][0]["spans"][0]["start"] == [x + 3, y + 6]
    edit("history", redo=False)
    assert edit("vectors")["lines"] == before
    edit("layer", op="create", family=0x40001000, name="Frame")
    original = edit("content")
    assert original["origin"]
    fails(1, edit, "setContent", kind="frame", angle=30)
    assert edit("content") == original
    edit("setContent", kind="frame", position=[21, 13])
    assert edit("content")["position"] == [21, 13]
    edit("history", redo=False)
    assert edit("content") == original
    edit("plane", op="create", family=0x40002008, name="Camera")
    edit("setContent", kind="frame", position=[19, 29], scale=109, angle=26)
    camera = edit("content")
    assert not camera["origin"] and camera["scale"] == 109 and camera["angle"] == 26
    edit("layer", op="create", family=0x40020000, name="Perspective")
    points = [{"position": [24, 35], "selected": True}]
    edit("setContent", kind="perspective", points=points, angleStep=10, opacity=37)
    assert edit("content")["points"] == points
    fails(1, edit, "setContent", kind="perspective", angleStep=9)
    assert edit("content")["angleStep"] == 10
    edit("history", redo=False)
    assert not edit("content")["points"]
    edit("layer", op="create", family=0x40000200, name="Adjust")
    assert edit("content")["name"] == "contrast"
    values = dict(contrast=12, brightness=21)
    edit("filter", name="contrast", parameters=values, op="update")
    assert edit("content")["parameters"] == values
    edit("filter", name="hsv", parameters=dict(hue=7, saturation=13, brightness=10), op="insert")
    assert edit("content")["name"] == "hsv" and edit("content")["parameters"]["hue"] == 7
    edit("history", redo=False)
    assert edit("content")["parameters"] == values
    edit("setContent", kind="text", op="create", text="STAR", font="Arial", size=16, anchor=[10, 12])
    original = edit("content")
    assert original["text"] == "STAR" and original["anchor"] == [10, 12]
    edit("setContent", kind="text", op="update", text="Letters", anchor=[16, 22],
         arc=dict(radius=20, sweep=120), style=dict(TextAlignment=1))
    edited = edit("content")
    assert edited["text"] == "Letters" and edited["arc"]["sweep"] == 120 and edited["style"]["TextAlignment"] == 1
    edit("history", redo=False)
    assert edit("content") == original
    edit("history", redo=True)
    dest = directory / "editable.dga"
    started = client.request("project.export", target=client.request("document.get")["target"],
                             format="native", path=str(dest))
    assert client.finish_export(started["job"])["published"]
    with serve("document.read", project=dest) as (reader, _):
        target = reader.request("document.get")["target"]
        assert reader.request("document.content", target=target) == edited
        fails(2, lambda: reader.request("document.setContent", target=target, kind="text", op="update", text="oops"))


def artwork(client, peer, fails):
    def state():
        return client.request("document.get")

    def edit(method, **args):
        return client.request("document." + method, target=state()["target"], **args)

    def active():
        data = state()
        return next(row for row in data["layers"] if row["id"] == data["target"]["layer"])

    assert 0x24400000 in edit("families")["layers"]
    edit("stroke", points=[[12, 35, 1], [50, 32, 1], [105, 42, 1]], width=4, color=0xffff000000000000)
    stroke, = edit("vectors")["lines"]
    segment = dict(index=0, start=[64, 34], control=[86, 30.25], end=[104, 41],
                   widths=[[0, .5], [.5, 1.25], [1, .25]])
    vector = dict(line=stroke["line"], label="Refine stroke", spans=[segment])
    fails(1, edit, "vector", **vector, dx=2)
    fails(1, edit, "vector", **dict(vector, spans=[segment, segment]))
    fails(1, edit, "vector", **dict(vector, spans=[dict(segment, widths=[[.5, 1], [.5, 2]])]))
    assert edit("vectors")["lines"] == [stroke]
    edit("vector", **vector)
    actual = edit("vectors")["lines"][0]["spans"][0]
    assert all(actual[key] == segment[key] for key in ("start", "control", "end", "widths"))
    edit("history", redo=False)
    assert edit("vectors")["lines"] == [stroke]
    edit("clipboard", op="copy")
    assert client.request("document.clipboardInfo")["available"]
    assert not peer.request("document.clipboardInfo")["available"]
    fails(2, lambda: peer.request("document.clipboard", op="paste", target=state()["target"]))
    before = len(active()["planes"])
    edit("clipboard", op="paste")
    assert len(edit("vectors")["lines"]) == 1 and len(active()["planes"]) == before + 1
    edit("history", redo=False)
    edit("clipboard", op="cut")
    assert not edit("vectors")["lines"]
    edit("history", redo=False)
    assert len(edit("vectors")["lines"]) == 1
    original = state()["target"]
    edit("layer", op="create", name="Correction", family=0x24400000)
    destination = state()["target"]["layer"]
    edit("layer", op="select", layer=original["layer"], plane=original["plane"])
    edit("plane", op="move", destination=destination, gap=1)
    assert active()["family"] == 0x24400000 and len(edit("vectors")["lines"]) == 1
    assert state()["target"]["plane"] == original["plane"]
    edit("history", redo=False)
    assert active()["id"] == original["layer"] and len(edit("vectors")["lines"]) == 1
    edit("plane", op="create", family=0x21220001, name="Trace", color=0xffff0000ffff0000)
    edit("plane", op="color", value=0xffffffff00000000)
    edit("plane", op="rename", value="Cyan")
    edit("protect", kind="plane", locked=True)
    fails(2, lambda: edit("plane", op="delete"))
    edit("protect", kind="plane", locked=False)
    trace = next(x for x in active()["planes"] if x["name"] == "Cyan")
    assert trace["color"] == 0xffffffff00000000
    edit("plane", op="delete")
    assert len(active()["planes"]) == before
    edit("guide", op="add", position=31, vertical=True)
    assert edit("guides")["guides"][0]["position"] == 31
    edit("history", redo=False)
    assert not edit("guides")["guides"]
    edit("layer", op="create", name="Paint")
    key = state()["target"]
    tile = dict(x=5, y=9, width=4, height=4)
    pixels = bytes([0, 10, 128, 255]) * 16
    header = dict(target=key, operations=[dict(op="pixels", offset=0, **tile)], label="Incomplete tile",
                  session=client.session)
    # No editor operation may happen while the binary tail is incomplete.
    with socket.create_connection(("127.0.0.1", client.port), timeout=5) as link:
        wire = {"jsonrpc": "2.0", "method": "document.edit", "id": 11,
                "params": {"client": client.name, "token": client.token, "args": header, "bytes": len(pixels)}}
        link.sendall(json.dumps(wire).encode() + b"\n" + pixels[:-1])
        link.shutdown(socket.SHUT_WR)
        assert not link.recv(1)
    assert key == state()["target"]
    padding = bytes(140000)
    written, body = client.packet("document.edit", padding + pixels, target=key, label="Tile",
                                  operations=[dict(op="pixels", offset=len(padding), **tile)])
    assert not body and written["target"] != key
    meta, content = peer.packet("document.read", target=written["target"], **tile)
    assert meta["format"] == "rgba8" and content == pixels
    fails(7, peer.request, "document.read", target=written["target"], **tile)
    shifted = dict(tile, x=tile["x"]+4, y=tile["y"]+5, surface="composite")
    for key_name in ("offset","translate"):
        row = dict(op="layer",id=key["layer"])
        row[key_name] = [4,5]
        edit("edit",label="Nudge",operations=[row])
        if key_name == "offset":
            assert active()["offset"] == [4,5]
        assert client.packet("document.read",target=state()["target"],**shifted)[1] == pixels
        edit("history",redo=False)
        assert active()["offset"] == [0,0]
    edit("history", redo=False)
    assert client.packet("document.read", target=state()["target"], **tile)[1] != pixels
    tools = client.request("tools.list")
    assert any(r["id"] == "studio/figures/line" and r["gesture"] for r in tools["recipes"])
    spec = client.request("tools.describe", recipe="studio/figures/line")
    fails(1, client.request, "tools.describe", recipe=spec["recipe"], settings={"unknown": 123})
    edit("gesture", recipe=spec["recipe"], settings=spec["settings"], points=[[2, 8], [58, 21]],
         width=3, color=0xffff000000000000)
    edit("gesture", brush="ink-pen", points=[[4, 5], [60, 15]], width=4, color=0xffff000000000000)
    edit("erase", points=[[30, 0], [30, 42]], width=3)
    edit("fill", x=112, y=42, rgba=[25, 35, 45, 255])
    edit("filter", name="contrast", parameters={"contrast": 1, "brightness": 3})
    assert any(n["name"] == "Brightness" for n in client.request("filters.list")["effects"])
    edit("edit", operations=[dict(op="effect", name="Brightness", parameters=[])], label="Adjust")
    edit("edit", operations=[dict(op="effect", action="update", index=0, opacity=.5, enabled=False)], label="Disable")
    node = active()["effectStack"][0]
    assert not node["enabled"] and node["opacity"] == .5
    edit("edit", operations=[dict(op="effect", action="remove", index=0)], label="Remove")
    assert not active()["effectStack"]
    edit("history", redo=False)
    assert active()["effectStack"] == [node]
    edit("group", op="create", name="Group")
    group = state()["groups"][0]["id"]
    edit("group", op="opacity", id=group, value=40)
    assert state()["groups"][0]["opacity"] == 40
    edit("group", op="ungroup", id=group)
    assert not state()["groups"]


def selections(client, fails):
    def target():
        return client.request("document.get")["target"]

    def mask(x=5, y=10):
        return client.packet("document.selectionMask", target=target(), x=x, y=y, width=4, height=2)[1]

    def select(action, **values):
        client.request("document.selection", op=action, label="Edit selection", target=target(), **values)

    raw = bytes([0, 255, 255, 0, 255, 0, 0, 255])
    args = dict(op="mask", x=5, y=10, width=4, height=2, label="Select pixels", target=target())
    fails(1, lambda: client.packet("document.selection", raw[:-1], **args))
    client.packet("document.selection", raw, **args)
    assert mask() == raw
    select("move", dx=7, dy=3)
    assert mask(12, 13) == raw
    select("ellipse", center=[40, 32], radii=[8, 5], angle=15)
    assert mask(39, 31) == bytes([255]) * 8 and mask(12, 13) == bytes(8)
    select("box", center=[40, 32], radii=[5, 5], combine=2)
    assert mask(39, 31) == bytes(8)


def delivery(client, serve, fails, directory):
    def at(method, **args):
        return client.at_time(method, client.context(), **args)

    before = at("project.paper")
    fails(1, at, "project.setPaper", paper={"visible": False}, frames={"width": -10})
    assert before == at("project.paper")
    page = at("project.setPaper", paper={"rgb": 0xfedcba, "opacity": 48}, alignment={"video": 7, "light": 3},
              frames={"width": 100, "height": 60, "drawingWidth": 128, "drawingHeight": 96})
    assert page["paper"]["rgb"] == 0xfedcba and page["alignment"]["light"] == 3
    client.request("document.stroke", target=client.request("document.get")["target"],
                   points=[[2, 6, 1], [93, 32, 1]], width=3, color=0xffff000000000000)
    for fmt, ext in (("png", "png"), ("native", "dga"), ("spider", "spider"),
                     ("sxf", "sxf"), ("xdts", "xdts"), ("cut", "star"), ("clip", "clip")):
        path = directory / ("sdk-" + fmt + "." + ext)
        if fmt in ("native", "spider", "png"):
            source = {"target": client.request("document.get")["target"]}
        else:
            ctx = client.context()
            source = {"bank": "derived", "timeline": ctx["timeline"], "revision": ctx["timingRevision"]}
        started = client.request("project.export", path=str(path), format=fmt, **source)
        result = client.finish_export(started["job"])
        assert result["published"] and path.stat().st_size
        fails(5, client.request, "project.export", path=str(path), format=fmt, **source)
        with serve("commands,document.read,timeline.read", project=path) as (reader, _):
            info = reader.request("project.info")
            assert "source" not in info
            if fmt in ("sxf", "xdts", "clip", "cut"):
                assert info["timelines"] == 1
            if fmt not in ("sxf", "xdts"):
                assert (info["width"], info["height"]) == (128, 96)
        if fmt == "png":
            inserted = client.request("light.import", revision=client.lights()["revision"], owner=1,
                                      scope="drawing", path=str(path), opacity=45)
            assert client.request("project.locate", drawing=inserted["drawing"])["pinned"]
            assert client.lights()["references"][0]["opacity"] == 45
            created = at("project.importDrawing", path=str(path), bank="derived", track=0)
            film = client.request("project.locate", drawing=created["drawing"])
            assert film["position"] is None and film["dpi"] == 144 and not film["reference"]


def external_pins(client, fails, directory):
    def at(method, **args):
        return client.at_time(method, client.context(), **args)

    source = str(directory / "sdk-png.png")
    at("project.importSheet", path=str(directory / "sdk-xdts.xdts"), bank="derived")
    film = at("film.import", owner=1, stage="chief", path=source)["version"]
    assert film["image"] != 1 and film["owner"] == 1
    saved = client.request("light.import", revision=client.lights()["revision"], scope="drawing", path=source)
    old = client.context()
    first = client.request("project.drawings", limit=1)
    cursor = client.lights()["cursor"]
    pin = saved["drawing"]
    client.edit_lights(client.lights(), [dict(op="follow", mode="fixed", slot="pin", drawing=pin)])
    client.request("project.seek", drawing=2)
    page = client.lights()
    assert page["references"][0]["drawing"] == pin
    key = page["references"][0]["registration"]
    updated = at("project.updatePin", drawing=pin, version=2, path=source)["drawing"]
    assert updated != pin and old["timingRevision"] != client.context()["timingRevision"]
    fails(3, client.request, "project.drawings", revision=first["revision"], offset=first["next"])
    current = client.lights()
    assert current["references"][0]["registration"] == key
    assert current["follows"][0]["drawing"] == updated
    client.request("project.seek", drawing=3)
    assert client.lights()["references"][0]["drawing"] == updated
    assert "project.drawingsChanged" in {e["topic"] for e in client.request("events.read", cursor=cursor)["events"]}


def editable_scan(serve, fails, directory):
    root = directory / "scans"
    bank = root / "Inbetween" / "A"
    bank.mkdir(parents=True)
    (root / "take.sxf").write_bytes((directory / "sdk-sxf.sxf").read_bytes())
    image = (directory / "sdk-png.png").read_bytes()
    (bank / "A1.png").write_bytes(image)
    with serve(GRANTS, project=root) as (client, peer):
        picture = client.request("document.get")
        assert not picture["editable"]
        cursor = peer.request("events.read")["cursor"]
        material = client.request("project.editPicture", target=picture["target"])
        assert material["target"] != picture["target"] and client.request("document.get")["editable"]
        fails(3, peer.request, "document.read", target=picture["target"],
              x=0, y=0, width=1, height=1)
        assert {"document.changed", "project.drawingsChanged"} <= {
            e["topic"] for e in peer.request("events.read", cursor=cursor)["events"]}
    assert (bank / "A1.png").read_bytes() == image and not (bank / "A1.spider").exists()


def exercise(serve, fails, directory):
    with serve(GRANTS) as (one, two):
        lights(one, two, fails)
    with serve(GRANTS) as (one, two):
        prepared_tables(one, fails)
    with serve(GRANTS) as (one, two):
        inbetween(one, fails)
    with serve(GRANTS) as (one, two):
        relative_pairs(one)
        stage(one)
    with serve(GRANTS) as (one, two):
        timing(one, fails, directory)
    with serve(GRANTS) as (one, two):
        artwork(one, two, fails)
    with serve(GRANTS) as (one, two):
        plane_content(one, serve, fails, directory)
    with serve(GRANTS) as (one, two):
        selections(one, fails)
    with serve(GRANTS) as (one, two):
        delivery(one, serve, fails, directory)
    with serve(GRANTS) as (one, two):
        external_pins(one, fails, directory)
    editable_scan(serve, fails, directory)
    with serve("timeline.read,timeline.write,document.read,document.write") as (one, _):
        methods = one.request("system.describe")["methods"]
        assert "light.update" in methods and "timeline.protect" not in methods
        assert "workspace.get" not in methods and "project.export" not in methods
        fails(2, one.request, "timeline.protect", locked=False)
        fails(2, one.request, "document.protect", kind="plane", locked=False)
        fails(2, one.request, "light.import", path="missing.png")
    with serve("timeline.read") as (one, _):
        descriptor = one.request("system.describe")
        assert set(descriptor["methods"]) == set(descriptor["methodGrants"])
        assert "light.batch" not in descriptor["methods"] and "light.alignment" in descriptor["methods"]
        assert descriptor["methodGrants"]["light.page"] == ["timeline.read"]
        fails(2, one.request, "light.batch", revision=one.lights()["revision"], operations=[dict(op="clear")])
    with serve(GRANTS) as (one, _):
        one.publish("production.create", path=str(directory / "attributes.ats.json"))
        s = one.production()
        one.publish("production.metadata", project=s["project"], revision=s["revision"],
                    note="Exposure note", mouth=[dict(track=0, enabled=True)])
        report = one.request("production.report", track=0)
        assert report["note"] == "Exposure note" and report["transfer"]["mouth"]
        assert report["totals"]["total"] == 15
        fails(3, one.publish, "production.metadata", project=s["project"], revision=s["revision"], note="stale")
