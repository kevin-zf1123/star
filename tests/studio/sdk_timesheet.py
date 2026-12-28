"""Exercise the installed ATS provider and a cut-scoped companion through real helper processes."""
import json
from pathlib import Path
import shutil
import sys
import tempfile

from sdk_peer import Client, fails, serve


PLUGIN = "advanced-time-sheet"
GRANTS = ("commands,ui,services,companion,document.read,timeline.read,timeline.write,"
          "production.read,production.write,file.read,file.write")


def command(host, name):
    return host.request("commands.run", command=dict(plugin=PLUGIN, id=name, version=1), args={})


def forward(host, method, **args):
    # The test-only service forwards the request from an actual plugin activation.
    return host.request("services.call", plugin="test.link", id="request", version=1,
                        input=dict(method=method, params=dict(session=host.session, **args)))


def disconnected(peer):
    try:
        peer.context()
    except OSError:
        return
    raise AssertionError("The previous companion can still read the cut")


def check_link(host, path, project):
    client = "advanced.timesheet"
    fails(2, host.request, "companion.open", client=client)
    assert "companion.open" not in host.request("system.describe")["methods"]
    link = forward(host, "companion.open", client=client)
    assert link["session"] == host.session and link["project"] == project and Path(link["path"]) == path
    assert forward(host, "companion.open", client=client, reuse=True) == {"existing": True}
    peer = Client(link["port"], client, token=link["token"])
    fails(2, Client(peer.port, "wrong", token=link["token"]).context)
    fails(2, Client(peer.port, client, token="wrong").context)
    methods = peer.request("system.describe")["methods"]
    assert "light.add" in methods and "production.attach" in methods and "commands.run" not in methods
    assert peer.context()["project"] == project
    fails(2, peer.request, "commands.run")
    fails(2, peer.request, "production.attach", path=str(path.parent / "other.ats.json"))
    fails(2, peer.request, "production.patch")
    peer.request("project.seek", frame=4, bank="derived", track=0)
    assert host.context()["frame"] == 4
    before = host.production()
    peer.request("production.attach", path=str(path))
    assert host.production()["revision"] == before["revision"]
    # Replacing the sidecar with a different cut must fail before the host swaps its project.
    original = path.read_bytes()
    path.write_text(json.dumps(dict(json.loads(original), ProjectId="other")), encoding="utf-8")
    fails(1, peer.request, "production.attach", path=str(path))
    assert host.context()["project"] == project
    path.write_bytes(original)
    replacement = forward(host, "companion.open", client=client)
    assert replacement["token"] != link["token"]
    disconnected(peer)
    peer = Client(replacement["port"], client, token=replacement["token"])
    assert peer.context()["project"] == project
    forward(host, "companion.close")
    disconnected(peer)
    replacement = forward(host, "companion.open", client=client)
    peer = Client(replacement["port"], client, token=replacement["token"])
    assert peer.context()["project"] == project
    other = path.parent / "other.ats.json"
    other.write_bytes(original)
    host.request("production.attach", path=str(other))
    disconnected(peer)


def run(folder):
    plugins = folder / "plugins"
    shutil.copytree(sys.argv[3], plugins)
    manifest = json.loads((plugins / (PLUGIN + ".retas-plugin.json")).read_bytes())
    assert manifest["author"] == "richard" and manifest["version"] == "1.6.54"
    library = Path(sys.argv[4])
    shutil.copy2(library, plugins)
    (plugins / "probe.retas-plugin.json").write_text(json.dumps(dict(
        abi=2, id="test.link", title="Companion test", library=library.name, capabilities=GRANTS.split(","),
        contributes=[dict(kind="service", id="request", title="Probe", public=True)])), encoding="utf-8")
    extra = ("--plugins", str(plugins), "--enable-plugin", PLUGIN, "--enable-plugin", "test.link",
             "--plugin-grants", GRANTS)
    path = folder / "任务.ats.json"
    with serve(GRANTS, *extra) as (host, _):
        host.publish("production.create", path=str(path))
        assert "0 / 15" in command(host, "status")["message"]
        tasks = host.production()
        assert tasks["total"] == 15
        ids = {row["label"]: row["id"] for row in tasks["tasks"]}
        host.patch(tasks, {ids["2"]: {"complete": True}})
        command(host, "next")
        assert host.context()["task"]["id"] == ids["3"]
        assert "1 / 15" in command(host, "status")["message"]
        # A3 has a second exposure at 36. Starting there wraps once to A1.
        host.request("project.seek", bank="derived", track=0, frame=36)
        command(host, "next")
        assert host.context()["task"]["id"] == ids["1"]
        check_link(host, path, tasks["project"])
    profile = folder / "settings.json"
    profile.write_text(json.dumps({"application": "STAR", "pluginSettings": {
        PLUGIN: {"version": 1, "values": {"useFile": True, "path": str(path), "wrap": False}}}}),
        encoding="utf-8")
    with serve(GRANTS, *extra, "--settings", str(profile)) as (host, _):
        command(host, "refresh")
        assert host.production()["totals"]["finished"] == 1
        host.request("project.seek", bank="derived", track=0, frame=36)
        command(host, "next")
        assert host.context()["frame"] == 36
    with serve("commands,services,production.read", *extra) as (limited, _):
        limited.context()
        fails(2, command, limited, "refresh")
        fails(2, forward, limited, "companion.open", client="advanced.timesheet")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        run(Path(directory).resolve())
