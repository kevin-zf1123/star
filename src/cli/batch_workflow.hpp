#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace retas::cli_detail {
bool batch_workflow_operation(const std::string&);
int batch_workflow(const std::filesystem::path&, const std::filesystem::path&, const std::string&,
                   const std::vector<std::string>&);
}  // namespace retas::cli_detail
