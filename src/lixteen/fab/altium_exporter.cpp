#include "fab/altium_exporter_internal.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/util/fs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::fab
{
namespace altium_detail
{
namespace
{

std::uint64_t Fnv1a64(std::string_view aData) noexcept
{
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : aData)
    {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

struct SExprToken
{
    enum class Kind
    {
        LParen,
        RParen,
        Atom
    };
    Kind        kind = Kind::Atom;
    std::string text;
};

std::vector<SExprToken> TokenizeSExpr(std::string_view aSrc)
{
    std::vector<SExprToken> toks;
    toks.reserve(aSrc.size() / 6);
    std::size_t i = 0;
    const std::size_t n = aSrc.size();
    while (i < n)
    {
        const unsigned char c = static_cast<unsigned char>(aSrc[i]);
        if (c <= ' ')
        {
            ++i;
            continue;
        }
        if (c == '#')
        {
            while (i < n && aSrc[i] != '\n')
            {
                ++i;
            }
            continue;
        }
        if (c == '(')
        {
            toks.push_back({SExprToken::Kind::LParen, {}});
            ++i;
            continue;
        }
        if (c == ')')
        {
            toks.push_back({SExprToken::Kind::RParen, {}});
            ++i;
            continue;
        }
        if (c == '"')
        {
            ++i;
            std::string val;
            while (i < n && aSrc[i] != '"')
            {
                if (aSrc[i] == '\\' && i + 1 < n)
                {
                    const char esc = aSrc[++i];
                    switch (esc)
                    {
                    case 'n': val.push_back('\n'); break;
                    case 'r': val.push_back('\r'); break;
                    case 't': val.push_back('\t'); break;
                    case '"': val.push_back('"'); break;
                    case '\\': val.push_back('\\'); break;
                    default: val.push_back(esc); break;
                    }
                    ++i;
                }
                else
                {
                    val.push_back(aSrc[i++]);
                }
            }
            if (i < n && aSrc[i] == '"')
            {
                ++i;
            }
            toks.push_back({SExprToken::Kind::Atom, std::move(val)});
            continue;
        }
        const std::size_t start = i;
        while (i < n)
        {
            const unsigned char ch = static_cast<unsigned char>(aSrc[i]);
            if (ch <= ' ' || ch == '(' || ch == ')' || ch == '"')
            {
                break;
            }
            ++i;
        }
        toks.push_back({SExprToken::Kind::Atom, std::string(aSrc.substr(start, i - start))});
    }
    return toks;
}

SExprNode ParseSExprList(const std::vector<SExprToken>& aToks, std::size_t& aPos, int aDepth)
{
    SExprNode node;
    node.is_list = true;
    if (aPos >= aToks.size() || aToks[aPos].kind != SExprToken::Kind::LParen)
    {
        return node;
    }
    ++aPos;  // consume '('
    if (aDepth > 64)
    {
        int balance = 1;
        while (aPos < aToks.size() && balance > 0)
        {
            if (aToks[aPos].kind == SExprToken::Kind::LParen)
            {
                ++balance;
            }
            else if (aToks[aPos].kind == SExprToken::Kind::RParen)
            {
                --balance;
            }
            ++aPos;
        }
        return node;
    }
    while (aPos < aToks.size() && aToks[aPos].kind != SExprToken::Kind::RParen)
    {
        if (aToks[aPos].kind == SExprToken::Kind::LParen)
        {
            node.children.push_back(ParseSExprList(aToks, aPos, aDepth + 1));
        }
        else
        {
            SExprNode leaf;
            leaf.is_list = false;
            leaf.atom    = aToks[aPos++].text;
            node.children.push_back(std::move(leaf));
        }
    }
    if (aPos < aToks.size() && aToks[aPos].kind == SExprToken::Kind::RParen)
    {
        ++aPos;
    }
    return node;
}

}  // namespace

std::string PathToUtf8(const std::filesystem::path& aPath)
{
    const auto u8 = aPath.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path PathFromUtf8(std::string_view aUtf8)
{
    return std::filesystem::path(std::u8string(
        reinterpret_cast<const char8_t*>(aUtf8.data()),
        reinterpret_cast<const char8_t*>(aUtf8.data() + aUtf8.size())));
}

bool ReadWholeFileUtf8(const std::filesystem::path& aPath, std::string& aOut)
{
    std::ifstream ifs(aPath, std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    aOut = oss.str();
    // Strip UTF-8 BOM if present
    if (aOut.size() >= 3 &&
        static_cast<unsigned char>(aOut[0]) == 0xEF &&
        static_cast<unsigned char>(aOut[1]) == 0xBB &&
        static_cast<unsigned char>(aOut[2]) == 0xBF)
    {
        aOut.erase(0, 3);
    }
    return true;
}

bool WriteWholeFileBinary(const std::filesystem::path& aPath,
                          std::string_view             aContent,
                          std::string*                 aOutErr)
{
    std::error_code ec;
    if (aPath.has_parent_path())
    {
        std::filesystem::create_directories(aPath.parent_path(), ec);
    }
    std::ofstream ofs(aPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (aOutErr)
        {
            *aOutErr = "无法写入文件: " + PathToUtf8(aPath);
        }
        return false;
    }
    ofs.write(aContent.data(), static_cast<std::streamsize>(aContent.size()));
    if (!ofs.good())
    {
        if (aOutErr)
        {
            *aOutErr = "写入文件失败: " + PathToUtf8(aPath);
        }
        return false;
    }
    return true;
}
std::string MakeAltiumUid8(std::string_view aSeed)
{
    static constexpr char kAlpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::uint64_t         h        = Fnv1a64(aSeed);
    std::string           out(8, 'A');
    for (int i = 0; i < 8; ++i)
    {
        out[static_cast<size_t>(i)] = kAlpha[h % 26ULL];
        h = (h / 26ULL) ^ (h >> 17) ^ (0x9E3779B97F4A7C15ULL * static_cast<std::uint64_t>(i + 1));
    }
    return out;
}

std::string SanitizePipeValue(std::string_view aVal)
{
    std::string out;
    out.reserve(aVal.size());
    for (unsigned char ch : aVal)
    {
        if (ch == '|')
        {
            out.push_back('/');
        }
        else if (ch == '\r')
        {
            continue;
        }
        else if (ch == '\n')
        {
            out += "~1";
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}
std::string AsciiFallbackForProp(std::string_view aUtf8)
{
    std::string out;
    out.reserve(aUtf8.size());
    for (unsigned char ch : aUtf8)
    {
        if (ch >= 0x20 && ch < 0x7F)
        {
            out.push_back(ch == '|' ? '/' : static_cast<char>(ch));
        }
        else if (ch == '\n')
        {
            out += "~1";
        }
        else if (ch >= 0x80)
        {
            // Keep placeholder for non-UTF8 fallback reader while %UTF8% carries full Unicode
            if (out.empty() || out.back() != '?')
            {
                out.push_back('?');
            }
        }
    }
    return out;
}

/// Decodes UTF-8 into UTF-16 code units formatted as comma-separated decimal integers (Altium PCB WIDESTRING).
std::string FormatAltiumWideString(std::string_view aUtf8)
{
    std::vector<std::uint16_t> u16;
    u16.reserve(aUtf8.size());
    std::size_t i = 0;
    while (i < aUtf8.size())
    {
        const unsigned char c0 = static_cast<unsigned char>(aUtf8[i]);
        std::uint32_t       cp = 0;
        if (c0 < 0x80)
        {
            cp = c0;
            i += 1;
        }
        else if ((c0 & 0xE0) == 0xC0 && i + 1 < aUtf8.size())
        {
            cp = ((c0 & 0x1FU) << 6) | (static_cast<unsigned char>(aUtf8[i + 1]) & 0x3FU);
            i += 2;
        }
        else if ((c0 & 0xF0) == 0xE0 && i + 2 < aUtf8.size())
        {
            cp = ((c0 & 0x0FU) << 12) |
                 ((static_cast<unsigned char>(aUtf8[i + 1]) & 0x3FU) << 6) |
                 (static_cast<unsigned char>(aUtf8[i + 2]) & 0x3FU);
            i += 3;
        }
        else if ((c0 & 0xF8) == 0xF0 && i + 3 < aUtf8.size())
        {
            cp = ((c0 & 0x07U) << 18) |
                 ((static_cast<unsigned char>(aUtf8[i + 1]) & 0x3FU) << 12) |
                 ((static_cast<unsigned char>(aUtf8[i + 2]) & 0x3FU) << 6) |
                 (static_cast<unsigned char>(aUtf8[i + 3]) & 0x3FU);
            i += 4;
        }
        else
        {
            cp = '?';
            i += 1;
        }

        if (cp <= 0xFFFFU)
        {
            u16.push_back(static_cast<std::uint16_t>(cp));
        }
        else
        {
            cp -= 0x10000U;
            u16.push_back(static_cast<std::uint16_t>(0xD800U + (cp >> 10)));
            u16.push_back(static_cast<std::uint16_t>(0xDC00U + (cp & 0x3FFU)));
        }
    }

    std::ostringstream oss;
    for (std::size_t idx = 0; idx < u16.size(); ++idx)
    {
        if (idx > 0)
        {
            oss << ',';
        }
        oss << u16[idx];
    }
    return oss.str();
}
std::string FmtMil(double aMm)
{
    const double mil = aMm / kMmPerMil;
    char         buf[64]{};
    std::snprintf(buf, sizeof(buf), "%.4f", mil);
    // Trim redundant trailing zeros for crisp Altium ASCII readability
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0')
        {
            s.pop_back();
        }
        if (!s.empty() && s.back() == '.')
        {
            s.pop_back();
        }
    }
    if (s == "-0")
    {
        s = "0";
    }
    s += "mil";
    return s;
}

std::string FmtNum(double aVal, int aDecimals)
{
    char buf[64]{};
    if (aDecimals <= 0)
    {
        std::snprintf(buf, sizeof(buf), "%.0f", aVal);
    }
    else if (aDecimals == 1)
    {
        std::snprintf(buf, sizeof(buf), "%.1f", aVal);
    }
    else if (aDecimals == 2)
    {
        std::snprintf(buf, sizeof(buf), "%.2f", aVal);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%.4f", aVal);
    }
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0')
        {
            s.pop_back();
        }
        if (!s.empty() && s.back() == '.')
        {
            s.pop_back();
        }
    }
    if (s == "-0")
    {
        s = "0";
    }
    return s;
}

double NormalizeDeg360(double aDeg) noexcept
{
    double a = std::fmod(aDeg, 360.0);
    if (a < 0.0)
    {
        a += 360.0;
    }
    if (std::abs(a - 360.0) < 1e-4 || std::abs(a) < 1e-4)
    {
        a = 0.0;
    }
    return a;
}
std::string StripLibPrefix(std::string_view aRaw)
{
    const size_t colon = aRaw.rfind(':');
    if (colon != std::string_view::npos && colon + 1 < aRaw.size())
    {
        return TrimAscii(aRaw.substr(colon + 1));
    }
    return TrimAscii(aRaw);
}

std::string SanitizeSafeFileStem(std::string_view aName)
{
    std::string out;
    out.reserve(aName.size());
    for (unsigned char ch : aName)
    {
        if (ch < 0x20 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*')
        {
            out.push_back('_');
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
    {
        out.pop_back();
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
    {
        out.erase(out.begin());
    }
    if (out.find("..") != std::string::npos)
    {
        std::size_t pos = 0;
        while ((pos = out.find("..", pos)) != std::string::npos)
        {
            out.replace(pos, 2, "__");
        }
    }
    const std::string upper = [&]() {
        std::string u;
        u.reserve(out.size());
        for (unsigned char c : out)
            u.push_back(static_cast<char>(std::toupper(c)));
        return u;
    }();
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
        (upper.size() == 4 &&
         (upper.rfind("COM", 0) == 0 || upper.rfind("LPT", 0) == 0) &&
         upper[3] >= '1' && upper[3] <= '9'))
    {
        out = "_" + out;
    }
    return out.empty() ? std::string("Project") : out;
}
bool ParseSExprRoot(std::string_view aSrc, SExprNode& aOutRoot)
{
    const auto  toks = TokenizeSExpr(aSrc);
    std::size_t pos  = 0;
    while (pos < toks.size() && toks[pos].kind != SExprToken::Kind::LParen)
    {
        ++pos;
    }
    if (pos >= toks.size())
    {
        return false;
    }
    aOutRoot = ParseSExprList(toks, pos, 0);
    return aOutRoot.is_list && !aOutRoot.children.empty();
}

const SExprNode* FindChild(const SExprNode& aNode, std::string_view aKey)
{
    if (!aNode.is_list)
    {
        return nullptr;
    }
    for (std::size_t i = 1; i < aNode.children.size(); ++i)
    {
        const auto& ch = aNode.children[i];
        if (ch.is_list && ch.Head() == aKey)
        {
            return &ch;
        }
    }
    return nullptr;
}

std::string AtomAt(const SExprNode& aNode, std::size_t aIdx, std::string_view aDefault)
{
    if (aNode.is_list && aIdx < aNode.children.size() && !aNode.children[aIdx].is_list)
    {
        return aNode.children[aIdx].atom;
    }
    return std::string(aDefault);
}

bool DoubleAt(const SExprNode& aNode, std::size_t aIdx, double& aOut)
{
    if (!aNode.is_list || aIdx >= aNode.children.size() || aNode.children[aIdx].is_list)
    {
        return false;
    }
    const std::string& s   = aNode.children[aIdx].atom;
    char*              end = nullptr;
    const double       v   = std::strtod(s.c_str(), &end);
    if (end == s.c_str())
    {
        return false;
    }
    aOut = v;
    return true;
}

double DoubleAtOr(const SExprNode& aNode, std::size_t aIdx, double aDef)
{
    double v = aDef;
    (void)DoubleAt(aNode, aIdx, v);
    return v;
}

bool HasFlag(const SExprNode& aNode, std::string_view aFlag)
{
    if (!aNode.is_list)
    {
        return false;
    }
    for (std::size_t i = 1; i < aNode.children.size(); ++i)
    {
        const auto& ch = aNode.children[i];
        if (!ch.is_list && ch.atom == aFlag)
        {
            return true;
        }
        if (ch.is_list && ch.Head() == aFlag &&
            (ch.children.size() == 1 || AtomAt(ch, 1) == "yes" || AtomAt(ch, 1) == "true"))
        {
            return true;
        }
    }
    return false;
}

bool ParseAtXYAngle(const SExprNode& aParent, double& aX, double& aY, double* aAngle)
{
    const SExprNode* at = FindChild(aParent, "at");
    if (!at)
    {
        return false;
    }
    if (!DoubleAt(*at, 1, aX) || !DoubleAt(*at, 2, aY))
    {
        return false;
    }
    if (aAngle)
    {
        *aAngle = DoubleAtOr(*at, 3, 0.0);
    }
    return true;
}

bool ParseXYNode(const SExprNode& aParent, std::string_view aTag, double& aX, double& aY)
{
    const SExprNode* n = FindChild(aParent, aTag);
    if (!n)
    {
        return false;
    }
    return DoubleAt(*n, 1, aX) && DoubleAt(*n, 2, aY);
}
ArcGeom2D SolveAltiumArcFromThreePointsYUp(double ax, double ay,
                                           double mx, double my,
                                           double bx, double by)
{
    ArcGeom2D res;
    const double d = 2.0 * (ax * (my - by) + mx * (by - ay) + bx * (ay - my));
    if (std::abs(d) < 1e-9)
    {
        return res;
    }
    const double a2 = ax * ax + ay * ay;
    const double m2 = mx * mx + my * my;
    const double b2 = bx * bx + by * by;
    res.cx          = (a2 * (my - by) + m2 * (by - ay) + b2 * (ay - my)) / d;
    res.cy          = (a2 * (bx - mx) + m2 * (ax - bx) + b2 * (mx - ax)) / d;
    res.radius      = std::hypot(ax - res.cx, ay - res.cy);
    if (res.radius < 1e-6)
    {
        return res;
    }

    const double angA = NormalizeDeg360(std::atan2(ay - res.cy, ax - res.cx) * kRadToDeg);
    const double angM = NormalizeDeg360(std::atan2(my - res.cy, mx - res.cx) * kRadToDeg);
    const double angB = NormalizeDeg360(std::atan2(by - res.cy, bx - res.cx) * kRadToDeg);

    // Altium draws arcs CCW from STARTANGLE to ENDANGLE.
    // Check whether moving CCW from angA -> angB passes through angM.
    const double ccwAM = NormalizeDeg360(angM - angA);
    const double ccwAB = NormalizeDeg360(angB - angA);
    if (ccwAM <= ccwAB)
    {
        res.start_deg_ccw = angA;
        res.end_deg_ccw   = angB;
    }
    else
    {
        res.start_deg_ccw = angB;
        res.end_deg_ccw   = angA;
    }
    res.valid = true;
    return res;
}

// ============================================================================
// PART 1: Schematic (.kicad_sch -> Altium ASCII 5.0 .SchDoc)
// ============================================================================
bool ExportSingleSchematicSheetWithContext(
    const std::filesystem::path&         aSchPath,
    const std::filesystem::path&         aOutSchDocPath,
    const AltiumSheetExportContext&      aCtx,
    SchExportSharedState&                aShared,
    AltiumExportStats&                   aStats,
    std::vector<AltiumExportDiagnostic>& aDiags,
    std::string&                         aOutContent,
    std::string*                         aOutErr);
}  // namespace altium_detail

namespace
{
using namespace lixteen::fab::altium_detail;
std::string BuildPrjPcbContent(const std::vector<std::string>& aDocRelativePaths,
                               int                             aNetIdentifierScope = 1,
                               std::string_view                aTopLevelDoc        = {})
{
    // Altium .PrjPcb NetIdentifierScope enum:
    //   0 = Automatic
    //   1 = Flat (Ports global, Net Labels strictly sheet-local)
    //   2 = Hierarchical (Sheet Entries <-> Subsheet Ports, Net Labels strictly sheet-local)
    //   3 = Global (Net Labels & Ports both global)
    std::ostringstream oss;
    oss << "[Design]\r\n"
        << "Version=1.0\r\n"
        << "HierarchyMode=0\r\n"
        << "ChannelRoomNamingStyle=0\r\n"
        << "ReleasesFolder=\r\n"
        << "ChannelDesignatorFormatString=$Component_$RoomName\r\n"
        << "ChannelRoomLevelSeperator=_\r\n"
        << "OpenOutputs=1\r\n"
        << "ArchiveProject=0\r\n"
        << "TimestampOutput=0\r\n"
        << "TopLevelDoc=" << aTopLevelDoc << "\r\n"
        << "UseNetIdentifierScope=1\r\n"
        << "NetIdentifierScope=" << aNetIdentifierScope << "\r\n"
        << "AllowPortNetNames=1\r\n"
        << "AllowSheetEntryNetNames=1\r\n"
        << "AppendSheetNumberToLocalNets=0\r\n"
        << "NetlistSinglePinNets=0\r\n"
        << "DefaultConfiguration=Sources\r\n"
        << "\r\n";

    for (std::size_t i = 0; i < aDocRelativePaths.size(); ++i)
    {
        oss << "[Document" << (i + 1) << "]\r\n"
            << "DocumentPath=" << aDocRelativePaths[i] << "\r\n"
            << "AnnotationEnabled=1\r\n"
            << "AnnotateStartValue=1\r\n"
            << "AnnotationIndexControlEnabled=0\r\n"
            << "AnnotateSuffix=\r\n"
            << "AnnotateScope=All\r\n"
            << "AnnotateOrder=-1\r\n"
            << "DoLibraryUpdate=1\r\n"
            << "DoDatabaseUpdate=1\r\n"
            << "ClassGenCCAutoEnabled=1\r\n"
            << "ClassGenCCAutoRoomEnabled=0\r\n"
            << "ClassGenNCAutoScope=None\r\n"
            << "DItemRevisionGUID=\r\n"
            << "GenerateClassCluster=0\r\n"
            << "DocumentUniqueId=" << MakeAltiumUid8("DOC:" + aDocRelativePaths[i]) << "\r\n"
            << "\r\n";
    }

    oss << "[Modification Levels]\r\n"
        << "Type1=1\r\nType2=1\r\nType3=1\r\nType4=1\r\nType5=1\r\n"
        << "Type6=1\r\nType7=1\r\nType8=1\r\nType9=1\r\nType10=1\r\n"
        << "\r\n"
        << "[Difference Levels]\r\n"
        << "Type1=1\r\nType2=1\r\nType3=1\r\nType4=1\r\nType5=1\r\n"
        << "Type6=1\r\nType7=1\r\nType8=1\r\nType9=1\r\nType10=1\r\n"
        << "\r\n";
    return oss.str();
}

std::string BuildExportReportMarkdown(const std::string&        aProjectName,
                                      const AltiumExportResult& aRes)
{
    std::ostringstream oss;
    oss << "# Lixteen EDA → Altium Designer 导出诊断报告\n\n"
        << "- **工程名称**：`" << aProjectName << "`\n"
        << "- **导出格式**：Altium Designer 原生 ASCII 工程（`.PrjPcb` + Protel Schematic ASCII 5.0 `.SchDoc` + Altium PCB 5.0/6.0 ASCII `.PcbDoc`，兼容 AD16–AD24+）\n\n"
        << "## 1. 导出文件清单\n\n";
    if (!aRes.prjpcb_path.empty())
    {
        oss << "- 工程文件：`"<< PathToUtf8(aRes.prjpcb_path.filename()) << "`\n";
    }
    for (const auto& s : aRes.schdoc_paths)
    {
        oss << "- 原理图：`"<< PathToUtf8(s.filename()) << "`\n";
    }
    if (!aRes.pcbdoc_path.empty())
    {
        oss << "- PCB：`"<< PathToUtf8(aRes.pcbdoc_path.filename()) << "`\n";
    }
    if (!aRes.zip_path.empty())
    {
        oss << "- 打包压缩包：`"<< PathToUtf8(aRes.zip_path.filename()) << "`\n";
    }

    oss << "\n## 2. 对象转换统计\n\n"
        << "| 类别 | 统计项 | 数量 |\n"
        << "| --- | --- | ---: |\n"
        << "| 原理图 | 图纸页数 (`.SchDoc`) | " << aRes.stats.schematic_sheets << " |\n"
        << "| 原理图 | 器件符号 (`RECORD=1`) | " << aRes.stats.schematic_symbols << " |\n"
        << "| 原理图 | 器件引脚 (`RECORD=2`) | " << aRes.stats.schematic_pins << " |\n"
        << "| 原理图 | 导线 / 总线 | " << aRes.stats.schematic_wires << " / " << aRes.stats.schematic_buses << " |\n"
        << "| 原理图 | 网络标号 / 端口 | " << aRes.stats.schematic_labels << " |\n"
        << "| 原理图 | 电源与地端口 (`RECORD=17`) | " << aRes.stats.schematic_power_ports << " |\n"
        << "| 原理图 | 差分对标识 (`RECORD=43`) | " << aRes.stats.schematic_diff_pairs << " |\n"
        << "| 原理图 | 连接点 / No-ERC / 子图框 | " << aRes.stats.schematic_junctions << " / "
        << aRes.stats.schematic_no_ercs << " / " << aRes.stats.schematic_subsheets << " |\n"
        << "| PCB | 铜箔层数 | " << aRes.stats.pcb_copper_layers << " |\n"
        << "| PCB | 网络 / 网络类 / 差分对 | " << aRes.stats.pcb_nets << " / "
        << aRes.stats.pcb_net_classes << " / " << aRes.stats.pcb_diff_pairs << " |\n"
        << "| PCB | 封装器件 / 焊盘 | " << aRes.stats.pcb_components << " / " << aRes.stats.pcb_pads << " |\n"
        << "| PCB | 走线 / 圆弧 / 过孔 | " << aRes.stats.pcb_tracks << " / "
        << aRes.stats.pcb_arcs << " / " << aRes.stats.pcb_vias << " |\n"
        << "| PCB | 覆铜与禁布区 / 丝印文字 / DRC 规则 | " << aRes.stats.pcb_zones << " / "
        << aRes.stats.pcb_texts << " / " << aRes.stats.pcb_rules << " |\n";

    oss << "\n## 3. Altium Designer 打开与核对建议\n\n"
        << "1. 在 Altium Designer 中直接双击打开 `" << aProjectName << ".PrjPcb`（或单独打开 `.SchDoc` / `.PcbDoc`），可按需另存为标准二进制格式。\n"
        << "2. 若包含覆铜区域，打开 `.PcbDoc` 后请执行 `Tools → Polygon Pours → Repour All`（快捷 `T → G → A`）刷新铺铜。\n"
        << "3. 建议在 AD 中执行一次 `Project → Compile PCB Project` 与 `Tools → Design Rule Check` 复核工程连通性与规则。\n";

    if (!aRes.diagnostics.empty())
    {
        oss << "\n## 4. 诚实映射诊断说明\n\n";
        for (const auto& d : aRes.diagnostics)
        {
            oss << "- **[" << (d.severity == "warning" ? "注意" : "提示") << " · " << d.code << "]** "
                << d.message << "\n";
        }
    }
    return oss.str();
}

}  // namespace

using namespace lixteen::fab::altium_detail;

AltiumExportResult ExportAltiumDesignerProject(const AltiumExportOptions& aOptions)
{
    AltiumExportResult res;
    std::error_code    ec;

    if (aOptions.project_file.empty() || !std::filesystem::exists(aOptions.project_file, ec))
    {
        res.error_message = "未找到源工程或设计文件: " + PathToUtf8(aOptions.project_file);
        return res;
    }

    // Resolve .kicad_pro, root .kicad_sch, and .kicad_pcb from input path
    std::filesystem::path projDir;
    std::filesystem::path proFile;
    std::filesystem::path rootSchFile;
    std::filesystem::path pcbFile;
    std::string           projStem = TrimAscii(aOptions.project_name);

    const std::string extLow = ToLowerAscii(PathToUtf8(aOptions.project_file.extension()));
    if (std::filesystem::is_directory(aOptions.project_file, ec))
    {
        projDir = aOptions.project_file;
        std::vector<std::filesystem::path> schCandidates;
        std::vector<std::filesystem::path> pcbCandidates;
        for (const auto& entry : std::filesystem::directory_iterator(projDir, ec))
        {
            if (!entry.is_regular_file(ec)) continue;
            const std::string e = ToLowerAscii(PathToUtf8(entry.path().extension()));
            if (e == ".kicad_pro" && proFile.empty()) proFile = entry.path();
            else if (e == ".kicad_sch") schCandidates.push_back(entry.path());
            else if (e == ".kicad_pcb") pcbCandidates.push_back(entry.path());
        }
        std::sort(schCandidates.begin(), schCandidates.end());
        std::sort(pcbCandidates.begin(), pcbCandidates.end());

        if (!proFile.empty())
        {
            const std::string stemLow = ToLowerAscii(PathToUtf8(proFile.stem()));
            for (const auto& s : schCandidates)
            {
                if (ToLowerAscii(PathToUtf8(s.stem())) == stemLow)
                {
                    rootSchFile = s;
                    break;
                }
            }
            for (const auto& p : pcbCandidates)
            {
                if (ToLowerAscii(PathToUtf8(p.stem())) == stemLow)
                {
                    pcbFile = p;
                    break;
                }
            }
        }
        if (rootSchFile.empty() && !schCandidates.empty())
        {
            // Pick the top-level .kicad_sch that is not referenced as a Sheetfile by another sheet
            std::set<std::string> referencedSubFiles;
            for (const auto& s : schCandidates)
            {
                std::string txt;
                SExprNode   rt;
                if (!ReadWholeFileUtf8(s, txt) || !ParseSExprRoot(txt, rt)) continue;
                for (std::size_t i = 1; i < rt.children.size(); ++i)
                {
                    const auto& ch = rt.children[i];
                    if (!ch.is_list || ch.Head() != "sheet") continue;
                    for (std::size_t k = 1; k < ch.children.size(); ++k)
                    {
                        const auto& pr = ch.children[k];
                        if (pr.is_list && pr.Head() == "property")
                        {
                            const std::string pn = ToLowerAscii(TrimAscii(AtomAt(pr, 1)));
                            if (pn == "sheetfile" || pn == "sheet file")
                            {
                                const auto sub = s.parent_path() / PathFromUtf8(AtomAt(pr, 2));
                                referencedSubFiles.insert(
                                    ToLowerAscii(PathToUtf8(std::filesystem::weakly_canonical(sub, ec))));
                            }
                        }
                    }
                }
            }
            for (const auto& s : schCandidates)
            {
                const std::string key =
                    ToLowerAscii(PathToUtf8(std::filesystem::weakly_canonical(s, ec)));
                if (!referencedSubFiles.count(key))
                {
                    rootSchFile = s;
                    break;
                }
            }
            if (rootSchFile.empty()) rootSchFile = schCandidates.front();
        }
        if (pcbFile.empty() && !pcbCandidates.empty()) pcbFile = pcbCandidates.front();
    }
    else if (extLow == ".kicad_pro")
    {
        proFile = aOptions.project_file;
        projDir = proFile.parent_path();
        const std::string stem = PathToUtf8(proFile.stem());
        const auto candSch     = projDir / PathFromUtf8(stem + ".kicad_sch");
        const auto candPcb     = projDir / PathFromUtf8(stem + ".kicad_pcb");
        if (std::filesystem::exists(candSch, ec)) rootSchFile = candSch;
        if (std::filesystem::exists(candPcb, ec)) pcbFile = candPcb;
    }
    else if (extLow == ".kicad_sch")
    {
        rootSchFile = aOptions.project_file;
        projDir     = rootSchFile.parent_path();
        const std::string stem = PathToUtf8(rootSchFile.stem());
        const auto candPro     = projDir / PathFromUtf8(stem + ".kicad_pro");
        const auto candPcb     = projDir / PathFromUtf8(stem + ".kicad_pcb");
        if (std::filesystem::exists(candPro, ec)) proFile = candPro;
        if (std::filesystem::exists(candPcb, ec)) pcbFile = candPcb;
    }
    else if (extLow == ".kicad_pcb")
    {
        pcbFile = aOptions.project_file;
        projDir = pcbFile.parent_path();
        const std::string stem = PathToUtf8(pcbFile.stem());
        const auto candPro     = projDir / PathFromUtf8(stem + ".kicad_pro");
        const auto candSch     = projDir / PathFromUtf8(stem + ".kicad_sch");
        if (std::filesystem::exists(candPro, ec)) proFile = candPro;
        if (std::filesystem::exists(candSch, ec)) rootSchFile = candSch;
    }
    else
    {
        res.error_message = "不支持的源工程文件类型: " + PathToUtf8(aOptions.project_file.filename());
        return res;
    }

    if (projStem.empty())
    {
        if (!proFile.empty()) projStem = PathToUtf8(proFile.stem());
        else if (!rootSchFile.empty()) projStem = PathToUtf8(rootSchFile.stem());
        else if (!pcbFile.empty()) projStem = PathToUtf8(pcbFile.stem());
        else projStem = PathToUtf8(projDir.filename());
    }
    projStem = SanitizeSafeFileStem(projStem);

    if ((!aOptions.export_schematics || rootSchFile.empty()) &&
        (!aOptions.export_pcb || pcbFile.empty()))
    {
        res.error_message = "工程目录中未发现可导出的原理图 (.kicad_sch) 或 PCB (.kicad_pcb) 文件。";
        return res;
    }

    res.output_dir = aOptions.output_dir.empty()
                         ? (projDir / "Altium_Export" / PathFromUtf8(projStem + "_AD"))
                         : aOptions.output_dir;
    std::filesystem::create_directories(res.output_dir, ec);
    if (ec)
    {
        res.error_message = "无法创建 Altium 导出目录: " + PathToUtf8(res.output_dir);
        return res;
    }

    std::vector<std::pair<std::string, std::string>> zipFiles;
    std::vector<std::string>                         prjDocs;
    SchExportSharedState                             schShared;
    int                                              prjNetIdentifierScope = 1;
    std::string                                      topLevelSchDocName;
    std::map<std::string, std::string>               kicadPcbNetToAltiumNet;

    // 1. Export Root Schematic + Recursively Discovered Sub-Sheet Instances (.SchDoc)
    if (aOptions.export_schematics && !rootSchFile.empty())
    {
        struct PlannedSheetInstance
        {
            std::filesystem::path    src_path;
            std::string              canon_key;
            bool                     is_root             = false;
            bool                     exists_on_disk      = true;
            std::size_t              ordinal_for_file    = 0;
            std::string              kiid_path;
            std::string              sheet_symbol_uuid;
            std::string              human_path;
            std::string              room_name;
            std::string              ad_filename;
            std::set<std::string>    local_labels;
            std::set<std::string>    global_labels;
            int                      hier_label_count    = 0;
            int                      sheet_pin_count     = 0;
            std::vector<int>         child_plan_indices;
            std::vector<std::string> child_fallback_names;
        };

        std::vector<PlannedSheetInstance>    plans;
        std::map<std::string, std::size_t>   fileInstanceCounts;
        std::set<std::string>                allGlobalAndPowerNets;

        auto canonicalKey = [&](const std::filesystem::path& p) -> std::string {
            std::error_code cec;
            const auto      wc = std::filesystem::weakly_canonical(p, cec);
            return ToLowerAscii(PathToUtf8(cec ? p.lexically_normal() : wc));
        };

        std::function<int(const std::filesystem::path&,
                          bool,
                          const std::string&,
                          const std::string&,
                          const std::string&,
                          const std::string&,
                          std::set<std::string>&,
                          int)>
            prescanSheetRec = [&](const std::filesystem::path& schPath,
                                  bool                         isRoot,
                                  const std::string&           parentKiidPath,
                                  const std::string&           sheetSymUuid,
                                  const std::string&           humanPath,
                                  const std::string&           roomName,
                                  std::set<std::string>&       ancestorCanons,
                                  int                          depth) -> int {
            if (depth > 16)
            {
                return -1;
            }
            const std::string cKey = canonicalKey(schPath);
            if (ancestorCanons.count(cKey))
            {
                return -1;  // Break circular sheet inclusion while allowing sibling multi-channel instances
            }

            std::string raw;
            SExprNode   rt;
            const bool  readable = ReadWholeFileUtf8(schPath, raw) && ParseSExprRoot(raw, rt) && rt.Head() == "kicad_sch";

            std::string curKiidPath = parentKiidPath;
            if (isRoot)
            {
                std::string rootUuid;
                if (readable)
                {
                    if (const SExprNode* uu = FindChild(rt, "uuid"))
                    {
                        rootUuid = TrimAscii(AtomAt(*uu, 1));
                    }
                }
                curKiidPath = rootUuid.empty() ? std::string("/") : ("/" + rootUuid);
            }
            else if (!sheetSymUuid.empty())
            {
                curKiidPath = (parentKiidPath == "/" || parentKiidPath.empty())
                                  ? ("/" + sheetSymUuid)
                                  : (parentKiidPath + "/" + sheetSymUuid);
            }

            const int planIdx = static_cast<int>(plans.size());
            PlannedSheetInstance plan;
            plan.src_path          = schPath;
            plan.canon_key         = cKey;
            plan.is_root           = isRoot;
            plan.exists_on_disk    = readable;
            plan.ordinal_for_file  = fileInstanceCounts[cKey]++;
            plan.kiid_path         = curKiidPath;
            plan.sheet_symbol_uuid = sheetSymUuid;
            plan.human_path        = humanPath;
            plan.room_name         = roomName;
            plans.push_back(std::move(plan));

            if (!readable)
            {
                return planIdx;
            }

            struct ChildSheetRef
            {
                std::string           sheet_name;
                std::string           sheet_file;
                std::string           sheet_uuid;
                std::filesystem::path resolved_path;
                bool                  exists = false;
            };
            std::vector<ChildSheetRef> childrenToVisit;

            for (std::size_t i = 1; i < rt.children.size(); ++i)
            {
                const auto& n = rt.children[i];
                if (!n.is_list) continue;
                const std::string& h = n.Head();
                if (h == "label")
                {
                    const std::string txt = TrimAscii(AtomAt(n, 1));
                    if (!txt.empty()) plans[static_cast<std::size_t>(planIdx)].local_labels.insert(txt);
                }
                else if (h == "global_label")
                {
                    const std::string txt = TrimAscii(AtomAt(n, 1));
                    if (!txt.empty())
                    {
                        plans[static_cast<std::size_t>(planIdx)].global_labels.insert(txt);
                        allGlobalAndPowerNets.insert(txt);
                    }
                }
                else if (h == "hierarchical_label")
                {
                    ++plans[static_cast<std::size_t>(planIdx)].hier_label_count;
                }
                else if (h == "symbol")
                {
                    const SExprNode* libIdN = FindChild(n, "lib_id");
                    const std::string libId = libIdN ? AtomAt(*libIdN, 1) : std::string();
                    std::string       refV, valV;
                    for (std::size_t k = 1; k < n.children.size(); ++k)
                    {
                        const auto& ch = n.children[k];
                        if (ch.is_list && ch.Head() == "property")
                        {
                            const std::string pn = AtomAt(ch, 1);
                            if (pn == "Reference") refV = AtomAt(ch, 2);
                            else if (pn == "Value") valV = AtomAt(ch, 2);
                        }
                    }
                    if (ToLowerAscii(libId).rfind("power:", 0) == 0 || (!refV.empty() && refV[0] == '#'))
                    {
                        if (!valV.empty() && ToLowerAscii(valV) != "pwr_flag")
                        {
                            allGlobalAndPowerNets.insert(valV);
                        }
                    }
                }
                else if (h == "sheet")
                {
                    ChildSheetRef cref;
                    cref.sheet_name = "SubSheet";
                    if (const SExprNode* uu = FindChild(n, "uuid"))
                    {
                        cref.sheet_uuid = TrimAscii(AtomAt(*uu, 1));
                    }
                    for (std::size_t k = 1; k < n.children.size(); ++k)
                    {
                        const auto& ch = n.children[k];
                        if (!ch.is_list) continue;
                        if (ch.Head() == "property")
                        {
                            const std::string pn = ToLowerAscii(TrimAscii(AtomAt(ch, 1)));
                            const std::string pv = AtomAt(ch, 2);
                            if (pn == "sheetname" || pn == "sheet name") cref.sheet_name = pv;
                            else if (pn == "sheetfile" || pn == "sheet file") cref.sheet_file = pv;
                        }
                        else if (ch.Head() == "pin")
                        {
                            ++plans[static_cast<std::size_t>(planIdx)].sheet_pin_count;
                        }
                    }
                    if (!cref.sheet_file.empty())
                    {
                        cref.resolved_path = schPath.parent_path() / PathFromUtf8(cref.sheet_file);
                        std::error_code sec;
                        cref.exists = std::filesystem::exists(cref.resolved_path, sec);
                    }
                    childrenToVisit.push_back(std::move(cref));
                }
            }

            ancestorCanons.insert(cKey);
            for (const auto& cref : childrenToVisit)
            {
                if (cref.exists)
                {
                    const std::string childHuman =
                        (humanPath.empty() || humanPath.back() != '/')
                            ? (humanPath + "/" + cref.sheet_name + "/")
                            : (humanPath + cref.sheet_name + "/");
                    const int childIdx = prescanSheetRec(
                        cref.resolved_path,
                        false,
                        curKiidPath,
                        cref.sheet_uuid,
                        childHuman,
                        cref.sheet_name,
                        ancestorCanons,
                        depth + 1);
                    plans[static_cast<std::size_t>(planIdx)].child_plan_indices.push_back(childIdx);
                    plans[static_cast<std::size_t>(planIdx)].child_fallback_names.emplace_back();
                }
                else
                {
                    const std::string fallbackStem =
                        cref.sheet_file.empty() ? cref.sheet_name
                                                : PathToUtf8(PathFromUtf8(cref.sheet_file).stem());
                    plans[static_cast<std::size_t>(planIdx)].child_plan_indices.push_back(-1);
                    plans[static_cast<std::size_t>(planIdx)].child_fallback_names.push_back(
                        schShared.AllocateUniqueSchDocName(fallbackStem));
                }
            }
            ancestorCanons.erase(cKey);
            return planIdx;
        };

        std::set<std::string> activeAncestors;
        (void)prescanSheetRec(
            rootSchFile, true, "/", "", "/", PathToUtf8(rootSchFile.stem()), activeAncestors, 0);

        // Allocate .SchDoc names: single-instance files keep "<stem>.SchDoc",
        // while multi-channel instances of the same .kicad_sch get distinct "<stem>_<SheetName>.SchDoc" files!
        bool        hasAnySheetPins      = false;
        bool        hasAnyGlobalLabels   = false;
        int         subsheetLocalLabels  = 0;
        int         sheetsWithLocalLabel = 0;
        bool        hasMultiInstanceFile = false;
        std::map<std::string, int> localLabelSheetOccurrenceCount;

        for (auto& pl : plans)
        {
            const std::size_t totalInsts = fileInstanceCounts[pl.canon_key];
            if (totalInsts >= 2)
            {
                hasMultiInstanceFile = true;
            }
            if (pl.is_root || totalInsts <= 1)
            {
                pl.ad_filename = schShared.AllocateUniqueSchDocName(PathToUtf8(pl.src_path.stem()));
                schShared.sch_file_to_ad_rel[pl.canon_key] = pl.ad_filename;
            }
            else
            {
                const std::string chSuffix =
                    SanitizeSafeFileStem(pl.room_name.empty()
                                             ? ("Ch" + std::to_string(pl.ordinal_for_file + 1))
                                             : pl.room_name);
                pl.ad_filename = schShared.AllocateUniqueSchDocName(
                    PathToUtf8(pl.src_path.stem()) + "_" + chSuffix);
            }

            if (pl.sheet_pin_count > 0 || pl.hier_label_count > 0) hasAnySheetPins = true;
            if (!pl.global_labels.empty()) hasAnyGlobalLabels = true;
            if (!pl.local_labels.empty())
            {
                ++sheetsWithLocalLabel;
                if (!pl.is_root)
                {
                    subsheetLocalLabels += static_cast<int>(pl.local_labels.size());
                }
                for (const auto& lbl : pl.local_labels)
                {
                    ++localLabelSheetOccurrenceCount[lbl];
                }
            }
        }

        const std::size_t totalSheets    = plans.size();
        const std::size_t totalSubsheets = (totalSheets > 1) ? (totalSheets - 1) : 0;
        if (totalSheets <= 1)
        {
            prjNetIdentifierScope = 1;  // Flat: Ports global, Net Labels sheet-local
        }
        else if (!hasAnySheetPins)
        {
            prjNetIdentifierScope = 1;  // Flat multi-sheet: RECORD=18 Ports global, RECORD=25 Net Labels strictly sheet-local
        }
        else if (!hasAnyGlobalLabels || subsheetLocalLabels > 0 ||
                 sheetsWithLocalLabel >= 2 || totalSubsheets >= 2 || hasMultiInstanceFile)
        {
            prjNetIdentifierScope = 2;  // Hierarchical: Sheet Entries <-> Ports, Net Labels sheet-local, global_label -> RECORD=17
        }
        else
        {
            prjNetIdentifierScope = 3;
        }
        res.stats.net_identifier_scope = prjNetIdentifierScope;

        if (!plans.empty())
        {
            topLevelSchDocName = (totalSheets > 1) ? plans[0].ad_filename : std::string();
        }

        // Build KiCad hierarchical PCB net ("/Buck1/FB") -> Altium compiled net ("FB_Buck1" / "FB") map
        for (const auto& pl : plans)
        {
            const std::string roomClean = SanitizeSafeFileStem(
                pl.room_name.empty() ? PathToUtf8(pl.ad_filename).substr(0, pl.ad_filename.find('.'))
                                     : pl.room_name);
            for (const auto& lbl : pl.local_labels)
            {
                const std::string kicadHierNet = pl.human_path + lbl;
                const bool        needsRoomDisambig =
                    (prjNetIdentifierScope != 3) &&
                    (localLabelSheetOccurrenceCount[lbl] >= 2 || allGlobalAndPowerNets.count(lbl) > 0);
                const std::string altCompiledNet =
                    needsRoomDisambig ? (lbl + "_" + roomClean) : lbl;
                if (kicadHierNet != altCompiledNet)
                {
                    kicadPcbNetToAltiumNet[kicadHierNet] = altCompiledNet;
                }
            }
        }

        // Export every planned sheet instance
        for (std::size_t idx = 0; idx < plans.size(); ++idx)
        {
            const auto& pl = plans[idx];
            if (!pl.exists_on_disk)
            {
                res.error_message = "无法读取原理图文件: " + PathToUtf8(pl.src_path);
                return res;
            }

            AltiumSheetExportContext ctx;
            ctx.is_root                   = pl.is_root;
            ctx.net_identifier_scope      = prjNetIdentifierScope;
            ctx.instance_ordinal_for_file = pl.ordinal_for_file;
            ctx.project_name              = projStem;
            ctx.kiid_path                 = pl.kiid_path;
            ctx.sheet_symbol_uuid         = pl.sheet_symbol_uuid;
            ctx.human_path                = pl.human_path;
            ctx.child_sheet_ad_names.reserve(pl.child_plan_indices.size());
            for (std::size_t ci = 0; ci < pl.child_plan_indices.size(); ++ci)
            {
                const int childIdx = pl.child_plan_indices[ci];
                if (childIdx >= 0 && static_cast<std::size_t>(childIdx) < plans.size())
                {
                    ctx.child_sheet_ad_names.push_back(plans[static_cast<std::size_t>(childIdx)].ad_filename);
                }
                else
                {
                    ctx.child_sheet_ad_names.push_back(pl.child_fallback_names[ci]);
                }
            }

            const std::filesystem::path outSchPath = res.output_dir / PathFromUtf8(pl.ad_filename);
            std::string                 schBytes;
            std::string                 schErr;
            if (!ExportSingleSchematicSheetWithContext(
                    pl.src_path, outSchPath, ctx, schShared, res.stats, res.diagnostics, schBytes, &schErr))
            {
                res.error_message = schErr;
                return res;
            }
            res.schdoc_paths.push_back(outSchPath);
            prjDocs.push_back(pl.ad_filename);
            zipFiles.emplace_back(pl.ad_filename, std::move(schBytes));
        }
    }

    // 2. Export PCB (.PcbDoc)
    if (aOptions.export_pcb && !pcbFile.empty())
    {
        const std::string           pcbAdName  = projStem + ".PcbDoc";
        const std::filesystem::path outPcbPath = res.output_dir / PathFromUtf8(pcbAdName);
        std::string                 pcbBytes;
        std::string                 pcbErr;
        if (!ExportPcbToAltiumAscii(
                pcbFile, proFile, outPcbPath, schShared.ref_to_altium_uid, res.stats, res.diagnostics, pcbBytes, &pcbErr))
        {
            res.error_message = pcbErr;
            return res;
        }
        if (!kicadPcbNetToAltiumNet.empty())
        {
            // Keep .PcbDoc net names consistent with Altium's compiled schematic netlist
            // without colliding with any pre-existing target net name on the PCB.
            std::set<std::string> existingPcbNets;
            {
                std::size_t scanPos = 0;
                while ((scanPos = pcbBytes.find("|RECORD=Net|", scanPos)) != std::string::npos)
                {
                    const std::size_t lineEnd = pcbBytes.find("\r\n", scanPos);
                    const std::size_t nmPos   = pcbBytes.find("|NAME=", scanPos);
                    if (nmPos != std::string::npos && (lineEnd == std::string::npos || nmPos < lineEnd))
                    {
                        const std::size_t valStart = nmPos + 6;
                        const std::size_t valEnd   = pcbBytes.find_first_of("|\r\n", valStart);
                        existingPcbNets.insert(pcbBytes.substr(valStart, valEnd - valStart));
                    }
                    scanPos = (lineEnd == std::string::npos) ? pcbBytes.size() : (lineEnd + 2);
                }
            }

            bool pcbNetsModified = false;
            auto replaceAllExact = [](std::string& hay, std::string_view needle, std::string_view repl) -> bool {
                if (needle.empty() || needle == repl) return false;
                bool        changed = false;
                std::size_t pos     = 0;
                while ((pos = hay.find(needle, pos)) != std::string::npos)
                {
                    hay.replace(pos, needle.size(), repl);
                    pos += repl.size();
                    changed = true;
                }
                return changed;
            };

            for (const auto& [kicadNet, altNet] : kicadPcbNetToAltiumNet)
            {
                const std::string srcSan = SanitizePipeValue(kicadNet);
                const std::string dstSan = SanitizePipeValue(altNet);
                if (!existingPcbNets.count(srcSan) || existingPcbNets.count(dstSan))
                {
                    continue;
                }
                if (replaceAllExact(pcbBytes, "|NAME=" + srcSan + "|", "|NAME=" + dstSan + "|"))
                {
                    pcbNetsModified = true;
                    existingPcbNets.erase(srcSan);
                    existingPcbNets.insert(dstSan);
                    (void)replaceAllExact(pcbBytes, "InNet('" + srcSan + "')", "InNet('" + dstSan + "')");
                    (void)replaceAllExact(pcbBytes, "|POSITIVENETNAME=" + srcSan + "|", "|POSITIVENETNAME=" + dstSan + "|");
                    (void)replaceAllExact(pcbBytes, "|NEGATIVENETNAME=" + srcSan + "|", "|NEGATIVENETNAME=" + dstSan + "|");
                }
            }
            if (pcbNetsModified)
            {
                if (!WriteWholeFileBinary(outPcbPath, pcbBytes, &pcbErr))
                {
                    res.error_message = pcbErr;
                    return res;
                }
            }
        }
        res.pcbdoc_path = outPcbPath;
        prjDocs.push_back(pcbAdName);
        zipFiles.emplace_back(pcbAdName, std::move(pcbBytes));
    }

    // 3. Export Altium Project Index (.PrjPcb)
    if (aOptions.export_project_file && !prjDocs.empty())
    {
        const std::string           prjName  = projStem + ".PrjPcb";
        const std::filesystem::path prjPath  = res.output_dir / PathFromUtf8(prjName);
        const std::string           prjBytes =
            BuildPrjPcbContent(prjDocs, prjNetIdentifierScope, topLevelSchDocName);
        std::string                 prjErr;
        if (!WriteWholeFileBinary(prjPath, prjBytes, &prjErr))
        {
            res.error_message = prjErr;
            return res;
        }
        res.prjpcb_path = prjPath;
        zipFiles.emplace_back(prjName, prjBytes);
    }

    // 4 & 5. Write Honest Conversion Diagnostic Report (.md) & Optional One-File ZIP Archive
    const std::filesystem::path zipPath = res.output_dir / PathFromUtf8(projStem + "_Altium.zip");
    const std::string           repName = projStem + "_Altium_Export_Report.md";
    const std::filesystem::path repPath = res.output_dir / PathFromUtf8(repName);
    if (aOptions.export_zip_bundle && !zipFiles.empty())
    {
        res.zip_path = zipPath;
    }
    if (aOptions.export_report)
    {
        const std::string repBytes = BuildExportReportMarkdown(projStem, res);
        std::string       repErr;
        if (WriteWholeFileBinary(repPath, repBytes, &repErr))
        {
            res.report_path = repPath;
            zipFiles.emplace_back(repName, repBytes);
        }
    }
    if (aOptions.export_zip_bundle && !zipFiles.empty())
    {
        std::string zipErr;
        if (!WriteZipArchive(zipPath, zipFiles, &zipErr))
        {
            res.zip_path.clear();
            res.diagnostics.push_back({
                "warning",
                "project",
                "ZIP_PACK_SKIPPED",
                "ZIP 打包失败（原始 .PrjPcb/.SchDoc/.PcbDoc 已正常导出）：" + zipErr});
            if (aOptions.export_report)
            {
                const std::string updatedRep = BuildExportReportMarkdown(projStem, res);
                std::string       ignoredErr;
                (void)WriteWholeFileBinary(repPath, updatedRep, &ignoredErr);
            }
        }
    }

    res.ok = true;
    return res;
}

}  // namespace lixteen::fab
