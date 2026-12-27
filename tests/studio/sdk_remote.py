"""Exercise the isolated plugin against an offline reference repository."""
from contextlib import closing
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from sdk_peer import serve, fails
from star_remote import Conflict, Repository


def expect(kind, op, *args):
    try:
        op(*args)
    except kind:
        return
    raise AssertionError(f"Expected {kind.__name__}")


def run(folder):
    outbox = folder / "outbox"
    os.environ["STAR_REMOTE_OUTBOX"] = str(outbox)
    providers = Path(sys.argv[3])
    module = "studio.sample.remote"
    grants = "ui,commands,document.read,events,file.read,file.write"
    extras = ("--plugins", str(providers), "--enable-plugin", module, "--plugin-grants", grants)
    asset = "cut/A3"
    branches = folder / "branches.db"
    with serve("commands,document.read,file.read", *extras) as (limited, _):
        for key, args in [("bind", dict(asset=asset, branch="artist", base="C17")),
                          ("queue", {}), ("commit", {}), ("unbind", {})]:
            destination = dict(plugin=module, id=key, version=1)
            fails(2, limited.request, "commands.run", command=destination, args=args)
            fails(2, limited.request, "extensions.invoke", **destination, input=args)
        assert not outbox.exists() or not any(outbox.iterdir())
        assert not limited.request("commands.run", command=dict(plugin=module, id="status", version=1), args={})["bound"]
    # A configured outbox must win even if the optional environment fallback is unusable.
    blocked = folder / "not-a-folder"
    blocked.write_text("keep me")
    selected = folder / "个人 发件目录"
    selected.mkdir()
    profile = folder / "settings.json"
    profile.write_text(json.dumps({"application": "STAR", "pluginSettings": {
        module: {"version": 1, "values": {"outbox": str(selected), "automatic": False}}}}))
    os.environ["STAR_REMOTE_OUTBOX"] = str(blocked)
    with serve(grants, *extras, "--settings", str(profile)) as (configured, _):
        def run_configured(key, **args):
            return configured.request("commands.run", command=dict(plugin=module, id=key, version=1), args=args)
        assert run_configured("bind", branch="artist", base="C17", asset=asset)["bound"]
        captured = run_configured("queue")["checkpoint"]
        assert (selected / captured / "drawing.spider").is_file()
        assert blocked.read_text() == "keep me"
    os.environ["STAR_REMOTE_OUTBOX"] = str(outbox)
    with serve(grants + ",document.write", *extras) as (editor, _):
        def command(key, **args):
            return editor.request("commands.run", command=dict(plugin=module, id=key, version=1), args=args)

        def change(n):
            t = editor.request("document.get")["target"]
            editor.request("document.edit", target=t, label="Proof", operations=[dict(op="layer", id=t["layer"], opacity=n)])

        def bind(base="C17"):
            assert command("bind", branch="drawing", base=base, asset=asset)["bound"]

        def queue():
            return command("queue")["checkpoint"]

        def commit():
            checkpoint = queue()
            assert command("commit")["committed"] == checkpoint
            return checkpoint

        assert not command("status")["bound"]
        bind()
        one = queue()
        with closing(Repository(branches)) as repo:
            repo.create(asset, "C17")
            assert repo.sync(outbox)[0]["state"] == "stored"
            assert not repo.head(asset, "drawing") and repo.head(asset) == "C17"
            assert command("status")["receipt"]["state"] == "stored"
        command("commit")
        change(75)
        two = commit()
        # The peer is offline for both commits. The second depends on the first.
        with closing(Repository(branches)) as repo:
            receipts = repo.sync(outbox)
            assert all(r["state"] == "committed" for r in receipts)
            assert repo.head(asset, "drawing") == "commit-" + two
            assert command("status")["receipt"]["revision"] == "commit-" + two
            snapshot = repo.history(asset)
            assert len(snapshot["revisions"]) == 3 and len(snapshot["checkpoints"]) == 2
            (outbox / one / "receipt.json").unlink()
            assert repo.sync(outbox) == receipts and repo.history(asset) == snapshot
            # Replay the snapshot alone, after the original commit was published.
            intent_path = outbox / one / "commit.json"
            intent = json.loads(intent_path.read_text())
            intent_path.unlink()
            assert repo.sync(outbox) == receipts
            intent_path.write_text(json.dumps(intent))
            stored = next(r for r in receipts if r["checkpoint"] == one)
            for wrong in ("other-branch", "main"):
                expect(Conflict, repo.advance, dict(intent, branch=wrong), dict(stored, requested=wrong))
            repo.create("other", "C17")
            expect(Conflict, repo.advance, dict(intent, asset="other"), dict(stored, asset="other"))
            expect(Conflict, repo.advance, dict(intent, expect="other"), stored)
            assert repo.head("other") == "C17" and not repo.head("other", "drawing")
            assert repo.fork(asset, "archive", "commit-" + one) == "commit-" + one
            # Another client starts from the old head. Never erase the first client's work.
            bind()
            change(42)
            three = commit()
            change(22)
            four = commit()
            repo.sync(outbox)
            fork = "fork-" + three
            received = command("status")["receipt"]
            assert received["branch"] == fork and received["state"] == "forked"
            assert repo.head(asset, "drawing") == "commit-" + two
            assert repo.head(asset, fork) == "commit-" + four
            main = repo.merge(asset, "drawing", "C17", "commit-" + two)
            expect(Conflict, repo.merge, asset, fork, "C17", "commit-" + four, "incoming")
            expect(Conflict, repo.merge, asset, fork, main, "commit-" + four)
            merged = repo.merge(asset, fork, main, "commit-" + four, "incoming")
            record = repo.revision(asset, merged)
            assert record["parent"] == main and record["other"] == "commit-" + four and record["snapshot"] == four
            assert repo.merge(asset, fork, merged, "commit-" + four) == merged
            restored = folder / "restored.spider"
            repo.restore(asset, two, restored)
            assert restored.read_bytes() == (outbox / two / "drawing.spider").read_bytes()
            expect(FileExistsError, repo.restore, asset, four, restored)
            assert not command("unbind")["bound"]
            assert not command("status")["bound"]
            bind("unknown-base")
            pending = commit()
            repo.sync(outbox)
            assert command("status")["receipt"]["state"] == "pending"
            assert not repo.revision(asset, "commit-" + pending)
            # Incomplete local writes are never consumed. Reusing an immutable
            # operation ID with other bytes is a hard conflict, even at equal size.
            partial = outbox / ("f" * 32)
            partial.mkdir()
            (partial / "drawing.part").write_bytes(b"partial")
            assert len(repo.sync(outbox)) == 5
            payload = outbox / three / "drawing.spider"
            changed = bytearray(payload.read_bytes())
            changed[-1] ^= 1
            payload.write_bytes(changed)
            expect(Conflict, repo.sync, outbox)
    with serve("document.read", project=restored) as (reader, _):
        assert reader.request("document.get")["layers"][0]["opacity"] == 75
    result = subprocess.run([sys.executable, "-B", str(Path(sys.argv[2]) / "star_remote.py"),
                             str(branches), "history", asset], check=True, capture_output=True, text=True)
    assert len(json.loads(result.stdout)["checkpoints"]) == 5


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        run(Path(temp))
    print("Remote plugin checkpoint transfer, replay, fork, checked merge and restore passed")
