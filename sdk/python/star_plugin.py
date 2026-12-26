"""Create an ABI 2 command module or package exactly one verified module for STAR."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import zipfile

PROJECT = """cmake_minimum_required(VERSION 3.25)
project(StarExtension LANGUAGES C)
find_package(RetasSDK 1.1 CONFIG REQUIRED)
add_library(extension MODULE extension.c)
target_compile_features(extension PRIVATE c_std_11)
target_compile_definitions(extension PRIVATE RETAS_PLUGIN_IMPLEMENTATION)
target_link_libraries(extension PRIVATE RetasSDK::Plugin)
set_target_properties(extension PROPERTIES PREFIX "" OUTPUT_NAME "MODULE_NAME"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins")
file(GENERATE OUTPUT "$<TARGET_FILE_DIR:extension>/MODULE_NAME.retas-plugin.json"
  INPUT "${CMAKE_CURRENT_SOURCE_DIR}/extension.json.in")
"""

SOURCE = """#include <retas/star.h>

static int32_t RETAS_CALL inspect(void* state, const star_packet_v2* input,
                                  star_reply_v2 reply, void* output) {
    const star_host_v2* host = state;
    static const char text[] = "{\\"method\\":\\"project.get\\",\\"params\\":{}}";
    const star_packet_v2 request = {text, sizeof(text) - 1, 0, 0};
    (void)input;
    return host->call(host->user, &request, reply, output);
}

RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* result) {
    if (!host || host->size < sizeof(*host) || host->abi != STAR_ABI_V2 ||
        !result || result->size < sizeof(*result))
        return RETAS_INVALID;
    result->size = sizeof(*result);
    result->abi = STAR_ABI_V2;
    result->user = (void*)host;
    result->invoke = inspect;
    result->shutdown = 0;
    return RETAS_OK;
}
"""


def create(folder: Path, plugin: str) -> None:
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,95}", plugin) or plugin == "star":
        raise ValueError("Use an identifier such as studio.example.inspect")
    manifest = {"abi": 2, "id": plugin, "title": plugin, "version": 1,
                "library": "$<TARGET_FILE_NAME:extension>",
                "capabilities": ["commands", "document.read"],
                "contributes": [{"kind": "command", "id": "inspect", "title": "Inspect project", "public": True}]}
    folder.mkdir(parents=True, exist_ok=False)
    (folder / "CMakeLists.txt").write_text(PROJECT.replace("MODULE_NAME", plugin), encoding="utf-8")
    (folder / "extension.c").write_text(SOURCE, encoding="utf-8")
    (folder / "extension.json.in").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def package(manifest: Path, output: Path, host: str) -> None:
    if manifest.is_symlink() or not manifest.name.endswith(".retas-plugin.json"):
        raise ValueError("Select a regular STAR manifest")
    folder = manifest.parent.resolve()
    check = subprocess.run([host, "--check", "--plugins", str(folder)], check=True, capture_output=True)
    raw = manifest.read_bytes()
    item = json.loads(raw)
    if item not in json.loads(check.stdout):
        raise ValueError("Manifest changed after checking")
    library = folder / item["library"]
    if library.is_symlink() or library.resolve(strict=True).parent != folder or not library.is_file():
        raise ValueError("Module must be a regular sibling of its manifest")
    with zipfile.ZipFile(output, "x", compression=zipfile.ZIP_DEFLATED) as bundle:
        bundle.writestr(manifest.name, raw)
        bundle.write(library, library.name)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_subparsers(dest="action", required=True)
    init = action.add_parser("new")
    init.add_argument("folder", type=Path)
    init.add_argument("plugin")
    pack = action.add_parser("pack")
    pack.add_argument("manifest", type=Path)
    pack.add_argument("output", type=Path)
    pack.add_argument("--host", default="star_sdk_host")
    args = parser.parse_args()
    if args.action == "new":
        create(args.folder, args.plugin)
    else:
        package(args.manifest, args.output, args.host)


if __name__ == "__main__":
    main()
