#pragma once
#include "cut_folder_root.hpp"
#include "batch_image_codec.hpp"
namespace retas {
struct CutFolderSwfResult {
    std::uint32_t channel{};
    std::filesystem::path source_folder, path;
    std::size_t bytes{}, frames{};
    bool generated{}, filtered{};
};
// Direct mode2 vector movies from an already expanded root. Kind1 mask bits
// 1/2/4/8 select Layout/BG/Key/Inbetween in that order; kind2 forces8.
// This profile has Score filters, metadata/model copying and sidecars off.
// Each CF06 entry is visited once in stored order. Missing/no-vector entries
// produce no frame. Outputs publish independently, preserving earlier files
// on later failure. The caller owns stable root/cache lifetimes until return.
std::vector<CutFolderSwfResult> export_cut_folder_swf(const CutFolderRoot&, const std::filesystem::path& output_root,
                                                      std::uint32_t channels,
                                                      BatchImageCodecs = default_batch_image_codecs(),
                                                      std::stop_token = {});
struct CutFolderSwfPackageOptions {
    std::uint32_t channels{};
    bool export_whole{}, core_retas_score{true}, no_create_no_image_folder{};
    // Native Win32 spelling of OUT/<Cut>, independent of the host path.
    std::string output_model_root;
    // Native direct-channel white lists; only Key/Inbetween consume them.
    bool registed_score{}, enable_score_layer{};
};
struct CutFolderSwfScoreResult {
    std::filesystem::path source, path, tsf_path;
    std::string load_error;
};
struct CutFolderSwfPackageResult {
    std::filesystem::path directory, archive_path, management_path;
    std::vector<CutFolderSwfResult> movies;
    std::vector<CutFolderSwfScoreResult> scores;
};
// Complete fresh mode2 package with ScoreImage off. Optional Score filters
// apply to channels4/8 only. Clone kind2 metadata/model bindings, copy SXFs and
// optionally create associated TSFs for decodable Scores. OUT/<Cut> must not
// exist. Prepare all bytes before publishing movies, MN6, MNG, SXF, CF06, TSF;
// later I/O failure retains the completed prefix. No model payload is copied.
CutFolderSwfPackageResult export_cut_folder_swf_package(const CutFolderRoot&, const std::filesystem::path& output_root,
                                                        const CutFolderSwfPackageOptions&,
                                                        BatchImageCodecs = default_batch_image_codecs(),
                                                        std::stop_token = {});
}  // namespace retas
