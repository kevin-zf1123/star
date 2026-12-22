#include "retas/profiles.hpp"
namespace retas {
namespace {
constexpr CommandDefinition stylos_sharpen_corner{2510, "SHORTCUT_TOOLOPTION_TOGGLE_SHARPENCORNER"};
}
std::uint32_t shortcut_command_id(std::string_view name) {
    return name == stylos_sharpen_corner.name ? stylos_sharpen_corner.id : command_id(name);
}
std::string_view shortcut_command_name(std::uint32_t id) {
    return id == stylos_sharpen_corner.id ? stylos_sharpen_corner.name : command_name(id);
}
ShortcutProfile default_shortcuts() {
    ShortcutProfile result;
    result.commands.assign(factory_accelerators.begin(), factory_accelerators.end());
    for (auto t : factory_tools)
        if (t.key)
            result.tools.push_back({t.tag, t.key});
    return result;
}
ShortcutProfile decode_shortcuts(std::span<const std::uint8_t> bytes) {
    Reader r(bytes, Endian::Little);
    if (r.u32() != 0x43524143)
        throw FormatError(0, "Invalid shortcut.rac magic");
    if ((r.u16() >> 8) > 1)
        throw FormatError(4, "Unsupported shortcut.rac version");
    auto creator = r.section();
    (void)creator.u32();
    auto commands = r.section();
    const auto count = commands.i32();
    commands.require_count(count, 10);
    ShortcutProfile p;
    p.original.assign(bytes.begin(), bytes.end());
    for (int i = 0; i < count; ++i) {
        auto row = commands.section();
        auto name = row.string();
        const auto key = row.u16(), mods = row.u16();
        const auto id = shortcut_command_id(std::string_view(reinterpret_cast<const char*>(name.data()), name.size()));
        auto normalized = key;
        if (((mods & 3) || key >= 0x100) && key >= 'a' && key <= 'z')
            normalized = key - 'a' + 'A';
        if (id)
            p.commands.push_back({id, normalized, mods});
    }
    auto tools = r.section();
    const auto total = tools.i32();
    tools.require_count(total, 9);
    for (int i = 0; i < total; ++i) {
        auto row = tools.section();
        const auto tag = row.u32();
        p.tools.push_back({tag, row.u8()});
    }
    return p;
}
Bytes encode_shortcuts(const ShortcutProfile& p) {
    Writer w(Endian::Little), creator(Endian::Little), commands(Endian::Little), tools(Endian::Little);
    w.u32(0x43524143);
    w.u16(0x100);
    creator.u32(0x50414D4E);
    w.section(creator.data);
    commands.i32(static_cast<int>(p.commands.size()));
    for (auto a : p.commands) {
        Writer row(Endian::Little);
        row.string(shortcut_command_name(a.id));
        row.u16(a.key);
        row.u16(a.modifiers);
        commands.section(row.data);
    }
    w.section(commands.data);
    tools.i32(static_cast<int>(p.tools.size()));
    for (auto t : p.tools) {
        Writer row(Endian::Little);
        row.u32(t.tag);
        row.u8(t.key);
        tools.section(row.data);
    }
    w.section(tools.data);
    return w.data;
}
}  // namespace retas
