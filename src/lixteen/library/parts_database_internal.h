#pragma once

#include "lixteen/library/parts_database.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/sexpr.h"
#include "lixteen/util/str.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library::db_detail
{

inline std::string PathToUtf8String(const std::filesystem::path& p)
{
    return lixteen::util::PathToUtf8(p);
}

inline std::int64_t NowUnixSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

using lixteen::util::EscapeSexprString;
using lixteen::util::StripLibPrefix;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;
using lixteen::util::WriteTextFileBinary;

// Implemented in parts_database_schema_seed.cpp
std::string ExtractRefPrefix(std::string_view refOrLib);
std::string InferSymbolCategoryDb(std::string_view symName,
                                  std::string_view refPrefix,
                                  std::string_view descr,
                                  std::string_view defFp);
std::string NormalizeFootprintFamilyDb(std::string_view rawFam);
const std::vector<SymbolRecord>&        BuiltinSymbolCatalog();
const std::vector<FootprintRecord>&     BuiltinFootprintCatalog();
const std::vector<PartRecord>&          BuiltinPartsCatalog();

// Implemented in builtin_passive_catalog.cpp (live-verified multi-brand R/C/L/FB catalog)
const std::vector<PartRecord>&          BuiltinPassivePartsCatalog();
const std::vector<PartAlternateRecord>& BuiltinPassiveAlternatesCatalog();

// Implemented in parts_database_io_3d.cpp
bool TryExtractSubExpr(std::string_view src,
                       std::size_t openParenPos,
                       std::string_view& outSlice,
                       std::size_t& outEndPos);
bool ParseKicadModFilePreview(const std::filesystem::path& modPath,
                              FootprintPreviewGeometry&    outGeom,
                              bool&                        outHasSmd,
                              bool&                        outHasTht);

}  // namespace lixteen::library::db_detail
