# Remote drawing tasks

[中文](remote.zh.md) · [Launch guide](README.md) · [Plugin](examples/remote.cpp) · [Local reference peer](python/star_remote.py)

STAR captures a drawing on save. The optional `studio.sample.remote` plugin associates the capture with a personal branch and writes to a private outbox. The local Python peer stores the checkpoint in SQLite and advances a branch only after a separate commit request.

```text
drawing save -> frozen Spider snapshot -> checkpoint.json -> sync -> stored
                                          commit.json -> sync -> personal head
                                                checked merge -> main
```

## Try the plugin

Build the examples as described in the [launch guide](README.md). Use Python 3.10 or later and put the host executables on PATH. This shell example creates a private temporary directory. The last line prints its path. The queue and the repository remain there for inspection.

```sh
set -eu
export STAR_REMOTE_OUTBOX="$(mktemp -d)"
repo="$STAR_REMOTE_OUTBOX/review.db"
python3 python/star_remote.py "$repo" create A3 C17
star_sdk_host --demo --plugins build/client/providers --enable-plugin studio.sample.remote \
  --plugin-grants ui,commands,document.read,events,file.read,file.write \
  --sdk-grants commands,document.read,file.read,file.write <<'JSON'
{"method":"commands.run","params":{"command":{"plugin":"studio.sample.remote","id":"bind","version":1},"args":{"asset":"A3","branch":"artist","base":"C17"}}}
{"method":"commands.run","params":{"command":{"plugin":"studio.sample.remote","id":"queue","version":1},"args":{}}}
{"method":"commands.run","params":{"command":{"plugin":"studio.sample.remote","id":"commit","version":1},"args":{}}}
JSON
python3 python/star_remote.py "$repo" sync "$STAR_REMOTE_OUTBOX"
python3 python/star_remote.py "$repo" history A3
printf '%s\n' "$STAR_REMOTE_OUTBOX"
```

In the same shell, join the two revisions and restore the resulting drawing to a new file.

```sh
PYTHONPATH=python python3 - "$repo" "$STAR_REMOTE_OUTBOX/restored.spider" <<'PY'
from contextlib import closing
from pathlib import Path
import sys
from star_remote import Repository

with closing(Repository(Path(sys.argv[1]))) as repo:
    tip = repo.head("A3", "artist")
    assert tip and repo.head("A3") == "C17"
    merged = repo.merge("A3", "artist", "C17", tip)
    row = repo.revision("A3", merged)
    assert (row["parent"], row["other"]) == ("C17", tip)
    repo.restore("A3", row["snapshot"], Path(sys.argv[2]))
PY
```

Enable the plugin with `ui,commands,document.read,events,file.read,file.write`. In **Settings > Plugins > Remote drawing tasks > Outbox and commits**, choose an existing private outbox. Leave the field empty to use `STAR_REMOTE_OUTBOX` from the launch environment. The plugin resolves the folder when binding a drawing. Rebind to change the destination of future captures. Open its panel and choose **Bind remote asset**. Enter an asset ID, a personal branch and a base revision. Create the asset in the reference repository with the same base. Bindings are per activation, cut and drawing. Use `unbind` to stop capturing future saves. Already accepted captures keep the previous binding.

| Action | Durable effect |
| --- | --- |
| Save the drawing | The save intent freezes a snapshot. Local disk publication has its own outcome. STAR sends a begin event and up to 1 MiB per chunk. The plugin publishes `drawing.spider` before `checkpoint.json`. |
| `queue` | Capture a snapshot immediately without a local document save. The native packet limit is 16 MiB. Use regular Save for larger drawings. |
| `commit` | Queue `commit.json` for the latest completed save if the drawing is still current. With **Commit when idle** enabled, the plugin also queues a commit after the configured idle time of 5 to 300 seconds, default 30. It keeps older snapshots without advancing from them. |
| `status` | Report the current binding and the newest local capture and commit. `receipt` reflects the local peer's last acknowledgment, or null before sync. |
| `sync` | Store complete snapshots first. Apply commits in dependency order. An unknown parent leaves the operation pending for the next sync. Replaying a committed ID with identical data returns the same revision. |
| `fork` | Create a named branch from an existing revision. Concurrent edits against a stale personal head are kept on a new branch. Later dependent commits follow that branch. |
| `merge` | Verify the expected main revision and personal tip together. The result has two parents. After divergence, explicitly choose `current` or `incoming` for the whole drawing. Changed heads require a new comparison. |
| `history` and `restore` | Inspect all stored checkpoints and committed revisions for an asset. Restore any checkpoint into a new file without modifying the open cut or an existing destination. |

## Boundaries

The reference peer works with a private local SQLite file. Run `sync` explicitly. It opens no network listener and implements no server authentication or per-user access controls. A production transport must authenticate callers, enforce asset permissions and transfer the snapshots and receipts. Keep the repository and outbox private. A remote branch label supplies no local file path.

A snapshot shares materialized drawing content, excluding private object parameters and their original planes. The peer treats image bytes as opaque. It has no automatic CEL or DGA merge by layer, pixel or stroke. The outbox retains acknowledged snapshots. Its space use grows with every capture. The helper may stop before an incomplete capture is published. Only consume directories containing a complete `checkpoint.json`.
