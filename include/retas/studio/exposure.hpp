#pragma once
#include "retas/score.hpp"
#include "retas/native_preference_host.hpp"
#include <string>
#include <stdexcept>

namespace retas::studio {
// No second mutable timeline. A view resolves a hold against the sheet at read time.
enum class Mark { Hold = 0, Drawing = 1, Inbetween = 2, Reverse = 4, Blank = 8 };
struct Exposure {
    Mark mark{};
    std::string label;
    bool operator==(const Exposure&) const = default;
};
const std::vector<ScoreLayer>& layers(const ScoreData&, ScoreBank);
Exposure exposure(const ScoreCell&, NativePreferenceEncoding);
std::optional<std::string>
held_label(const ScoreData&, ScoreBank, std::size_t track, std::size_t frame, NativePreferenceEncoding);
bool set_exposure(
    ScoreDocument&, ScoreBank, std::size_t track, std::size_t frame, const Exposure&, NativePreferenceEncoding);

using ExposureBlock = std::vector<std::vector<Exposure>>;
ExposureBlock read_exposures(const ScoreData&,
                             ScoreBank,
                             std::size_t track,
                             std::size_t frame,
                             std::size_t tracks,
                             std::size_t frames,
                             NativePreferenceEncoding);
bool write_exposures(ScoreDocument&,
                     ScoreBank,
                     std::size_t track,
                     std::size_t frame,
                     const ExposureBlock&,
                     NativePreferenceEncoding);
enum class NumberingOrder { Appearance, KeyNumber };
class Production;
struct TransferError : std::invalid_argument {
    std::size_t track, frame;
    std::string symbol;
    TransferError(std::size_t t, std::size_t f, std::string label)
        : std::invalid_argument("xsheet.unsupported_symbol"), track(t), frame(f), symbol(std::move(label)) {}
};
struct TransferPreview {
    ExposureBlock animation;
    std::vector<std::vector<std::string>> origins;
};
// Build from each full key column. The caller publishes only the selected range.
TransferPreview preview_transcription(const ScoreData&,
                                      std::size_t track,
                                      std::size_t tracks,
                                      NativePreferenceEncoding,
                                      NumberingOrder,
                                      const Production* production = nullptr);
bool transcribe_exposures(ScoreDocument&,
                          std::size_t track,
                          std::size_t frame,
                          std::size_t tracks,
                          std::size_t frames,
                          NativePreferenceEncoding,
                          NumberingOrder = NumberingOrder::Appearance,
                          const Production* production = nullptr);

using XdtsSource = ScoreExchangeSource;
// One sheet history entry. Per-frame suffix bytes stay on their original frames.
bool move_exposure(ScoreDocument&, ScoreBank, std::size_t track, std::size_t source, std::size_t destination);
bool insert_exposure(ScoreDocument&, ScoreBank, std::size_t track, std::size_t frame, NativePreferenceEncoding);
ScoreDocument import_xdts(const XdtsSource&, NativePreferenceEncoding, std::uint16_t fps = 24);
bool apply_xdts(ScoreDocument&, ScoreBank, const XdtsSource&, NativePreferenceEncoding);
Bytes export_xdts(const ScoreDocument&,
                  ScoreBank,
                  NativePreferenceEncoding,
                  const XdtsSource* source = nullptr,
                  std::string_view name = "Sheet");
} // namespace retas::studio
