"""Local reference peer for the Remote drawing tasks plugin. No network listener."""

from __future__ import annotations

import argparse
import contextlib
import json
import os
from pathlib import Path
import re
import sqlite3
import tempfile
import uuid

CHUNK = 1 << 20
CHECKPOINT = re.compile("[0-9a-f]{32}")


class Conflict(RuntimeError):
    """The operation was made against a different branch head or immutable object."""


def name(value):
    if not isinstance(value, str) or not value or "\0" in value or len(value.encode()) > 256:
        raise ValueError("Invalid asset, branch or revision")
    return value


def record(path: Path):
    if path.is_symlink() or not path.is_file() or path.stat().st_size > 65536:
        raise ValueError(f"Invalid outbox record {path.name}")
    value = json.loads(path.read_bytes())
    if not isinstance(value, dict):
        raise ValueError("Expected an outbox object")
    return value


def acknowledge(folder: Path, receipt: dict):
    # An interruption before this rename is safe. A repeated sync returns the
    # transaction's existing revision even if its branch has since moved.
    path = folder / "receipt.json"
    if path.exists() and record(path) == receipt:
        return
    with tempfile.NamedTemporaryFile(dir=folder, delete=False) as tmp:
        tmp.write(json.dumps(receipt, separators=(",", ":")).encode())
        tmp.flush()
        os.fsync(tmp.fileno())
    try:
        os.replace(tmp.name, path)
    finally:
        Path(tmp.name).unlink(missing_ok=True)


class Repository:
    """One private SQLite file, with independently addressable snapshot chunks."""

    def __init__(self, path: Path):
        self.db = sqlite3.connect(path, isolation_level=None)
        self.db.row_factory = sqlite3.Row
        self.db.executescript("""
            PRAGMA foreign_keys = ON;
            PRAGMA synchronous = FULL;
            CREATE TABLE IF NOT EXISTS snapshots(
                id TEXT PRIMARY KEY, asset TEXT NOT NULL, requested TEXT NOT NULL,
                base TEXT NOT NULL, size INTEGER NOT NULL, generation TEXT NOT NULL);
            CREATE TABLE IF NOT EXISTS chunks(
                snapshot TEXT REFERENCES snapshots(id), part INTEGER, payload BLOB NOT NULL,
                PRIMARY KEY(snapshot, part));
            CREATE TABLE IF NOT EXISTS revisions(
                asset TEXT, id TEXT, branch TEXT NOT NULL, requested TEXT NOT NULL,
                snapshot TEXT REFERENCES snapshots(id), parent TEXT, other TEXT, automatic INTEGER,
                PRIMARY KEY(asset,id));
            CREATE TABLE IF NOT EXISTS heads(
                asset TEXT, branch TEXT, revision TEXT NOT NULL,
                PRIMARY KEY(asset,branch), FOREIGN KEY(asset,revision) REFERENCES revisions(asset,id));
        """)

    def close(self):
        self.db.close()

    @contextlib.contextmanager
    def transaction(self):
        self.db.execute("BEGIN IMMEDIATE")
        try:
            yield
            self.db.commit()
        except BaseException:
            self.db.rollback()
            raise

    def revision(self, asset, revision):
        return self.db.execute("SELECT * FROM revisions WHERE asset=? AND id=?", (asset, revision)).fetchone()

    def head(self, asset, branch="main"):
        row = self.db.execute("SELECT revision FROM heads WHERE asset=? AND branch=?", (asset, branch)).fetchone()
        return row[0] if row else None

    def create(self, asset, base):
        name(asset)
        name(base)
        if base.startswith(("commit-", "merge-")):
            raise ValueError("Use a distinct initial revision")
        with self.transaction():
            if self.head(asset) is not None:
                raise Conflict("Asset already initialized")
            self.db.execute("INSERT INTO revisions VALUES (?,?,'main','main',NULL,NULL,NULL,0)", (asset, base))
            self.db.execute("INSERT INTO heads VALUES (?,'main',?)", (asset, base))
        return base

    def fork(self, asset, branch, base):
        name(branch)
        with self.transaction():
            if branch == "main" or self.head(asset, branch) or not self.revision(asset, base):
                raise Conflict("Unknown base or occupied branch")
            self.db.execute("INSERT INTO heads VALUES (?,?,?)", (asset, branch, base))
        return base

    def upload(self, folder: Path):
        item = record(folder / "checkpoint.json")
        key = folder.name
        asset, requested, base = (name(item[k]) for k in ("asset", "branch", "base"))
        if (not CHECKPOINT.fullmatch(key) or item["id"] != key or item["operation"] != "save-" + key
                or requested == "main" or type(item["bytes"]) is not int or item["bytes"] <= 0
                or type(item["generation"]) is not int or item["generation"] < 0):
            raise ValueError("Invalid checkpoint identity or size")
        drawing = folder / "drawing.spider"
        size = item["bytes"]
        if drawing.is_symlink() or not drawing.is_file() or drawing.stat().st_size != size:
            raise ValueError("Missing or truncated snapshot")
        row = (key, asset, requested, base, size, str(item["generation"]))
        with self.transaction(), drawing.open("rb") as source:
            old = self.db.execute("SELECT * FROM snapshots WHERE id=?", (key,)).fetchone()
            if old and tuple(old) != row:
                raise Conflict("Checkpoint ID reused for another intent")
            if not old:
                self.db.execute("INSERT INTO snapshots VALUES (?,?,?,?,?,?)", row)
            for n, offset in enumerate(range(0, size, CHUNK)):
                block = source.read(min(CHUNK, size - offset))
                if len(block) != min(CHUNK, size - offset):
                    raise ValueError("Truncated snapshot")
                if old:
                    saved = self.db.execute("SELECT payload FROM chunks WHERE snapshot=? AND part=?", (key, n)).fetchone()
                    if not saved or saved[0] != block:
                        raise Conflict("Immutable checkpoint bytes changed")
                else:
                    self.db.execute("INSERT INTO chunks VALUES (?,?,?)", (key, n, block))
            if source.read(1):
                raise ValueError("Snapshot grew while transferring")
        # A retry may include a checkpoint before its commit record. Keep a
        # previously confirmed branch update visible throughout replay.
        revision = "commit-" + key
        prior = self.revision(asset, revision)
        if prior:
            state = "committed" if prior["branch"] == requested else "forked"
            return dict(asset=asset, requested=requested, checkpoint=key, state=state,
                        branch=prior["branch"], revision=revision)
        return dict(asset=asset, requested=requested, checkpoint=key, state="stored", branch=requested, revision=None)

    def advance(self, intent, receipt):
        asset, key, requested = receipt["asset"], receipt["checkpoint"], receipt["requested"]
        operation, base = "commit-" + key, name(intent["expect"])
        if (intent["asset"] != asset or intent["checkpoint"] != key or intent["branch"] != requested
                or intent["operation"] != operation or type(intent["automatic"]) is not bool):
            raise Conflict("Commit does not address its checkpoint")
        with self.transaction():
            snapshot = self.db.execute("SELECT asset,requested,base FROM snapshots WHERE id=?", (key,)).fetchone()
            if not snapshot or requested == "main" or tuple(snapshot) != (asset, requested, base):
                raise Conflict("Commit does not match the stored asset, branch and base")
            old = self.revision(asset, operation)
            if old:
                if (old["parent"], old["requested"], old["automatic"], old["snapshot"]) != (
                        base, requested, intent["automatic"], key):
                    raise Conflict("Commit ID reused for another intent")
                branch = old["branch"]
            else:
                parent = self.revision(asset, base)
                if not parent:
                    return dict(receipt, state="pending")
                branch = requested
                # Follow an earlier automatic fork when later offline operations
                # still use the personal branch's original display name.
                if parent["requested"] == requested and parent["branch"] != requested:
                    branch = parent["branch"]
                tip = self.head(asset, branch)
                if tip and tip != base:
                    branch = "fork-" + key
                    if self.head(asset, branch):
                        raise Conflict("Automatic branch name is already taken")
                self.db.execute("INSERT INTO revisions VALUES (?,?,?,?,?,?,NULL,?)",
                                (asset, operation, branch, requested, key, base, intent["automatic"]))
                self.db.execute("INSERT INTO heads VALUES (?,?,?) ON CONFLICT(asset,branch) DO UPDATE "
                                "SET revision=excluded.revision", (asset, branch, operation))
        return dict(receipt, branch=branch, revision=operation, state="committed" if branch == requested else "forked")

    def sync(self, outbox: Path):
        """Acknowledge complete captures before advancing heads. Missing parents wait."""
        if outbox.is_symlink() or not outbox.is_dir():
            raise ValueError("Select the private outbox directory")
        receipts, waiting = {}, {}
        for folder in sorted(outbox.iterdir()):
            if not CHECKPOINT.fullmatch(folder.name) or folder.is_symlink() or not folder.is_dir():
                continue
            if not (folder / "checkpoint.json").exists():
                continue
            receipt = self.upload(folder)
            receipts[folder] = receipt
            if (folder / "commit.json").exists():
                waiting[folder] = record(folder / "commit.json")
            else:
                acknowledge(folder, receipt)
        while waiting:
            previous = len(waiting)
            for folder, intent in list(waiting.items()):
                receipt = self.advance(intent, receipts[folder])
                receipts[folder] = receipt
                acknowledge(folder, receipt)
                if receipt["state"] != "pending":
                    del waiting[folder]
            if len(waiting) == previous:
                break
        return list(receipts.values())

    def history(self, asset):
        def rows(table):
            return [dict(r) for r in self.db.execute(f"SELECT * FROM {table} WHERE asset=? ORDER BY rowid", (asset,))]
        return dict(heads=rows("heads"), revisions=rows("revisions"), checkpoints=rows("snapshots"))

    def ancestors(self, asset, tip):
        todo, seen = [tip], set()
        while todo:
            revision = todo.pop()
            if not revision or revision in seen:
                continue
            row = self.revision(asset, revision)
            if not row:
                raise Conflict("Missing revision")
            seen.add(revision)
            todo.extend((row["parent"], row["other"]))
        return seen

    def merge(self, asset, branch, expected_main, expected_tip, choice=None):
        """Join two checked heads. Divergent content needs an explicit whole-file choice."""
        with self.transaction():
            main, tip = self.head(asset), self.head(asset, branch)
            if not main or not tip or branch == "main" or (main, tip) != (expected_main, expected_tip):
                raise Conflict("Branch head changed. Compare again.")
            if tip in self.ancestors(asset, main):
                return main
            incoming = self.revision(asset, tip)["snapshot"]
            current = self.revision(asset, main)["snapshot"]
            if choice is None and main not in self.ancestors(asset, tip) and current != incoming:
                raise Conflict("Choose current or incoming after comparing the drawings")
            if choice not in (None, "current", "incoming"):
                raise ValueError("Unknown merge choice")
            selected = current if choice == "current" else incoming
            if not selected:
                raise Conflict("No snapshot on this revision")
            key = "merge-" + uuid.uuid4().hex
            self.db.execute("INSERT INTO revisions VALUES (?,?,'main','main',?,?,?,0)", (asset, key, selected, main, tip))
            self.db.execute("UPDATE heads SET revision=? WHERE asset=? AND branch='main'", (key, asset))
        return key

    def restore(self, asset, checkpoint, destination: Path):
        row = self.db.execute("SELECT size FROM snapshots WHERE id=? AND asset=?", (checkpoint, asset)).fetchone()
        if not row:
            raise Conflict("Unknown checkpoint")
        # Link only a complete new file. An occupied target is never replaced.
        with tempfile.TemporaryDirectory(dir=destination.parent) as stage:
            draft = Path(stage) / "drawing"
            with draft.open("xb") as file:
                for part in self.db.execute("SELECT payload FROM chunks WHERE snapshot=? ORDER BY part", (checkpoint,)):
                    file.write(part[0])
                if file.tell() != row[0]:
                    raise Conflict("Incomplete checkpoint")
            os.link(draft, destination)
        return str(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repository", type=Path)
    cmds = parser.add_subparsers(dest="command", required=True)
    for command, keys in (("create", "asset base"), ("sync", "outbox"), ("fork", "asset branch base"),
                          ("history", "asset"), ("restore", "asset checkpoint destination"),
                          ("merge", "asset branch expected_main expected_tip")):
        action = cmds.add_parser(command)
        for key in keys.split():
            action.add_argument(key, type=Path if key in ("outbox", "destination") else str)
        if command == "merge":
            action.add_argument("--choice", choices=["current", "incoming"])
    args = vars(parser.parse_args())
    with contextlib.closing(Repository(args.pop("repository"))) as repo:
        method = getattr(repo, args.pop("command"))
        print(json.dumps(method(**args), ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
