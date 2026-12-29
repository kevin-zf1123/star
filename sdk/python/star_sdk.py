"""Python 3.10+ client for an explicitly enabled local STAR session."""

from __future__ import annotations

import argparse
import contextlib
import itertools
import json
import os
import socket
import time
import uuid
from collections.abc import Iterator

LIMIT = 1 << 20
DATA_LIMIT = 16 << 20


class Error(RuntimeError):
    def __init__(self, message: str, status: int, data: dict):
        super().__init__(message)
        self.status = status
        self.data = data


class UncertainPublication(ConnectionError):
    """The peer may have committed a write whose reply was lost."""

    def __init__(self, key: str, session: str):
        super().__init__(f"Check the receipt of publication {key} before retrying.")
        self.request_id, self.session = key, session


class IdMap:
    """Explicit reversible mapping. Save rows() as JSON in the peer's own project."""

    def __init__(self, rows=()):
        self._native = {}
        self._peer = {}
        for row in rows:
            self.bind(**row)

    def bind(self, peer: str, project: str, kind: str, native: str, external: str) -> None:
        if kind not in {"project", "person", "task"}:
            raise ValueError("Unknown binding kind")
        if not all(isinstance(v, str) and v and "\0" not in v for v in (peer, project, native, external)):
            raise ValueError("Expected nonempty IDs")
        if kind == "project" and native != project:
            raise ValueError("Project binding must identify its ATS project")
        scope = (peer, "" if kind == "project" else project, kind)
        key, inverse = (*scope, native), (*scope, external)
        if self._native.get(key, external) != external or self._peer.get(inverse, native) != native:
            raise ValueError("Ambiguous binding. Resolve both IDs explicitly before rebinding.")
        self._native[key] = external
        self._peer[inverse] = native

    def native(self, peer: str, project: str, kind: str, external: str) -> str:
        return self._peer[peer, "" if kind == "project" else project, kind, external]

    def external(self, peer: str, project: str, kind: str, native: str) -> str:
        return self._native[peer, "" if kind == "project" else project, kind, native]

    def rows(self) -> list[dict]:
        return [dict(peer=p, project=project or native, kind=k, native=native, external=external)
                for (p, project, k, native), external in self._native.items()]


class Client:
    """Issue one request per connection. Writes are never retried automatically."""

    def __init__(self, port: int, name: str, *, token: str | None = None, timeout: float = 10):
        self.port = port
        self.name = name
        self.token = os.environ["STAR_SDK_TOKEN"] if token is None else token
        self.timeout = timeout
        self.session: str | None = None
        self.origin = "client:" + name
        self._ids = itertools.count(1)

    def request(self, method: str, **args) -> dict:
        return self._exchange(method, None, args)[0]

    def packet(self, method: str, data: bytes = b"", **args) -> tuple[dict, bytes]:
        """Exchange a native JSON header and binary payload without base64 conversion."""
        if not isinstance(data, bytes) or len(data) > DATA_LIMIT:
            raise ValueError("Expected a packet of up to 16 MiB")
        return self._exchange(method, data, args)

    def _exchange(self, method: str, payload: bytes | None, args: dict) -> tuple[dict, bytes]:
        if method not in ("system.describe", "project.get") and "session" not in args:
            if self.session is None:
                self.context()
            args["session"] = self.session
        serial = next(self._ids)
        request = {"jsonrpc": "2.0", "id": serial, "method": method,
                   "params": {"token": self.token, "client": self.name, "args": args}}
        if payload is not None:
            request["params"]["bytes"] = len(payload)
        wire = json.dumps(request, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode() + b"\n"
        if len(wire) > LIMIT:
            raise ValueError("STAR request is larger than 1 MiB")
        with socket.create_connection(("127.0.0.1", self.port), self.timeout) as sock:
            sock.sendall(wire)
            if payload:
                sock.sendall(payload)
            with sock.makefile("rb") as stream:
                line = stream.readline(LIMIT + 1)
                if len(line) > LIMIT or not line.endswith(b"\n"):
                    raise ConnectionError("STAR response incomplete. Reconcile before resending a write.")
                reply = json.loads(line)
                if reply.get("jsonrpc") != "2.0" or reply.get("id") != serial:
                    raise ConnectionError("Unexpected STAR response")
                if "error" in reply:
                    error = reply["error"]
                    details = error.get("data", {})
                    raise Error(error["message"], details.get("status", error["code"]), details)
                result = reply["result"]
                if payload is None:
                    return result, b""
                size = result.get("bytes")
                if type(size) is not int or not 0 <= size <= DATA_LIMIT or not isinstance(result.get("json"), dict):
                    raise ConnectionError("Invalid STAR packet header")
                data = stream.read(size)
                if len(data) != size:
                    raise ConnectionError("Truncated STAR packet. Reconcile before resending a write.")
                return result["json"], data

    def context(self) -> dict:
        first = self.request("project.get")
        self.session = first["session"]
        self.origin = first.get("origin", "client:" + self.name)
        offset = first.get("next")
        while offset is not None:
            page = self.request("project.get", session=self.session, offset=offset,
                                selectionRevision=first["selectionRevision"])
            first["selection"]["cells"].extend(page["selection"]["cells"])
            offset = page["next"]
        if "next" in first:
            first["next"] = None
        return first

    def drawings(self, page_size: int = 128) -> list[dict]:
        """Read one coherent catalog. Runtime drawing IDs belong to this session."""
        page = self.request("project.drawings", limit=page_size)
        items = list(page["drawings"])
        while page["next"] is not None:
            page = self.request("project.drawings", offset=page["next"], limit=page_size,
                                revision=page["revision"])
            items.extend(page["drawings"])
        return items

    def lights(self, page_size: int = 128, *, drawing: int | None = None) -> dict:
        """Read all rows on the current or named table without switching drawings."""
        if self.session is None:
            self.context()
        session = self.session
        address = {"table": drawing} if drawing is not None else {}
        table = self.request("light.list", session=session, limit=page_size, **address)
        table["session"] = session
        while table["next"] is not None:
            page = self.request("light.list", session=session, owner=table["owner"] or 0,
                                revision=table["revision"], offset=table["next"], limit=page_size, **address)
            table["references"].extend(page["references"])
            table["next"] = page["next"]
        return table

    def edit_lights(self, table: dict, operations: list[dict]) -> dict:
        """Apply a single conditional transaction. Never move a change to another drawing."""
        if not table.get("session") or table["session"] != self.session:
            raise Error("Light table belongs to another session", 3, {})
        address = {"table": table["table"]} if table.get("table") else {}
        reply = self.request("light.batch", session=table["session"], owner=table["owner"] or 0,
                             revision=table["revision"], operations=operations, **address)
        return dict(reply, session=table["session"])

    def at_time(self, method: str, snapshot: dict, **args) -> dict:
        """Address the timeline that was current at context() time."""
        if not snapshot.get("session") or self.session != snapshot["session"]:
            raise Error("Timeline belongs to another session", 3, {})
        return self.request(method, session=snapshot["session"], timeline=snapshot["timeline"],
                            revision=snapshot["timingRevision"], **args)

    def finish_export(self, job: str, *, session: str | None = None) -> dict:
        """Read a publication result and release its receipt. Retain the job ID on timeout."""
        if session is None:
            session = self.session
        if not session:
            raise ValueError("Pass the session that started the export")
        until = time.monotonic() + self.timeout
        while True:
            receipt = self.request("job.poll", session=session, job=job)
            if receipt["state"] != "running":
                break
            if time.monotonic() > until:
                raise TimeoutError(f"Export {job} is still pending. Poll the same job again.")
            time.sleep(.02)
        self.request("job.release", session=session, job=job)
        if receipt["status"]:
            raise Error(receipt["result"].get("message", "Export failed"), receipt["status"], receipt)
        return receipt["result"]

    def export_frames(self, provider: dict, path: str, frames, *, bank: str | None = None,
                      track: int | None = None, options: dict | None = None) -> dict:
        """Stream composited drawings of one track to a new file. Preserve explicit blanks."""
        context = self.context()
        session = context["session"]
        bank = context["bank"] if bank is None else bank
        track = context["track"] if track is None else track
        first = self.request("timeline.get", session=session, bank=bank, track=track, first=0, count=1)
        if context["timingRevision"] != first["revision"]:
            raise Error("Timing changed", 3, {})
        doc = self.request("document.get", session=session)
        spec = dict(media="video", format="rgba8", width=doc["width"], height=doc["height"], rate=first["rate"])
        opened = self.request("stream.open", session=session, **provider, mode="encode",
                              path=path, spec=spec, options=options or {})
        key = dict(session=session, stream=opened["stream"])
        try:
            for pts, frame in enumerate(frames):
                source = dict(timeline=first["timeline"], revision=first["revision"],
                              bank=bank, track=track, frame=frame)
                self.request("stream.write", **key, pts=pts, samples=1, source=source, onBlank="transparent")
            return self.request("stream.close", **key)
        except BaseException:
            # Never retry a publication after losing its reply.
            with contextlib.suppress(Error, OSError):
                self.request("stream.cancel", **key)
            raise

    def production(self, page_size: int = 100) -> dict:
        """Read a coherent snapshot or raise STALE. Retain the first page's cursor."""
        if self.session is None:
            self.context()
        session = self.session
        first = self.request("production.get", session=session, limit=page_size)
        first["session"] = session
        while first["next"] is not None:
            page = self.request("production.get", session=session, offset=first["next"], limit=page_size,
                                revision=first["revision"])
            first["tasks"].extend(page["tasks"])
            first["next"] = page["next"]
        return first

    def publish(self, method: str, *, request: str | None = None, **args) -> dict:
        key = request or uuid.uuid4().hex
        if "session" not in args:
            if self.session is None:
                self.context()
            args["session"] = self.session
        try:
            receipt = self.request(method, request=key, **args)
            return self.receipt(key, receipt, session=args["session"])
        except (OSError, json.JSONDecodeError) as exc:
            raise UncertainPublication(key, args["session"]) from exc

    def receipt(self, key: str, receipt: dict | None = None, *, session: str | None = None) -> dict:
        if session is None:
            if self.session is None:
                self.context()
            session = self.session
        until = time.monotonic() + self.timeout
        while receipt is None or receipt["state"] == "pending":
            if time.monotonic() > until:
                raise TimeoutError(f"Publication {key} is still pending. Query its receipt.")
            time.sleep(.02)
            receipt = self.request("production.status", request=key, session=session)
        if receipt["status"]:
            raise Error(receipt.get("message", "Publication failed"), receipt["status"], receipt)
        return receipt

    def patch(self, snapshot: dict, updates: dict[str, dict], *, request: str | None = None) -> dict:
        """updates maps stable task IDs to changed fields. None removes an assignee."""
        if not snapshot.get("session") or snapshot["session"] != self.session:
            raise Error("Snapshot belongs to a different session", 3, {})
        tasks = {row["id"]: row for row in snapshot["tasks"]}
        changes = [{"id": key, "if": {field: tasks[key][field] for field in values}, "set": values}
                   for key, values in updates.items()]
        return self.publish("production.patch", session=snapshot["session"], project=snapshot["project"],
                            changes=changes, request=request)

    def changes(self, cursor: dict, *, interval: float = .25, include_self: bool = False) -> Iterator[dict]:
        """Resume after cursor. Store a yielded event's cursor only after applying it."""
        while True:
            page = self.request("events.read", cursor=cursor)
            for event in page["events"]:
                if include_self or event.get("origin") != self.origin:
                    yield dict(event, cursor={"epoch": cursor["epoch"], "seq": event["seq"]})
            cursor = page["cursor"]
            if not page["more"]:
                time.sleep(interval)

    def reconcile(self, snapshot: dict) -> dict:
        """Refresh on any production invalidation, lost cursor or changed session."""
        def fresh():
            updated = self.production()
            if updated["project"] != snapshot["project"] or not updated["project"]:
                raise Error("Different or unidentified ATS project", 3, {})
            return updated

        if self.session != snapshot.get("session"):
            self.context()
            return fresh()
        try:
            cursor = snapshot["cursor"]
            while True:
                page = self.request("events.read", cursor=cursor)
                if any(item["topic"] == "production.changed" for item in page["events"]):
                    break
                cursor = page["cursor"]
                if not page["more"]:
                    return dict(snapshot, cursor=cursor)
        except Error as exc:
            if exc.status != 3:
                raise
            ctx = self.context()
            if ctx.get("project") != snapshot["project"]:
                raise Error("Different project in focus", 3, ctx) from exc
        return fresh()


def main() -> None:
    parser = argparse.ArgumentParser(description="Query a running STAR editor")
    parser.add_argument("port", type=int)
    parser.add_argument("method", nargs="?", default="system.describe")
    parser.add_argument("params", nargs="?", type=json.loads, default={})
    parser.add_argument("--client", default="sdk.inspector")
    parser.add_argument("--watch", action="store_true")
    args = parser.parse_args()
    client = Client(args.port, args.client)
    if args.watch:
        cursor = client.request("events.read")["cursor"]
        for event in client.changes(cursor, include_self=True):
            print(json.dumps(event, ensure_ascii=False), flush=True)
    else:
        print(json.dumps(client.request(args.method, **args.params), ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
