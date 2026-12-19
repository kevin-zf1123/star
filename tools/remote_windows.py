#!/usr/bin/env python3
"""SSH/SFTP transport for the user-owned Windows build checkout.

Credentials are read interactively and are never serialized. PowerShell is
uploaded with a UTF-8 BOM because this host's Cygwin SSH command transport
truncates/changes long inline and EncodedCommand arguments.
"""
import argparse
import getpass
import posixpath
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STAGE = "C:/Users/Public/retas_codex_ascii/rebuild"


def cygwin(path):
    path = path.replace("\\", "/")
    return "/cygdrive/" + path[0].lower() + path[2:] if path[1:3] == ":/" else path


def literal(value):
    return "'" + str(value).replace("'", "''") + "'"


def mkdirs(sftp, path):
    current = "/"
    for piece in path.strip("/").split("/"):
        current = posixpath.join(current, piece)
        try:
            sftp.stat(current)
        except FileNotFoundError:
            sftp.mkdir(current)


def run_script(client, sftp, name, script, x86=False):
    remote = STAGE + "/" + name + ".ps1"
    mkdirs(sftp, cygwin(STAGE))
    preamble = "$ErrorActionPreference='Stop'\n[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)\n"
    wrapped = preamble + "try {\n" + script + "\nWrite-Output 'RETAS_REMOTE_RESULT=0'\n} catch {\nWrite-Output ($_ | Out-String)\nWrite-Output 'RETAS_REMOTE_RESULT=1'\nexit 1\n}\n"
    with sftp.file(cygwin(remote), "wb") as output:
        output.write(wrapped.encode("utf-8-sig"))
    channel = client.get_transport().open_session(timeout=20)
    shell = "C:/Windows/SysWOW64/WindowsPowerShell/v1.0/powershell.exe" if x86 else "powershell.exe"
    channel.exec_command(shell + " -NoProfile -ExecutionPolicy Bypass -File " + remote)
    received = bytearray()
    while True:
        if channel.recv_ready():
            chunk = channel.recv(65536)
            received.extend(chunk)
            sys.stdout.write(chunk.decode("utf-8", "replace"))
            sys.stdout.flush()
        if channel.recv_stderr_ready():
            sys.stderr.write(channel.recv_stderr(65536).decode("utf-8", "replace"))
            sys.stderr.flush()
        if channel.exit_status_ready() and not channel.recv_ready() and not channel.recv_stderr_ready():
            break
        time.sleep(0.1)
    result = channel.recv_exit_status()
    channel.close()
    # The host's minimal SSH shell can return zero even when PowerShell fails.
    return result if result else (0 if b"RETAS_REMOTE_RESULT=0" in received else 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", required=True, help="Windows SSH host name")
    ap.add_argument("--user", required=True, help="Windows account for the build checkout")
    ap.add_argument("--project", help="Windows checkout path (default: C:/Users/<user>/document/code/star)")
    sub = ap.add_subparsers(dest="action", required=True)
    sub.add_parser("setup")
    sync = sub.add_parser("sync")
    sync.add_argument("--build", action="store_true", help="Build and test the synchronized commit")
    sync.add_argument("--deploy", action="store_true", help="Build, test and deploy the synchronized commit")
    sub.add_parser("build")
    sub.add_parser("deploy")
    run = sub.add_parser("run")
    run.add_argument("script", type=Path)
    run.add_argument("--x86", action="store_true", help="Use 32-bit PowerShell for legacy module inspection")
    fetch = sub.add_parser("get", help="Download a test artifact through SFTP")
    fetch.add_argument("remote")
    fetch.add_argument("path", type=Path)
    upload = sub.add_parser("put", help="Upload a test artifact through SFTP")
    upload.add_argument("path", type=Path)
    upload.add_argument("remote")
    args = ap.parse_args()
    try:
        import paramiko
    except ImportError:
        ap.error("Install the optional paramiko package to use remote Windows commands")
    password = getpass.getpass("Windows SSH password: ")
    client = paramiko.SSHClient()
    client.load_system_host_keys()
    client.connect(args.host, username=args.user, password=password, look_for_keys=False, allow_agent=False, timeout=15)
    del password
    project = args.project or "C:/Users/" + args.user + "/document/code/star"
    try:
        with client.open_sftp() as sftp:
            if args.action == "get":
                args.path.parent.mkdir(parents=True, exist_ok=True)
                sftp.get(cygwin(args.remote), str(args.path))
                print("DOWNLOADED", args.path)
                return 0
            elif args.action == "put":
                destination = cygwin(args.remote)
                mkdirs(sftp, posixpath.dirname(destination))
                sftp.put(str(args.path), destination)
                print("UPLOADED", args.remote)
                return 0
            elif args.action == "run":
                script = args.script.read_text(encoding="utf-8-sig")
            elif args.action == "sync":
                dirty = subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT)
                if dirty:
                    raise RuntimeError("Commit the reviewed source changes before synchronizing.")
                branch = subprocess.check_output(["git", "symbolic-ref", "--short", "HEAD"], cwd=ROOT, text=True).strip()
                commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
                bundle = ROOT / ".sync" / "source.bundle"
                bundle.parent.mkdir(exist_ok=True)
                subprocess.run(["git", "bundle", "create", "--quiet", str(bundle), branch], cwd=ROOT, check=True)
                mkdirs(sftp, cygwin(STAGE))
                sftp.put(str(bundle), cygwin(STAGE + "/source.bundle"))
                script = (
                    "$git='C:/Program Files/Git/cmd/git.exe'\n"
                    "$project=" + literal(project) + "\n"
                    "if (Test-Path (Join-Path $project '.git')) {\n"
                    "  $dirty=& $git -C $project status --porcelain\n"
                    "  if ($dirty) { throw 'Remote checkout has local changes.' }\n"
                    "  & $git -C $project fetch " + literal(STAGE + "/source.bundle") + " " + literal(branch) + "\n"
                    "  if ($LASTEXITCODE -ne 0) { throw 'Git fetch failed.' }\n"
                    "  & $git -C $project merge --ff-only FETCH_HEAD\n"
                    "} else {\n"
                    "  if ((Test-Path $project) -and @(Get-ChildItem -Force $project | Where-Object Name -ne '.deps').Count) { throw 'Nonempty destination is not a Git checkout.' }\n"
                    "  $bootstrap=Join-Path $project '.deps'\n"
                    "  if (Test-Path $bootstrap) {\n"
                    "    & $git -C $project init\n"
                    "    & $git -C $project fetch " + literal(STAGE + "/source.bundle") + " " + literal(branch) + "\n"
                    "    & $git -C $project checkout -b " + literal(branch) + " FETCH_HEAD\n"
                    "  } else { & $git clone --branch " + literal(branch) + " " + literal(STAGE + "/source.bundle") + " $project }\n"
                    "}\n"
                    "if ($LASTEXITCODE -ne 0) { throw 'Git synchronization failed.' }\n"
                    "$actual=& $git -C $project rev-parse HEAD\n"
                    "if ($actual -ne " + literal(commit) + ") { throw 'Commit mismatch.' }\n"
                    "  & $git -C $project submodule update --init -- external/photospider external/spiderUI\n"
                    "if ($LASTEXITCODE -ne 0) { throw 'STAR submodule checkout failed.' }\n"
                    "Write-Output ('SYNC_OK '+$actual)\n"
                )
                if args.build and not args.deploy:
                    script += (ROOT / "tools/windows/build.ps1").read_text(encoding="utf-8-sig") + "\n"
                if args.deploy:
                    script += (ROOT / "tools/windows/deploy.ps1").read_text(encoding="utf-8-sig") + "\n"
            else:
                script = (ROOT / "tools" / "windows" / (args.action + ".ps1")).read_text(encoding="utf-8-sig")
            code = run_script(client, sftp, args.action, "$project=" + literal(project) + "\n" + script,
                              x86=getattr(args, "x86", False))
            return code
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
