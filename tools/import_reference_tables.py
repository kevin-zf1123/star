#!/usr/bin/env python3
"""Materialize public identifiers from authoritative English tables."""
import argparse
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('defaults', type=Path, help='Markdown command and tool table')
    parser.add_argument('remaining', type=Path, help='Markdown table of additional command IDs')
    args = parser.parse_args()
    defaults = args.defaults.read_text(encoding='utf-8')
    remaining = args.remaining.read_text(encoding='utf-8')
    commands, shortcuts, tools = {}, [], []
    for line in defaults.splitlines():
        match = re.match(r'\| \d+ \| `0x[0-9A-F]+` / (\d+) \| `([^`]+)` \| `([^`]+)` \| (\d+) \|', line)
        if match:
            ident, name, key, mods = match.groups()
            commands[int(ident)] = name
            shortcuts.append((int(ident), int(key,16) if key.startswith('0x') else ord(key), int(mods)))
        match = re.match(r'\| `0x[0-9A-F]+` / (\d+) \| `(SHORTCUT_[^`]+)` \|', line)
        if match:
            commands[int(match[1])] = match[2]
        match = re.match(r'\| (\d+) \| `([^`]+)` \| `sub_[^`]+` \| ([^|]+) \| `([^`]+)` / `(0x[0-9A-F]+)` \|', line)
        if match:
            index, key, name, tag, ident = match.groups()
            tools.append((int(ident,16), 0 if key=='0' else ord(key), tag, name.strip()))
    for line in remaining.splitlines():
        match = re.match(r'\| \d+ \| \d+ \| `0x[0-9A-F]+` \| (\d+) \| `([^`]+)` \|', line)
        if match:
            commands[int(match[1])] = match[2]
    assert (len(commands),len(shortcuts),len(tools))==(247,67,34), (len(commands),len(shortcuts),len(tools))
    commands = {k:v for k,v in commands.items() if v not in ('HELP_REINPUT_SERIAL','HELP_RECHECK_SERIAL')}
    output = ['// Generated from authoritative PaintMan command and shortcut tables.', '// Reproduce with tools/import_reference_tables.py <defaults.md> <commands.md>.', '#pragma once', '#include <array>', '#include <cstdint>', '#include <string_view>', 'namespace retas {', 'struct CommandDefinition { std::uint32_t id; std::string_view name; };', 'struct Accelerator { std::uint32_t id; std::uint16_t key, modifiers; };', 'struct ToolDefinition { std::uint32_t tag; std::uint8_t key; std::string_view mnemonic, name; };', 'inline constexpr std::array<CommandDefinition,245> commands{{']
    output += [f'    {{{key}, "{name}"}},' for key,name in sorted(commands.items())]
    output += ['}};', 'inline constexpr std::array<Accelerator,67> factory_accelerators{{']
    output += [f'    {{{ident}, {key}, {mods}}},' for ident,key,mods in shortcuts]
    output += ['}};', 'inline constexpr std::array<ToolDefinition,34> factory_tools{{']
    output += [f'    {{0x{ident:08X}, {key}, "{tag}", "{name}"}},' for ident,key,tag,name in tools]
    output += ['}};', 'inline std::string_view command_name(std::uint32_t id) { for(auto c:commands)if(c.id==id)return c.name;return {}; }', 'inline std::uint32_t command_id(std::string_view name) { for(auto c:commands)if(c.name==name)return c.id;return 0; }', '}', '']
    (ROOT/'include/retas/registry.hpp').write_text('\n'.join(output))
    print('Imported 245 command identities, 67 default accelerators and 34 tool registrations.')

if __name__=='__main__':
    main()
