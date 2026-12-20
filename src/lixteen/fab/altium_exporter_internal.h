#pragma once

#include "lixteen/fab/altium_exporter.h"
#include "lixteen/util/str.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::fab::altium_detail
{

inline constexpr double kPi           = 3.14159265358979323846;
inline constexpr double kDegToRad     = kPi / 180.0;
inline constexpr double kRadToDeg     = 180.0 / kPi;
inline constexpr double kMmPerMil     = 0.0254;
inline constexpr double kMmPerDxpUnit = 0.254;  // 1 Altium schematic DXP unit = 10 mil = 0.254 mm

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

struct SExprNode
{
    bool                   is_list = false;
    std::string            atom;
    std::vector<SExprNode> children;

    const std::string& Head() const
    {
        static const std::string kEmpty;
        if (is_list && !children.empty() && !children[0].is_list)
        {
            return children[0].atom;
        }
        return kEmpty;
    }
};

struct ArcGeom2D
{
    bool   valid         = false;
    double cx            = 0.0;
    double cy            = 0.0;
    double radius        = 0.0;
    double start_deg_ccw = 0.0;
    double end_deg_ccw   = 0.0;
};

// Shared file, formatting, S-expression, and geometry helpers (implemented in altium_exporter.cpp)
std::string PathToUtf8(const std::filesystem::path& aPath);
std::filesystem::path PathFromUtf8(std::string_view aUtf8);
bool ReadWholeFileUtf8(const std::filesystem::path& aPath, std::string& aOut);
bool WriteWholeFileBinary(const std::filesystem::path& aPath,
                          std::string_view             aContent,
                          std::string*                 aOutErr = nullptr);
std::string MakeAltiumUid8(std::string_view aSeed);
std::string SanitizePipeValue(std::string_view aVal);
inline bool HasNonAscii(std::string_view aText) noexcept
{
    for (unsigned char ch : aText)
    {
        if (ch >= 0x80) return true;
    }
    return false;
}
std::string AsciiFallbackForProp(std::string_view aUtf8);
std::string FormatAltiumWideString(std::string_view aUtf8);
std::string FmtMil(double aMm);
std::string FmtNum(double aVal, int aDecimals = 3);
double NormalizeDeg360(double aDeg) noexcept;
std::string StripLibPrefix(std::string_view aRaw);
std::string SanitizeSafeFileStem(std::string_view aName);

bool ParseSExprRoot(std::string_view aSrc, SExprNode& aOutRoot);
const SExprNode* FindChild(const SExprNode& aNode, std::string_view aKey);
std::string AtomAt(const SExprNode& aNode, std::size_t aIdx, std::string_view aDefault = {});
bool DoubleAt(const SExprNode& aNode, std::size_t aIdx, double& aOut);
double DoubleAtOr(const SExprNode& aNode, std::size_t aIdx, double aDef);
bool HasFlag(const SExprNode& aNode, std::string_view aFlag);
bool ParseAtXYAngle(const SExprNode& aParent, double& aX, double& aY, double* aAngle = nullptr);
bool ParseXYNode(const SExprNode& aParent, std::string_view aTag, double& aX, double& aY);
ArcGeom2D SolveAltiumArcFromThreePointsYUp(double ax, double ay,
                                           double mx, double my,
                                           double bx, double by);

inline double ParseStrokeWidthMm(const SExprNode& aNode, double aDef = 0.254)
{
    if (const SExprNode* st = FindChild(aNode, "stroke"))
    {
        if (const SExprNode* w = FindChild(*st, "width"))
        {
            return DoubleAtOr(*w, 1, aDef);
        }
    }
    if (const SExprNode* w = FindChild(aNode, "width"))
    {
        return DoubleAtOr(*w, 1, aDef);
    }
    return aDef;
}

struct SchExportSharedState
{
    std::unordered_map<std::string, std::string> ref_to_altium_uid;
    std::map<std::string, std::string>           sch_file_to_ad_rel;  // canonical kicad_sch -> rel .SchDoc name
    std::vector<std::filesystem::path>           ordered_subsheets;
    std::set<std::string>                        visited_canon;
    std::set<std::string>                        used_schdoc_lower;

    std::string AllocateUniqueSchDocName(std::string_view aRawStem)
    {
        const std::string base = SanitizeSafeFileStem(aRawStem);
        std::string       cand = base + ".SchDoc";
        std::string       low  = ToLowerAscii(cand);
        int               seq  = 2;
        while (used_schdoc_lower.count(low))
        {
            cand = base + "_" + std::to_string(seq++) + ".SchDoc";
            low  = ToLowerAscii(cand);
        }
        used_schdoc_lower.insert(low);
        return cand;
    }
};

// Implemented in altium_sch_exporter.cpp
bool ExportSingleSchematicSheet(
    const std::filesystem::path&         aSchPath,
    const std::filesystem::path&         aOutSchDocPath,
    SchExportSharedState&                aShared,
    AltiumExportStats&                   aStats,
    std::vector<AltiumExportDiagnostic>& aDiags,
    std::string&                         aOutContent,
    std::string*                         aOutErr);

// Implemented in altium_pcb_exporter.cpp
bool ExportPcbToAltiumAscii(
    const std::filesystem::path&                        aPcbPath,
    const std::filesystem::path&                        aProPath,
    const std::filesystem::path&                        aOutPcbDocPath,
    const std::unordered_map<std::string, std::string>& aRefToSchUid,
    AltiumExportStats&                                  aStats,
    std::vector<AltiumExportDiagnostic>&                aDiags,
    std::string&                                        aOutContent,
    std::string*                                        aOutErr);

}  // namespace lixteen::fab::altium_detail
