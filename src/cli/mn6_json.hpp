#pragma once
#include "retas/mn6_archive.hpp"
#include <ostream>

namespace retas::cli_detail {
inline void mn6_json(std::ostream& out, const Mn6Archive& a) {
    const auto hex = [&](const Bytes& value) {
        out << '"';
        for (auto c : value)
            out << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
        out << '"';
    };
    const auto bits = [&](std::uint64_t value) {
        out << '"';
        for (int i = 60; i >= 0; i -= 4)
            out << "0123456789abcdef"[(value >> i) & 15];
        out << '"';
    };
    const auto bytes = [&](const char* key, const Bytes& value) {
        out << ",\"" << key << "\":";
        hex(value);
    };
    const auto number = [&](const char* key, auto value) { out << ",\"" << key << "\":" << value; };
    const auto floating = [&](const char* key, std::uint64_t value) {
        out << ",\"" << key << "\":";
        bits(value);
    };
    const auto& i = a.info;
    out << "{\"operation\":\"mn6-info\",\"version\":" << a.version << ",\"info\":{\"kind\":" << i.kind;
    bytes("text_04_hex", i.text_04);
    bytes("text_10_hex", i.text_10);
    bytes("text_1c_hex", i.text_1c);
    bytes("text_28_hex", i.text_28);
    number("field_34", i.field_34);
    number("field_38", i.field_38);
    bytes("text_48_hex", i.text_48);
    number("field_54", i.field_54);
    bytes("scalar_suffix_hex", i.scalar_suffix);
    bytes("paper_name_hex", i.paper_name);
    bytes("paper_name_suffix_hex", i.paper_name_suffix);
    const auto& b = i.base;
    out << ",\"base\":{\"lengths\":[";
    bool first = true;
    for (const auto& l : b.lengths) {
        if (!first)
            out << ',';
        first = false;
        out << "{\"value_bits\":";
        bits(l.value_bits);
        number("unit", l.unit);
        floating("dpi_bits", l.dpi_bits);
        out << '}';
    }
    out << ']';
    number("frame_mode", b.frame_mode);
    floating("scale_bits", b.scale_bits);
    floating("dpi_bits", b.dpi_bits);
    floating("dialog_dpi_bits", b.dialog_dpi_bits);
    number("flags", b.flags);
    bytes("suffix_hex", b.suffix);
    out << '}';
    bytes("paper_suffix_hex", i.paper_suffix);
    bytes("suffix_hex", i.suffix);
    out << "},\"categories\":[";
    bool first_group = true;
    for (const auto& group : a.categories) {
        if (!first_group)
            out << ',';
        first_group = false;
        out << '[';
        first = true;
        for (const auto& c : group) {
            if (!first)
                out << ',';
            first = false;
            out << "{\"kind\":" << c.kind;
            bytes("name_hex", c.name);
            bytes("second_text_hex", c.second_text);
            number("field_1c", c.field_1c);
            number("time", c.time);
            out << ",\"children\":[";
            bool first_child = true;
            for (const auto& child : c.children) {
                if (!first_child)
                    out << ',';
                first_child = false;
                out << "{\"first_text_hex\":";
                hex(child.first_text);
                number("field_0c", child.field_0c);
                bytes("second_text_hex", child.second_text);
                number("time", child.time);
                bytes("suffix_hex", child.suffix);
                out << '}';
            }
            out << ']';
            bytes("suffix_hex", c.suffix);
            out << '}';
        }
        out << ']';
    }
    out << ']';
    bytes("categories_suffix_hex", a.categories_suffix);
    number("selected_model", a.selected_model);
    out << ",\"models\":[";
    first = true;
    for (const auto& m : a.models) {
        if (!first)
            out << ',';
        first = false;
        out << "{\"field_00\":" << m.field_00;
        number("time", m.time);
        bytes("text_54_hex", m.text_54);
        bytes("text_60_hex", m.text_60);
        bytes("text_6c_hex", m.text_6c);
        number("field_78", m.field_78);
        number("field_7c", m.field_7c);
        number("field_80", m.field_80);
        number("field_84", m.field_84);
        bytes("image_path_hex", m.image_path);
        number("relative_path_flag", m.relative_path_flag);
        bytes("suffix_hex", m.suffix);
        out << '}';
    }
    out << ']';
    bytes("models_suffix_hex", a.models_suffix);
    out << ",\"pencil_groups\":[";
    first_group = true;
    for (const auto& g : a.pencil_groups) {
        if (!first_group)
            out << ',';
        first_group = false;
        out << "{\"canvas_width\":" << g.canvas_width;
        number("canvas_height", g.canvas_height);
        out << ",\"strokes\":[";
        first = true;
        for (const auto& s : g.strokes) {
            if (!first)
                out << ',';
            first = false;
            out << "{\"width\":" << s.width;
            number("color", s.color);
            number("coordinate_width", s.coordinate_width);
            out << ",\"points\":[";
            bool first_point = true;
            for (const auto& p : s.points) {
                if (!first_point)
                    out << ',';
                first_point = false;
                out << '[' << p.x << ',' << p.y << ']';
            }
            out << ']';
            bytes("suffix_hex", s.suffix);
            out << '}';
        }
        out << "]}";
    }
    out << ']';
    bytes("pencil_groups_suffix_hex", a.pencil_groups_suffix);
    bytes("tail_hex", a.tail);
    out << "}\n";
}
}  // namespace retas::cli_detail
