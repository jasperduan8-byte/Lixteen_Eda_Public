#pragma once

#include "lixteen/library/lcsc_importer.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/library/symbol_table_wizard.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/sexpr.h"
#include "lixteen/util/str.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4251 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library::lcsc_detail
{

inline constexpr double kEasyEdaUnitToMm = 0.254;  // 1 EasyEDA canvas unit = 10 mil = 0.254 mm

inline std::string Trim(std::string_view s) { return lixteen::util::TrimAscii(s); }
inline std::string Lower(std::string_view s) { return lixteen::util::ToLowerAscii(s); }
inline std::string Upper(std::string_view s) { return lixteen::util::ToUpperAscii(s); }
inline std::string EscapeSexpr(std::string_view s) { return lixteen::util::EscapeSexprString(s); }
using lixteen::util::PathToUtf8;

inline double ParseNum(std::string_view s, double fallback = 0.0)
{
    const std::string t = Trim(s);
    if (t.empty()) return fallback;
    char* endp = nullptr;
    const double v = std::strtod(t.c_str(), &endp);
    return (endp && endp != t.c_str() && std::isfinite(v)) ? v : fallback;
}

inline double JsonDoubleOrStr(const nlohmann::json& obj, const char* key, double fallback = 0.0)
{
    if (!obj.is_object() || !obj.contains(key)) return fallback;
    const auto& v = obj[key];
    if (v.is_number())
    {
        const double num = v.get<double>();
        return std::isfinite(num) ? num : fallback;
    }
    if (v.is_string()) return ParseNum(v.get<std::string>(), fallback);
    return fallback;
}

struct EasyEda3dTransform
{
    std::string uuid;
    bool        has_origin  = false;
    double      origin_x_mm = 0.0;
    double      origin_y_mm = 0.0;
    double      z_offset_mm = 0.0;
    double      rot_x_deg   = 0.0;
    double      rot_y_deg   = 0.0;
    double      rot_z_deg   = 0.0;
    double      pad_cx_mm   = 0.0;
    double      pad_cy_mm   = 0.0;
};

struct ObjBoundsMm
{
    bool   valid = false;
    double min_x = 0.0, max_x = 0.0;
    double min_y = 0.0, max_y = 0.0;
    double min_z = 0.0, max_z = 0.0;
};

// Implemented in lcsc_easyeda_converter.cpp
ObjBoundsMm ComputeEasyEdaObjBoundsMm(std::string_view obj_text);

bool ConvertEasyEdaFootprintDataStr(const nlohmann::json& dataStr,
                                    std::string_view      fpName,
                                    std::string&          outModText,
                                    EasyEda3dTransform&   out3d);

bool ConvertEasyEdaSymbolToKiCadEntry(const nlohmann::json&       resultObj,
                                      std::string_view            symName,
                                      std::string_view            refPrefix,
                                      std::string_view            defaultValue,
                                      std::string_view            footprintFpid,
                                      const LcscFetchedComponent& meta,
                                      std::string&                outSymEntry,
                                      int&                        outPinCount,
                                      int&                        outUnitCount);

bool IsStandardSmallPassiveFootprint(std::string_view category,
                                     const StandardizedFootprintName& stdFp);

std::vector<TabularPinRow> ExtractEasyEdaSymbolPins(const nlohmann::json& dataStr);

}  // namespace lixteen::library::lcsc_detail
