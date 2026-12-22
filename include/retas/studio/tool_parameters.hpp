#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace retas::studio {
struct ToolMeasure {
    double value{};
    int unit{};
    double pixels(double dpi) const;
    bool operator==(const ToolMeasure&) const = default;
};
struct ToolColor {
    std::array<std::uint32_t, 3> channels{};
    std::uint64_t rgba() const;
    bool operator==(const ToolColor&) const = default;
};
struct ToolParameters {
    // Figure
    bool center{};
    bool aspect{};
    int aspect_mode{};
    double width_rate{1};
    double height_rate{1};
    ToolMeasure width{100};
    ToolMeasure height{100};
    bool rotate_after{};
    bool round_corners{};
    int round_by{1};
    ToolMeasure radius{20};
    double roundness{10};

    // Snapping and angle
    bool lock_angle{};
    int angle_step{45};
    bool snap_to_frame{};
    bool lock_line{};
    int line_step{45};

    // Continuous curve
    int curve_kind{};
    bool close_path{};
    int point_method{1};
    bool prediction{true};
    bool edit_points{true};

    // Line and fill
    int draw_mode{1};
    int line_source{};
    ToolColor line_color{};
    int fill_source{1};
    ToolColor fill_color{{0xffffffffu, 0xffffffffu, 0xffffffffu}};

    // Remove dust
    int dust_mode{};
    int select_dust{};
    ToolMeasure particle_limit{};

    // Reference boundaries
    bool refer_frame{};
    bool include_outline{};
    struct Boundary {
        ToolColor color;
        bool disabled{};
        bool operator==(const Boundary&) const = default;
    };
    std::array<Boundary, 6> boundary_colors{{{{{UINT32_MAX, 0, 0}}},
                                             {{{0, 0, UINT32_MAX}}},
                                             {{{0, UINT32_MAX, 0}}},
                                             {{{UINT32_MAX, UINT32_MAX, UINT32_MAX}}, true},
                                             {{{UINT32_MAX, UINT32_MAX, UINT32_MAX}}, true},
                                             {{{UINT32_MAX, UINT32_MAX, UINT32_MAX}}, true}}};
    bool touch_vector{};
    int vector_extent{};
    bool exclude_seed{};
    ToolColor seed_color{};

    // Move layer
    bool move_inside{};
    bool select_moved{};
    bool keep_original{};

    // Light table controls
    int light_drag{};
    int light_click{1};
    int light_touch{};

    // Frame border
    int frame_insert{};
    bool make_base{true};
    int base_channel{};
    bool frame_fill{true};
    bool frame_border{true};

    // Divide frame
    int cut_curve{};
    int division{};
    bool default_gap{true};
    ToolMeasure across_gap{8};
    ToolMeasure down_gap{15};

    // Balloon
    int balloon_insert{1};
    bool attach_text{true};
    int balloon_opacity{100};
    bool tone{};

    // Balloon tail
    ToolMeasure tail_width{30};
    int tail_curve{};

    // Effect lines
    bool curved_lines{};
    int stream_curve{1};
    ToolMeasure length{500};
    bool extend_lines{};

    // Line variation
    bool length_jitter{};
    int length_variation{25};
    bool width_jitter{};
    int width_variation{50};
    bool spacing_jitter{};
    int spacing_variation{50};
    bool start_jitter{};
    ToolMeasure start_variation{50};

    // Grouping
    bool bundle{};
    int bundle_size{5};
    bool bundle_jitter{};
    int bundle_variation{25};
    int bundle_interval{10};

    // Speed lines
    int speed_layer{};
    bool speed_ruler{};
    double speed_angle{};
    ToolMeasure speed_gap{12};
    int speed_origin{1};

    // Focus lines
    int focus_layer{};
    bool radial_ruler{};
    int focus_gap_mode{};
    double focus_angle{2};
    ToolMeasure focus_gap{10};
    int focus_origin{};
    bool jagged{};
    int jag_count{24};
    ToolMeasure jag_length{100};
    bool fill_center{};
    int focus_opacity{100};

    // Ruler settings
    bool ruler_on_layer{true};
    bool ticks{};
    int tick_unit{};
    int divisions{4};

    // Special ruler
    int special_curve{1};
    bool turn_ruler{};
    bool ruler_aspect{};
    double ruler_width{1};
    double ruler_height{1};
    bool snap_angle{};
    int ruler_step{45};

    // Perspective ruler
    int perspective{};
    bool change_perspective{true};
    bool fisheye{};

    // Vector line
    bool vector_all{};
    bool simplify{true};
    int redraw_ends{2};
    bool redraw_connect{};
    int redraw_level{5};
    bool redraw_snap{true};
    bool delete_short{};
    ToolMeasure short_length{5};
    bool convert_curves{};
    int convert_kind{1};

    // Object operation
    bool object_all{true};
    unsigned object_targets{1879048191};
    unsigned blank_actions{257};
    unsigned blank_gestures{4377};
    bool always_handles{};
    bool object_folder{};
    int object_combine{};
    bool snap_borders{true};
    int link_borders{1};
    bool scale_width{true};
    int object_vector{};
    int resize_mode{1};
    bool object_snap{true};

    // 3D objects in CSP
    bool model_snap{};
    unsigned model_snap_flags{2147483647};
    int model_rotation{72};
    int model_pivot{1};
    int model_axes{};
    int model_rot_axes{};
    bool handle_move{true};
    bool handle_rotate{true};
    bool handle_scale{true};
    bool model_limit{};
    bool model_perspective{true};
    bool model_distance{};

    // 3D input in CSP
    bool model_pan{true};
    bool model_zoom{true};
    bool model_turn{true};
    bool model_camera{};
    int model_left{1};
    int model_right{2};
    int model_middle{};
    int model_wheel{6};

    // Font
    std::string font_name{};
    int font_style{};
    double text_width{100};
    double text_height{100};
    int vertical{};
    int text_aa{};
    bool punctuation{true};
    std::string font_family{};
    double font_size{12};

    // Text and paragraph
    bool wrap{};
    int alignment{};
    int justify{};
    int frame_alignment{};
    int line_space_type{1};
    double line_space{};
    double line_spacing{120};
    int inline_digits{2};
    double letter_space{};
    double condense{};
    int kerning{};
    bool ligatures{true};
    bool alternate{true};

    // Text color and edge
    int text_source{};
    ToolColor text_color{};
    bool outline_text{};
    int outline_style{1};
    bool text_edge{};
    ToolMeasure edge_width{1};
    ToolColor edge_color{{0xffffffffu, 0xffffffffu, 0xffffffffu}};
    bool text_bg{};
    ToolColor background{};
    int bg_alpha{100};

    // Reading text
    std::string ruby_font{};
    int ruby_size{50};
    int ruby_alignment{1};
    double ruby_position{};
    double ruby_distance{};
    int ruby_mode{4};
    double ruby_space{};

    // Text transform
    double rotation{};
    double skew_x{};
    double skew_y{};
    bool flip_x{};
    bool flip_y{};
    bool text_handles{true};
    int text_transform{};
    bool text_aspect{};

    // Text input
    bool fast_preview{};
    int text_insert{2};
    int text_drag{2};
    int text_apply{};
    int text_select{};

    // Ruler settings
    bool line_symmetry{true};

    // Vector line
    bool point_radios{true};

    // Text input
    int text_version{6};
    int text_latest{6};

    // Gradient settings
    bool stored_reverse{true};

    // Snapping and angle
    bool version4{true};

    bool operator==(const ToolParameters&) const = default;
};
}  // namespace retas::studio
