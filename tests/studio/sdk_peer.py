"""Loopback interoperability and ATS publication in a temporary project."""
import contextlib
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import struct
import wave
import sys
import tempfile
import time

sys.path.insert(0, sys.argv[2])
from star_sdk import Client, Error, IdMap, UncertainPublication


def fails(status, op, *args, **kwargs):
    try:
        op(*args, **kwargs)
    except Error as exc:
        if exc.status == status:
            return exc.data
        raise
    raise AssertionError(f"expected failure {status}")


@contextlib.contextmanager
def serve(grants, *extra, project=None):
    token = secrets.token_hex(32)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
    source = ["--project", str(project)] if project else ["--demo"]
    args = [sys.argv[1], *source, "--sdk-port", str(port), "--sdk-grants", grants, *extra]
    proc = subprocess.Popen(args, stdout=subprocess.PIPE, text=True, env=dict(os.environ, STAR_SDK_TOKEN=token))
    try:
        assert proc.stdout.readline().strip() == "ready"
        yield Client(port, "sheet", token=token), Client(port, "peer", token=token)
    finally:
        proc.terminate()
        proc.wait(timeout=10)


def lost_reply():
    class Interrupted(Client):
        def request(self, method, **args):
            self.called.append((method, args))
            self.session = "new"
            if method == "production.status":
                raise ConnectionError("Lost reply")
            return {"state": "pending"}

    client = Interrupted(1, "local", token="unused")
    client.called = []
    try:
        client.publish("production.create", session="first")
    except UncertainPublication as exc:
        assert exc.request_id and exc.session == "first" and len(client.called) == 2
        for _, args in client.called:
            assert args["session"] == "first" and args["request"] == exc.request_id
    else:
        raise AssertionError("Missing request ID on lost receipt")


def assignments(path):
    settings = str(path.parent / "settings")
    with serve("production.read,production.write,timeline.read,commands,events,file.read,file.write,storage",
               "--sdk-state", settings) as (one, two):
        fails(2, Client(one.port, "unauthorized", token="bad").context)
        ctx = one.context()
        assert ctx["project"] is None and ctx["drawing"]
        fails(2, one.request, "document.get")
        one.publish("production.create", path=str(path), request="create")
        first = one.production(4)
        project = first["project"]
        assert project and first["total"] == 15 and first["totals"]["unassigned"] == 15
        for person in ("alice", "bob"):
            one.publish("production.people", revision=one.production()["revision"], project=project,
                        person={"id": person, "name": person, "color": "#5414DC"})
        before = two.production(2)
        bindings = IdMap()
        bindings.bind("peer", project, "project", project, "show-42")
        bindings.bind("peer", project, "person", "alice", "artist-7")
        for i, row in enumerate(before["tasks"]):
            bindings.bind("peer", project, "task", row["id"], f"item-{i + 1}")
        bindings = IdMap(json.loads(json.dumps(bindings.rows())))
        ids = {str(i): bindings.native("peer", project, "task", f"item-{i}") for i in range(1, 16)}
        a3 = ids["3"]
        scopes = [dict(kind=k, project=project, owner=owner) for k, owner in
                  [("project", project), ("task", a3), ("person", "alice")]]
        for i, scope in enumerate(scopes):
            one.request("storage.set", scope=scope, key="linked", schema=2, value={"n": i})
            assert two.request("storage.get", scope=scope, key="linked")["value"] is None
        fails(3, one.request, "storage.get", scope=dict(scopes[0], project="unknown"), key="linked")
        fails(1, one.request, "storage.get", scope=dict(scopes[1], owner=3), key="linked")
        fails(3, one.request, "storage.get", scope=dict(scopes[2], owner="missing"), key="linked")
        try:
            bindings.bind("peer", project, "task", ids["4"], "item-3")
        except ValueError:
            pass
        else:
            raise AssertionError("duplicate inverse binding")
        result = one.request("production.resolve", revision=before["revision"], timeline=0, bank="derived",
                             cells=[{"track": 0, "frame": i} for i in (4, 5, 36)])
        assert all(cell["id"] == a3 for cell in result["cells"])
        assert one.request("project.seek", track=0, frame=5, bank="derived")["task"]["id"] == a3
        updates = {t["id"]: {"assignee": "alice"} for t in before["tasks"]}
        receipt = one.patch(before, updates, request="batch")
        assert receipt == one.patch(before, updates, request="batch")
        fails(5, one.patch, before, {a3: {"complete": True}}, request="batch")
        fails(3, one.request, "production.get", offset=1, revision=before["revision"])
        fails(3, two.request, "production.status", request="batch")
        # A peer can publish an independent field using its original snapshot and the same request ID.
        two.patch(before, {a3: {"complete": True}}, request="batch")
        conflict = fails(5, two.patch, before, {a3: {"assignee": "bob"}})
        assert conflict["details"] == {"id": a3, "field": "assignee", "current": "alice"}
        after = two.reconcile(before)
        assert after["totals"]["finished"] == 1 and after["totals"]["unassigned"] == 0
        changes = two.request("events.read", cursor=before["cursor"])["events"]
        assert [e["origin"] for e in changes if e["topic"] == "production.changed"] == ["client:sheet", "client:peer"]
        assert all(e["origin"] == "client:peer" for e in changes if e["topic"] == "production.receipt")
        fails(1, one.patch, after, {a3: {"complete": False}, ids["4"]: {"assignee": "missing"}})
        assert one.production()["totals"]["finished"] == 1
        one.patch(after, {a3: {"complete": False}, ids["4"]: {"assignee": "bob"}, ids["5"]: {"assignee": None}})
        final = two.reconcile(after)
        assert final["totals"]["finished"] == 0 and final["totals"]["unassigned"] == 1
        current = {t["id"]: t for t in final["tasks"]}
        assert current[ids["4"]]["assignee"] == "bob" and current[ids["5"]]["assignee"] is None
        assert two.reconcile(dict(final, cursor={"epoch": "expired", "seq": 1}))["tasks"] == final["tasks"]
        external = json.loads(path.read_text())
        external["Extra"] = {"test": 1234}
        path.write_text(json.dumps(external))
        fails(5, one.patch, final, {a3: {"complete": True}}, request="failed")
        assert json.loads(path.read_text()) == external
        one.request("production.attach", path=str(path))
        one.patch(one.production(), {a3: {"complete": True}})
        assert json.loads(path.read_text())["Extra"] == external["Extra"]
        old = one.context()
        fails(3, two.request, "events.read", cursor={"epoch": "old", "seq": 1})
        assert old["task"]["id"] == a3
        more = one.production()
        raw = json.loads(path.read_text())
        other = path.with_name("other.ats.json")
        other.write_text(json.dumps(dict(raw, ProjectId="other")))
        one.request("production.attach", path=str(other))
        fails(3, one.reconcile, more)
        layer = raw["Layers"][0]
        for entry in layer["Drawings"]:
            if entry["Key"] == a3:
                entry["Value"]["Label"] = "31"
        frames = {x["Key"] for x in layer["DrawingAt"] if x["Value"] == a3}
        for cue in layer["Douga"]:
            if cue["Key"] in frames:
                cue["Value"] = "31"
        path.write_text(json.dumps(raw))

    with serve("production.read,production.write,events,storage", "--sdk-state", settings,
               project=path) as (reopened, _):
        for i, scope in enumerate(scopes):
            assert reopened.request("storage.get", scope=scope, key="linked") == {"schema": 2, "value": {"n": i}}
        now = reopened.production()
        renamed = next(t for t in now["tasks"] if t["id"] == a3)
        assert renamed["matched"] and renamed["label"] == "31"
        assert bindings.external("peer", project, "task", renamed["id"]) == "item-3"
        fails(3, reopened.patch, more, {a3: {"complete": False}})
        reopened.patch(now, {a3: {"complete": False}})
    # Two IDs can share the same visible number. They retain independent
    # metadata and do not invalidate the stable binding for a different task.
    same_label = json.loads(path.read_text())
    layer = same_label["Layers"][0]
    for entry in layer["Drawings"]:
        if entry["Key"] == ids["2"]:
            entry["Value"]["Label"] = "1"
    for cue in layer["Douga"]:
        if cue["Value"] == "2":
            cue["Value"] = "1"
    path.write_text(json.dumps(same_label))
    with serve("production.read,storage", "--sdk-state", settings, project=path) as (peer, _):
        assert peer.request("storage.get", scope=scopes[1], key="linked")["value"] == {"n": 1}
        for n in ("1", "2"):
            peer.request("storage.set", scope=dict(scopes[1], owner=ids[n]), key="linked", schema=1, value=n)
        for n in ("1", "2"):
            assert peer.request("storage.get", scope=dict(scopes[1], owner=ids[n]), key="linked")["value"] == n


def media(directory):
    providers = Path(sys.argv[3])
    module = "studio.sample.media"
    frames = dict(plugin=module, id="frames", version=1)
    with serve("formats,file.read,file.write,document.read,timeline.read,commands,timeline.write",
               "--plugins", str(providers), "--enable-plugin", module, "--plugin-grants", "formats,ui") as (one, two):
        assert len(one.drawings(2)) == 15
        path = directory / "track.srv"
        ctx = one.context()
        one.request("timeline.edit", timeline=ctx["timeline"], revision=ctx["timingRevision"],
                    bank="derived", track=0, frame=5, op="blank")
        receipt = one.export_frames(frames, str(path), [0, 1, 2, 5])
        assert receipt["packets"] == 4
        wire = path.read_bytes()
        assert struct.unpack("<4sIII", wire[:16]) == (b"SRV1", 128, 96, 24)
        size = 128 * 96 * 4
        assert len(wire) == 16 + 4 * size and not any(wire[-size:])
        assert one.request("file.probe", **frames, path=str(path))["confidence"] == 1
        cancelled = directory / "failed.srv"
        fails(1, one.export_frames, frames, str(cancelled), [0, 500])
        assert not cancelled.exists()
        guide = directory / "voice.wav"
        with wave.open(str(guide), "wb") as pcm:
            pcm.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
            pcm.writeframes(b"\x01\x02" * 6)
        reader = one.request("stream.open", plugin=module, id="wave", version=1, path=str(guide), mode="decode")
        key = {"stream": reader["stream"]}
        assert reader["spec"]["rate"] == 44100
        fails(3, two.request, "stream.cancel", **key)
        fails(7, one.request, "stream.read", binary=True, **key)
        header, data = one.packet("stream.read", binary=True, **key)
        assert header["samples"] == 6 and data == b"\x01\x02" * 6
        assert one.request("stream.read", **key)["state"] == "end"
        one.request("stream.close", **key)
        exported = directory / "export.wav"
        output = one.request("stream.open", plugin=module, id="wave", version=1, mode="encode",
                             path=str(exported), spec=reader["spec"])
        buffer = data * 6000
        sent, extra = one.packet("stream.write", buffer, stream=output["stream"], pts=0, samples=len(buffer) // 2)
        assert sent["packets"] == 1 and not extra
        one.request("stream.close", stream=output["stream"])
        with wave.open(str(exported), "rb") as pcm:
            assert pcm.getframerate() == 44100 and pcm.readframes(pcm.getnframes()) == buffer


def drawing():
    providers = Path(sys.argv[3])
    module = json.loads((providers / "workbench.retas-plugin.json").read_text())
    manifest_grants = ",".join(module["capabilities"])
    with serve("document.read,document.write,commands,timeline.read,timeline.write,tools,events,services,jobs",
               "--plugins", str(providers), "--enable-plugin", module["id"],
               "--plugin-grants", manifest_grants) as (one, two):
        stats = dict(plugin=module["id"], id="stats", version=1, input={})
        assert not one.request("extensions.invoke", **stats)["inheritedToken"]
        job = one.request("job.start", **stats)
        deadline = time.monotonic() + 5
        while True:
            status = one.request("job.poll", **job)
            if status["state"] != "running":
                break
            assert time.monotonic() < deadline
            time.sleep(.01)
        assert status["status"] == 0 and not status["result"]["inheritedToken"]
        one.request("job.release", **job)
        doc = one.request("document.get")
        key = doc["target"]
        layer = key["layer"]
        edit = {"op": "layer", "id": layer, "opacity": 54}
        fails(3, one.request, "document.edit", target=key, label="invalid", operations=[edit, dict(edit, id=123456)])
        assert one.request("document.get")["layers"][0]["opacity"] == 100
        one.request("document.edit", target=key, label="two fields", operations=[edit, {"op": "layer", "id": layer, "visible": False}])
        changed = two.request("document.get")
        assert not changed["layers"][0]["visible"] and changed["layers"][0]["opacity"] == 54
        one.request("document.history", target=changed["target"], redo=False)
        original = one.request("document.get")
        assert original["layers"][0]["visible"] and original["layers"][0]["opacity"] == 100
        one.request("project.seek", drawing=2)
        one.request("project.seek", drawing=1)
        fails(3, one.request, "document.edit", target=original["target"], label="stale", operations=[edit])
        t = one.request("document.get")["target"]
        chain = [{"plugin": module["id"], "id": "pressure", "version": 1},
                 {"plugin": "star", "id": "pen", "version": 1}]
        stroke = dict(target=t, chain=chain, modifiers=0, parameters={}, width=2, color=0xffff0000000000ff)
        one.request("tools.run", phase="begin", points=[[2, 5, 1]], **stroke)
        one.request("tools.run", phase="cancel")
        assert one.request("extensions.invoke", **stats)["cancelled"] == 1
        one.request("tools.run", phase="begin", points=[[5, 8, 1]], **stroke)
        fails(1, one.request, "tools.run", phase="update", points=[[5, 8, -1]], **stroke)
        assert one.request("extensions.invoke", **stats)["cancelled"] == 2
        assert one.request("document.get")["target"] == t
        one.request("tools.run", phase="begin", points=[[5, 8, 1]], **stroke)
        one.request("tools.run", phase="end", points=[[55, 21, .8]], **stroke)
        assert one.request("document.get")["target"] != t


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        lost_reply()
        assignments(Path(folder) / "work.ats.json")
        drawing()
        media(Path(folder))
        from sdk_editing import exercise
        exercise(serve, fails, Path(folder))
    print("SDK peer publication, reconnect, partial updates, drawing transactions and gestures passed")
