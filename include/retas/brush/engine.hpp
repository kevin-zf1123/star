#pragma once
#include "retas/studio/form.hpp"
#include "retas/studio/erase_scope.hpp"
#include "retas/brush/dga.hpp"
#include "retas/document.hpp"
#include <array>
#include <span>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace retas::brush {
// CSP source identifiers are retained to round trip the selected mode.
enum class Composite : unsigned {
    Normal = 0,
    Darken = 1,
    Multiply = 2,
    Burn = 3,
    LinearBurn = 4,
    Subtract = 5,
    Darker = 6,
    Lighten = 7,
    Screen = 8,
    Dodge = 9,
    GlowDodge = 10,
    Add = 11,
    GlowAdd = 12,
    Lighter = 13,
    Overlay = 14,
    SoftLight = 15,
    HardLight = 16,
    VividLight = 17,
    LinearLight = 18,
    PinLight = 19,
    HardMix = 20,
    Difference = 21,
    Exclusion = 22,
    Hue = 23,
    Saturation = 24,
    Color = 25,
    Luminosity = 26,
    Erase = 27,
    Behind = 29,
    ReplaceAlpha = 31,
    BurnBlack = 32,
    DodgeWhite = 33,
    CompareDensity = 34,
    CompareErase = 35,
    Divide = 36
};
bool supported_composite(unsigned);
Pixel composite(Pixel original, Pixel ink, Composite mode, int coverage, int opacity);
struct Graph {
    std::vector<Point> points;
    double value(double t) const;
};
struct Dynamics {
    unsigned flags{};
    double minimum{}, tilt_min{}, tilt_max{1}, speed_min{}, random_min{};
    Graph pressure, tilt, speed;
    double apply(double base, double force, double altitude, double velocity, std::uint32_t& seed,
                 bool draw_random = true) const;
};
struct MaskLevels;
// A material can be moved between brush tips and textures. Retain the
// original package separately from the decoded, sampled plane.
struct MaterialFile {
    std::string path, catalog, uuid;
    int folder{}, legacy{};
    Bytes data;
};
struct Mask {
    int width{}, height{};
    std::vector<std::uint8_t> pixels, compressed;
    std::shared_ptr<const MaskLevels> levels;
    std::shared_ptr<const MaterialFile> material;
    // Coverage is independent of tip colour. Gray uses one channel to
    // interpolate the two drawing colours. RGB uses three straight bytes.
    std::vector<std::uint8_t> tones, compressed_tones;
    unsigned color_channels() const;
    double sample(double x, double y, bool tile = false) const;
};
using Image = std::shared_ptr<const Mask>;
enum class Channel {
    Size,
    Flow,
    Opacity,
    Thickness,
    Interval,
    Ink,
    InkDensity,
    Texture,
    Blur,
    Secondary,
    Hue,
    Saturation,
    Value,
    Particle,
    ParticleCount,
    Count
};
struct TipCache;
std::shared_ptr<TipCache> make_tip_cache();
struct Style {
    double size{10};
    int unit{};
    double opacity{1}, flow{1}, hardness{1}, thickness{1}, interval{.1};
    int spacing{3}, aa{1}, quality{}, stabilization{};
    bool stabilize_by_speed{}, minimum_pixel{}, adjust_flow{}, fixed_size{}, vertical{};
    bool adaptive_window{}, adjust_velocity{};
    int flick{};
    double angle{}, rotation_random{1};
    unsigned rotation_source{}, pattern_order{};
    unsigned mirror_x{}, mirror_y{};
    bool tip_color{true};
    bool colored_tips() const;
    bool missing_tip{};
    Composite blend{Composite::Normal};
    unsigned source_blend{};
    bool snap{true}, vector_magnet{}, vector_erase{}, erase_intersections_all{true}, erase_all{};
    studio::EraseScope erase_scope{studio::EraseScope::All};
    int erase_mode{};  // 0 touched portions, 1 to intersection, 2 whole line
    double magnet_power{.3};
    bool limit_reference{}, reference_center{}, expand_reference{};
    double reference_tolerance{.1}, reference_growth{10};
    int reference_unit{}, reference_method{2};
    bool darken_overlap{}, mix{}, continuous{}, ribbon{};
    bool timed() const { return continuous && !correct && (!ribbon || tips.empty()); }
    bool repeats_at_rest() const { return timed() || (dual_enabled && dual && dual->timed()); }
    double ink{1}, ink_density{1}, extension{}, blur{};
    int water_mode{}, color_mix{}, luminance{};
    bool blur_fixed{}, blur_quality{};
    int blur_unit{};
    bool vary_color{}, vary_stroke{};
    int color_target{1};
    // Hue uses degrees. Saturation, value, secondary and bias use fractions.
    double hue{}, saturation{}, value{}, secondary{}, stroke_hue{}, stroke_saturation{}, stroke_value{},
        stroke_secondary{};
    bool spray{}, particle_sync{}, fixed_particles{};
    double particle_size{2}, particles{5}, bias{}, particle_rotation{}, particle_random{1};
    int particle_unit{};
    unsigned particle_direction{};
    std::vector<Point> points;
    bool dual_enabled{}, dual_rgb{}, dual_link{};
    int dual_mode{};
    std::shared_ptr<const Style> dual;
    // Physical size of the master at link time.
    double link_size{};
    int link_unit{};
    bool edge{}, edge_after{};
    int edge_mode{}, edge_unit{}, edge_blur_unit{};
    double edge_radius{1}, edge_opacity{.5}, edge_darkness{.2}, edge_strength{1}, vividness{.5}, edge_blur{};
    std::shared_ptr<TipCache> cache{make_tip_cache()};
    // Only the active material takes part in stamping. Switching to a round
    // tip keeps the previous tip list available to the editor.
    std::vector<Image> tips, parked_tips;
    const std::vector<Image>& tip_list() const { return tips.empty() ? parked_tips : tips; }
    void pattern_enabled(bool on) {
        if (on == tips.empty() && !tip_list().empty())
            tips.swap(parked_tips);
    }
    Image paper;
    int texture_mode{};
    double texture_scale{1}, texture_angle{}, texture_strength{}, texture_brightness{}, texture_contrast{};
    bool texture_each{}, texture_reverse{}, texture_stress{};
    bool start{}, end{}, taper_speed{}, sharpen{}, correct{};
    bool correct_speed{true}, correct_view{true}, correct_bezier{};
    int taper_type{}, correction{10}, start_unit{}, end_unit{};
    double start_length{}, end_length{}, start_ratio{}, end_ratio{};
    std::map<int, double> taper;
    std::array<Dynamics, std::size_t(Channel::Count)> dynamics{};
    Dynamics& control(Channel channel) { return dynamics.at(std::size_t(channel)); }
    const Dynamics& control(Channel channel) const { return dynamics.at(std::size_t(channel)); }
    double pixels(double dpi, double zoom = 1) const;
    void validate() const;
};
struct ToolSource {
    // Only typed records for this tool. No SQL, absolute file locations or
    // unrelated rows from the source database are retained.
    Bytes records;
    std::optional<std::vector<unsigned>> visible;
    std::optional<std::vector<unsigned>> initial_visible;
};
namespace sut {
std::shared_ptr<const ToolSource> decode_source(std::span<const std::uint8_t> records);
}  // namespace sut
struct Preset {
    std::string id, title;
    std::shared_ptr<const Style> style;
    // Registration metadata is separate from the blend mode of a stroke.
    bool eraser_tool{};
    studio::Form initial_input{studio::Form::Brush};
    std::shared_ptr<const ToolSource> source;
    std::shared_ptr<const Style> initial_style;
};
using Library = std::vector<Preset>;
Library builtins();
struct Sample {
    double x{}, y{}, pressure{1}, tilt_x{}, tilt_y{}, rotation{};
    std::uint64_t time_ns{};
    double width{1};
    // Actual stationary timer ticks. Input samples hold zero or one tick.
    // A path vertex can collect several without adding a zero-length span.
    std::uint32_t pulses{};
    // Negative means the brush uses its historic per-segment speed rule.
    double velocity{-1.};
    // Editable vector opacity. Independent of pressure and tip colour.
    double opacity{1.};
};
// The native line is editable without the material sidecar. Keys carry the
// non-geometric pen axes at the start and end of each quadratic span.
struct VectorStroke {
    NativeStroke geometry;
    std::vector<Sample> keys;
    // Read-only compatibility with older attachments that sampled reversed
    // members in physical subcurve order. Newly built paths follow the line.
    bool storage_order{};
};
// Persist the sampler per stroke. Native geometry and input may be edited
// without silently changing how an older attachment is rasterized.
enum class Sampler { Legacy, FixedPoint, Material };
enum class ContactSource { Pointer, Tablet, Touch };
struct PressureCurve;
struct ReferenceTiles;
struct Stroke {
    std::shared_ptr<const Style> style;
    std::string name;
    std::vector<Sample> samples;
    Pixel color;
    std::uint32_t seed{1};
    double diameter{};
    Rect clip{};
    Image stencil;
    std::shared_ptr<const VectorStroke> path;
    Sampler sampler{Sampler::Material};
    Pixel secondary{65535, 65535, 65535, 65535};
    // Preserve the scale at pen-down. Zero identifies older uncorrected
    // input streams, including presets that carried dormant settings.
    double input_zoom{1.};
    ContactSource device{ContactSource::Pointer};
    // A vector or single-ink plane uses the luminance of image tips
    // for coverage while the plane supplies the line colour.
    bool fixed_ink{}, keep_alpha{};
    // Live single-ink bitmaps consume only the alpha of the brush mask.
    bool coverage_only{};
    // Live input only. Captured samples keep their calibrated pressure.
    std::shared_ptr<const PressureCurve> pressure_response;
    // Captured line art is detached from the live reference layers on
    // release. Replaying a stroke must not sample the current layer stack.
    std::shared_ptr<const ReferenceTiles> references;
    bool tracks_input() const;
    bool revises() const {
        return input_zoom > 0 && style && (style->sharpen || (style->correct && style->correction > 0));
    }
};
// Ordinary dry strokes remain readable in previous versions. Opt into
// newer sampling only when the selected settings actually change the trace.
Sampler effective_sampler(const Stroke&);
struct InkLayer {
    std::uint64_t owner{}, plane{};
    Raster base, rendered;
    bool vector{};
    // The renderer needs the already resolved texture and the corresponding
    // native line IDs. It never needs to load styles, tips or input packets.
    std::vector<std::int32_t> textured_lines;
    std::vector<std::shared_ptr<const Stroke>> strokes;
    // Runtime-only bounds in plane pixels. Always recomputed on load.
    std::vector<Rect> footprints;
};
// Render incrementally from the unmodified source, preserving distance phase,
// dab overlap, material cursor, colour feedback and random state across packets.
class Engine {
    friend struct DryCoverage;
    struct State;
    std::unique_ptr<State> state_;

public:
    Engine(const Raster& source, const Stroke&, bool vector = false);
    ~Engine();
    void append(Sample);
    void finish();
    const VectorStroke& path() const;
    Rect dirty() const;
    // Includes any displaced tail and the sampling footprint of edge effects.
    // Consuming display damage never advances the input or random stream.
    Rect take_damage();
    const Raster& result() const;
};
Raster replay(const Raster& base, std::span<const std::shared_ptr<const Stroke>>);
struct DrawingTarget {
    std::size_t layer{}, plane{};
    bool attached{};
};
std::optional<DrawingTarget> editable_ink(const DocumentData&);
const InkLayer* ink_layer(const DocumentData&);
class Contact {
    struct State;
    std::unique_ptr<State> state_;

public:
    Contact(Document&, Stroke);
    ~Contact();
    void append(Sample);
    const DocumentData& drawing();
    Rect damage() const;
    Rect take_damage();
    bool finish(Sample, const std::string& label);
};
// Reconcile native edits before publishing a new document revision.
void synchronize_vectors(DocumentData&, const std::map<int, int>& parents = {});
bool replace_path(Document&, int line, const NativeStroke&, const std::string& label);
bool replace_stroke(Document&, std::size_t, std::shared_ptr<const Stroke>, const std::string& label);
}  // namespace retas::brush
