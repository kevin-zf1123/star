#!/usr/bin/env python3
"""Compile translated Studio messages to interoperable UTF-8 MessagePack maps."""
import argparse
import json
from pathlib import Path
import re
import msgpack


def unique(entries):
    result = dict(entries)
    if len(result) != len(entries):
        raise ValueError("Duplicate translation key")
    return result


def fields(text):
    return sorted(re.findall(r"\{[a-zA-Z0-9_]+\}", text))


def compile_catalogs(paths, output):
    output.mkdir(parents=True, exist_ok=True)
    catalogs = {p.stem: json.loads(p.read_text(encoding="utf-8"), object_pairs_hook=unique) for p in paths}
    reference = catalogs["zh-Hans"]
    for language, translations in catalogs.items():
        if translations.keys() != reference.keys():
            raise ValueError(f"Mismatched keys in {language}: {translations.keys() ^ reference.keys()}")
        for key, text in translations.items():
            if not isinstance(text, str) or fields(text) != fields(reference[key]):
                raise ValueError(f"Invalid translation {language}/{key}")
        packed = msgpack.packb(translations, use_bin_type=True)
        path = output / (language + ".msgpack")
        path.write_bytes(packed)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("output", type=Path)
    cli.add_argument("catalogs", type=Path, nargs="+")
    args = cli.parse_args()
    compile_catalogs(args.catalogs, args.output)
