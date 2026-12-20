#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace lixteen::fab
{

/**
 * Pure C++20 PDF 1.4 page merger designed for KiCad PDF_PLOTTER outputs.
 * Preserves exact page order and binary stream payloads intact while renumbering
 * indirect object IDs and rebuilding a valid xref table.
 */
bool MergePdfFiles(const std::vector<std::filesystem::path>& aInputFiles,
                   const std::filesystem::path&              aOutputFile,
                   std::string*                              aOutError   = nullptr,
                   int*                                      aOutPages   = nullptr);

}  // namespace lixteen::fab
