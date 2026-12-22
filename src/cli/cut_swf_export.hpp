#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace retas::cli_detail {
int cut_swf_export(const std::filesystem::path&, const std::filesystem::path&, const std::vector<std::string>&,
                   bool package = false);
}
