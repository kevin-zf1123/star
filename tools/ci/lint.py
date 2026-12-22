"""Check or format STAR's handwritten C, C++ and Objective-C++ sources."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ROOTS = ("include", "src", "sdk", "tests", "tools")
EXTENSIONS = ("c", "h", "cc", "cpp", "hpp", "cxx", "hxx", "mm")


def sources(paths):
    tracked = subprocess.check_output(
        ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", *paths],
        cwd=ROOT,
    )
    for name in tracked.split(b"\0"):
        if not name:
            continue
        path = Path(os.fsdecode(name))
        if path.parts[0] not in ROOTS or path.suffix[1:] not in EXTENSIONS:
            continue
        if path.as_posix() == "include/retas/registry.hpp":
            continue
        if path.parts[0] == "tests" and ("fixtures" in path.parts or "fixture" in path.stem):
            continue
        if (ROOT / path).is_file() and not (ROOT / path).is_symlink():
            yield path.as_posix()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--all", action="store_true", help="Select all handwritten sources")
    parser.add_argument("paths", nargs="*", help="Repository-relative files or directories")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--format", action="store_true", help="Apply clang-format only")
    mode.add_argument("--check-format", action="store_true", help="Check formatting only")
    mode.add_argument("--lint", action="store_true", help="Run cpplint only")
    parser.add_argument("--summary", action="store_true", help="Group cpplint findings by category")
    args = parser.parse_args()
    if args.summary and (args.format or args.check_format):
        parser.error("--summary requires a cpplint run")
    if args.all == bool(args.paths):
        parser.error("Select paths or --all")
    files = sorted(set(sources(ROOTS if args.all else args.paths)))
    if not files:
        parser.error("No handwritten source files matched")
    print(f"Selected {len(files)} source files", flush=True)
    jobs = min(4, os.cpu_count() or 1)
    ok = True
    if not args.lint:
        version = subprocess.check_output(["clang-format", "--version"], text=True)
        if not re.search(r"version 21\.", version):
            parser.error("Use clang-format 21")

        def format_group(batch):
            action = ["-i"] if args.format else ["--dry-run", "--Werror"]
            return subprocess.run(["clang-format", "--style=file", *action, "--", *batch], cwd=ROOT).returncode

        with ThreadPoolExecutor(max_workers=jobs) as pool:
            results = list(pool.map(format_group, (files[i:i + 40] for i in range(0, len(files), 40))))
        ok = not any(results)
    if not (args.format or args.check_format):
        # Bound the command line on Windows, including long source paths.
        categories = Counter()
        affected = set()
        for start in range(0, len(files), 100):
            cmd = [sys.executable, "-m", "cpplint", "--quiet", "--extensions=" + ",".join(EXTENSIONS)]
            run = subprocess.run(cmd + files[start:start + 100], cwd=ROOT, text=True, errors="replace",
                                 capture_output=args.summary)
            if run.returncode:
                ok = False
            if args.summary:
                for line in (run.stderr + run.stdout).splitlines():
                    issue = re.match(r"(.+?):\d+:.*\s+\[([\w/+-]+)\] \[\d+\]$", line)
                    if issue:
                        affected.add(issue[1])
                        categories[issue[2]] += 1
                    elif not line.startswith(("Done processing ", "Total errors found:")):
                        print(line, file=sys.stderr)
        if args.summary:
            print(f"{sum(categories.values())} cpplint findings in {len(affected)} files")
            for category, count in categories.most_common():
                print(f"{count:7d}  {category}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
