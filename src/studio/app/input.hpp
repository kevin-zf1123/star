#pragma once
#include "retas/studio/gesture.hpp"
#include "retas/selection_wand.hpp"
#include "retas/selection_trace.hpp"
#include "retas/line_tool_preferences.hpp"
#include "retas/joint_line.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include <spiderui/ui.hpp>
#include <chrono>
#include <filesystem>
#include <deque>
#include <map>
#include <set>
#include <optional>

namespace retas::studio {
namespace ui = spiderui;
struct Binding {
    std::string name;
    unsigned key{}, modifiers{};
    std::string scope, subtool;
    bool operator==(const Binding&) const = default;
};
struct ModifierRule {
    unsigned tool{}, layer{}, mask{}, action{};
    std::string subtool, target;
    bool operator==(const ModifierRule&) const = default;
};
enum NativeEffect : unsigned {
    Native = 0,
    Disable = 1,
    BrushSize = 2,
    DragRotate = 3,
    InspectLight = 4,
    ToolParent = 5,
    LayerParent = 6,
    Common = 7,
    AuxCtrl = 8,
    AuxShift = 9,
    AuxAlt = 10,
    AuxSpace = 11,
    DragZoom = 12,
    SelectReplace,
    SelectAdd,
    SelectSubtract,
    SelectIntersect,
    SelectToggle
};
constexpr bool selection_effect(unsigned action) {
    return action >= SelectReplace && action <= SelectToggle;
}
constexpr bool selection_output(Tool output) {
    return output == Tool::SelectRegion || output == Tool::Rectangle || output == Tool::Wand || output == Tool::Trace ||
           output == Tool::SelectLine;
}
constexpr bool line_correction(Tool t) {
    return t == Tool::Width || t == Tool::Join || t == Tool::Smooth || t == Tool::Push;
}
inline constexpr std::array correction_forms{Form::Brush, Form::Box, Form::Polyline, Form::Lasso};
std::optional<unsigned> property_parameter(std::string_view);
struct Subtool {
    std::string id, title;
    Tool tool;
    StrokeOptions options;
    std::string recipe_id;
    // The original family owns shortcuts and modifier rules. Routing
    // is independent and remembers the options of every output previously used.
    std::string material;
    std::string route;
    std::map<std::string, ProcessSettings, std::less<>> stored;
    // Copies can be registered with a different input and output from
    // the underlying tool. Restore the registered pair together.
    std::string registered_output;
    const ToolRecipe* registered() const;
    std::optional<Form> registered_input;
    bool registered_points{true};
    Form initial_form() const;
    // A size override belongs to the slot and leaves the material intact.
    double material_size{};
    // Organizing the palette never changes gesture dispatch or references
    // from keyboard shortcuts. A copy owns an independent visibility map.
    std::optional<Tool> toolbox;
    std::string shelf_group;
    std::map<std::string, bool, std::less<>> quick;
    std::shared_ptr<const brush::ToolSource> source;
    std::shared_ptr<const brush::Style> initial_style;
    // Frozen registration, independent of the displayed name and shelf.
    std::shared_ptr<const Subtool> defaults;
    std::optional<bool> size_metric;
    bool size_locked{};
    void register_defaults();
    void restore_defaults(const Subtool&);
    Tool shelf() const { return toolbox.value_or(tool); }
    bool uses_material(std::string_view id) const {
        if (id.empty())
            return false;
        if (material == id || options.process.eraser_surface.references(id))
            return true;
        for (auto& item : stored)
            if (item.second.eraser_surface.references(id))
                return true;
        return false;
    }
    bool eraser_tip() const { return tool == Tool::Eraser && recipe_id == "direct/ink"; }
    bool owns_tip() const { return tool == Tool::Ink || eraser_tip(); }
    brush::Preset as_preset() const;
    void bind_material(const Subtool&);
    void scale_material(double);
    const ToolRecipe* original() const;
    const ToolRecipe* output() const;
    Tool target() const;
    // A missing tip cannot be substituted. A locked, hidden or unsuitable
    // drawing target affects use, never the choice of a configured tool.
    bool selectable() const { return target() != Tool::Ink || bool(options.ink_style); }
    void configure(const ToolRecipe&, Form);
    void restore_output();
};
struct AutoAction {
    std::string id, title;
    std::vector<std::string> steps;
    bool operator==(const AutoAction&) const = default;
};
struct ShortcutImport {
    std::size_t commands{}, tools{}, conflicts{}, unavailable{};
};
struct ToolSymbol {
    std::optional<Tool> icon;
    std::optional<unsigned> background;
    bool operator==(const ToolSymbol&) const = default;
};
struct ShortcutPosition {
    std::size_t category{3};
    std::string name, subtool, scope;
    std::set<std::string> expanded, collapsed;
    float scroll{};
    bool operator==(const ShortcutPosition&) const = default;
};
struct InputProfile {
    bool imported{}, command_alt{}, command_control{};
    unsigned flags{};
    bool paging_enabled{}, ordinary_digits{};
    unsigned clone_mask{32}, float_mask{2}, select_mask{1};
    unsigned rotate_mask{2}, zoom_out_mask{4}, shift_ink_mask{2}, track_scroll_mask{2}, range_mask{2};
    unsigned transform_frame_mask{}, transform_points_mask{}, transform_ring_mask{};
    std::vector<Binding> menu, tools;
    // A shared shortcut remembers a binding, not its position in the list.
    std::vector<Binding> cycle_choices;
    // Toolbox identity comes from its original shelf and group. Reparenting
    // the box keeps tool IDs, brush assets and shortcut targets untouched.
    std::map<std::string, std::string, std::less<>> box_parent, custom_classes, last_choice;
    std::map<std::string, ToolSymbol, std::less<>> tool_symbols;
    std::optional<ShortcutPosition> shortcuts;
    std::string parent_of(Tool, std::string_view name = {}) const;
    void populate_tool_bindings();
    std::vector<ModifierRule> rules;
    // A background brush import may append while a property control
    // is holding a reference to a parameter of the current tool.
    std::deque<Subtool> subtools;
    std::set<std::string, std::less<>> removed_defaults;
    bool remove_subtool(std::string_view);
    std::vector<AutoAction> actions;
    std::map<Tool, std::string> selected;
    std::string original;
    unsigned selection_mode(Tool output, unsigned base, unsigned action) const;
    SelectWandSettings wand;
    SelectTraceSettings trace;
    FilterToolSettings dust;
    unsigned transform_mode{4};
    bool vertical_guide{};
    LineToolSettings line;
    JointLineSettings joint;
    LineSmoothToolSettings smooth;
    static InputProfile read(const std::filesystem::path&, StrokeOptions&);
    static InputProfile decode(std::string, StrokeOptions&, bool personal = true);
    ShortcutImport import_stylos(std::span<const std::uint8_t> data, bool command_for_control,
                                 bool preview_conflicts = false);
    void save(const std::filesystem::path&, const StrokeOptions&) const;
    std::string encoded(const StrokeOptions&) const;
    unsigned modifiers(unsigned ui_flags) const;
    const ModifierRule* resolve(unsigned tool, unsigned layer, unsigned mask, std::string_view subtool = {}) const;
    void assign(ModifierRule);
    void inherit(unsigned tool, unsigned layer, unsigned mask, std::string_view subtool);
    std::string_view current(Tool) const;
    const Subtool* slot(std::string_view) const;
    Subtool* edit_slot(std::string_view);
    Tool target(Tool group, std::string_view override_id = {}) const;
    std::string duplicate_tool(std::string_view source, std::string name);
    std::string append_copy(Subtool);
    void add_brush(const brush::Preset&, StrokeOptions&);
    void store_tools(const StrokeOptions&);
    void select(std::string_view, StrokeOptions&);
    // Native tools without a registered slot keep their own override.
    std::map<Tool, bool> native_units;
    std::set<Tool> native_size_locks;
    bool size_locked(Tool group, std::string_view id = {}) const;
    void set_size_locked(Tool group, bool locked, std::string_view id = {});
    std::optional<bool> size_unit(Tool, std::string_view id = {}) const;
    void contact(std::string_view, StrokeOptions&, std::optional<Tool> fallback = {}) const;
    void project(std::string_view, StrokeOptions&) const;
    Subtool* ensure_slot(Tool, const StrokeOptions&);
    Form native_input(Tool, Form, const StrokeOptions&) const;
    void init_correction(Subtool&, Tool, const StrokeOptions&) const;
    Subtool* routed(Tool active, Tool query);
    std::string shortcut(Tool) const;
    std::string key_for(std::string_view name) const;
    std::string modifier_name(unsigned mask) const;
    std::string hint(std::string_view message) const;
    std::string describe(unsigned key, unsigned modifiers) const;
    std::string_view command(ui::Key, unsigned ui_flags, std::string_view scope = {}) const;
    std::vector<Binding> match_tools(ui::Key key, unsigned flags) const;
    bool palette_shortcut(const Binding&) const;
    bool remember_tool(Tool, const std::string& family, const std::string& box, const std::string& choice);
};
// Stylos retains separate settings for both units. Changing modes must not
// quantize the inactive setting, especially when a cut mixes resolutions.
struct ToolSize {
    int* pixels{};
    double* millimeters{};
    bool metric{};
    double max_px{200}, max_mm{20}, step_mm{.01};
    bool locked{};
    explicit operator bool() const { return pixels && millimeters; }
    double value() const { return metric ? *millimeters : *pixels; }
    double maximum() const { return metric ? max_mm : max_px; }
    double step() const { return metric ? step_mm : 1; }
    double at_dpi(double dpi) const { return metric ? *millimeters * dpi / 25.4 : *pixels; }
    void set(double) const;
    std::string text() const;
};
ToolSize tool_size(Tool, StrokeOptions&, InputProfile&);
enum class ShortcutCapture { None, Find, Edit, Add };
struct Preferences;
struct InputEditor {
    InputProfile profile;
    std::size_t category{3}, chosen{}, target{}, source_tool{}, source_slot{};
    Tool editing_group{Tool::Pen};
    std::string editing_subtool, tool_name, search_text, applied_search;
    std::string command_query;
    bool searching_commands{}, focus_query{};
    StrokeOptions tool_options;
    std::set<std::string> new_brushes, edited_slots;
    // A backup opened from this editor remains a draft until the user exits.
    std::shared_ptr<Preferences> restored_groups;
    std::optional<AutoAction> editing_action;
    std::size_t step_index{}, add_step{};
    std::set<std::string> collapsed_groups;
    unsigned mask{2}, layer_code{};
    ShortcutCapture capture{};
    bool replace{}, dirty{}, reveal{}, space_down{};
    std::size_t match_number{}, match_count{};
    std::chrono::steady_clock::time_point last_tap{};
    ui::Point tap_position{};
    ui::Device tap_device{};
    bool listening() const { return capture != ShortcutCapture::None && !replace; }
    void reset_capture() {
        capture = ShortcutCapture::None;
        replace = reveal = space_down = false;
        match_number = match_count = 0;
        last_tap = {};
        hint.clear();
    }
    std::set<std::string> expanded;
    Binding chord;
    std::string hint;
    float scroll{};
    float mapping_scroll{};
};
bool action_allowed(std::string_view);
unsigned native_key(ui::Key);
unsigned tool_tag(Tool);
std::string tool_code(Tool);
std::string toolbox_id(Tool owner, std::string_view name = {});
std::optional<Tool> toolbox_owner(std::string_view id);
std::string toolbox_title(std::string_view id);
std::string class_key(std::string_view family);
bool palette_binding(std::string_view id);
std::optional<Tool> native_tool(unsigned tag);
std::optional<Tool> native_tool(std::string_view code);
}  // namespace retas::studio
