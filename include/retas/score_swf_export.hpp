#pragma once
#include "score.hpp"
#include "cut_folder_root.hpp"
#include "batch_image_codec.hpp"

namespace retas {
// Accepted bank switches; original dialog defaults are not established.
// Kind2 roots always export Derived only, as the native independent exporter.
struct ScoreSwfOptions {
    bool key{}, inbetween{};
};
struct ScoreSwfColumnResult {
    ScoreBank bank{};
    std::size_t column{};
    std::filesystem::path path;
    std::size_t bytes{};
    bool generated{};
};
// Consumes an already expanded root without changing Score, root or CF06.
// Each generated file is published atomically. Earlier files remain if a
// later column fails; existing directories and unrelated files are retained.
// Paths/names use the native ASCII profile. Callers keep both owners stable
// until return; codec callbacks receive memory and must honor their limits.
std::vector<ScoreSwfColumnResult> export_score_swf(const ScoreDocument&, const CutFolderRoot&,
                                                   const std::filesystem::path& output_root, ScoreSwfOptions,
                                                   BatchImageCodecs = default_batch_image_codecs(),
                                                   std::stop_token = {});
}  // namespace retas
