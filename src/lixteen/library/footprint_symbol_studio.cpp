#include "lixteen/library/footprint_symbol_studio.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unordered_map>

#ifdef LIXTEEN_HAS_ZLIB
#include <zlib.h>
#endif

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace lixteen::library
{

namespace
{

constexpr double kPi = 3.14159265358979323846;

inline std::string Trim(std::string_view aText)
{
    return lixteen::util::TrimAscii(aText);
}

inline std::string ToLower(std::string_view aText)
{
    return lixteen::util::ToLowerAscii(aText);
}

inline std::string ToUpper(std::string_view aText)
{
    std::string out(aText);
    for (char& ch : out)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

inline double Round3(double aVal)
{
    return std::round(aVal * 1000.0) / 1000.0;
}

inline double SnapToStep(double aVal, double aStep)
{
    if (aStep <= 1e-9)
    {
        return aVal;
    }
    return std::round(aVal / aStep) * aStep;
}

bool TryParseDouble(std::string_view aRaw, double& aOut)
{
    std::string s = Trim(aRaw);
    if (s.empty())
    {
        return false;
    }
    // Strip trailing units like "mm", "um", "ps", "mil"
    std::size_t endPos = 0;
    while (endPos < s.size())
    {
        const char c = s[endPos];
        if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E')
        {
            ++endPos;
        }
        else
        {
            break;
        }
    }
    if (endPos == 0)
    {
        return false;
    }
    try
    {
        aOut = std::stod(s.substr(0, endPos));
        return std::isfinite(aOut);
    }
    catch (...)
    {
        return false;
    }
}

std::string NormalizeElectricalType(std::string_view aRaw)
{
    const std::string low = ToLower(Trim(aRaw));
    if (low.empty())
    {
        return "passive";
    }
    if (low == "in" || low == "input" || low == "i")
    {
        return "input";
    }
    if (low == "out" || low == "output" || low == "o")
    {
        return "output";
    }
    if (low == "bidir" || low == "bidirectional" || low == "io" || low == "i/o" || low == "bi")
    {
        return "bidirectional";
    }
    if (low == "tri" || low == "tristate" || low == "tri_state" || low == "tri-state")
    {
        return "tri_state";
    }
    if (low == "pwr_in" || low == "power_in" || low == "power-in" || low == "power_input" ||
        low == "power" || low == "pwr" || low == "gnd" || low == "vcc" || low == "vdd")
    {
        return "power_in";
    }
    if (low == "pwr_out" || low == "power_out" || low == "power-out" || low == "power_output" || low == "pwro")
    {
        return "power_out";
    }
    if (low == "oc" || low == "open_collector" || low == "open-collector" ||
        low == "od" || low == "open_drain" || low == "open-drain")
    {
        return "open_collector";
    }
    if (low == "oe" || low == "open_emitter" || low == "open-emitter")
    {
        return "open_emitter";
    }
    if (low == "nc" || low == "no_connect" || low == "no-connect" || low == "unconnected" || low == "not_connected")
    {
        return "no_connect";
    }
    if (low == "unspecified" || low == "unspec")
    {
        return "unspecified";
    }
    if (low == "free")
    {
        return "free";
    }
    return "passive";
}

std::string NormalizePinSide(std::string_view aRaw)
{
    const std::string up = ToUpper(Trim(aRaw));
    if (up == "L" || up == "LEFT")
    {
        return "L";
    }
    if (up == "R" || up == "RIGHT")
    {
        return "R";
    }
    if (up == "T" || up == "TOP" || up == "U" || up == "UP")
    {
        return "T";
    }
    if (up == "B" || up == "BOTTOM" || up == "D" || up == "DOWN")
    {
        return "B";
    }
    return "L";
}

bool LooksLikeActiveLowName(std::string_view aName)
{
    const std::string s = Trim(aName);
    if (s.empty())
    {
        return false;
    }
    if (s.front() == '~' || s.front() == '/' || s.front() == '!')
    {
        return true;
    }
    const std::string up = ToUpper(s);
    if (up.size() >= 3 && (up.ends_with("_N") || up.ends_with("_B") || up.ends_with("#")))
    {
        return true;
    }
    if (up == "NRST" || up == "NRESET" || up == "NCS" || up == "NOE" || up == "NWE" || up == "NINT")
    {
        return true;
    }
    return false;
}

std::vector<std::string> SplitCsvOrTsvLine(std::string_view aLine, char aDelim)
{
    std::vector<std::string> cols;
    std::string              cur;
    bool                     inQuotes = false;
    for (std::size_t i = 0; i < aLine.size(); ++i)
    {
        const char c = aLine[i];
        if (c == '"')
        {
            if (inQuotes && i + 1 < aLine.size() && aLine[i + 1] == '"')
            {
                cur.push_back('"');
                ++i;
            }
            else
            {
                inQuotes = !inQuotes;
            }
        }
        else if (!inQuotes && c == aDelim)
        {
            cols.push_back(Trim(cur));
            cur.clear();
        }
        else if (c != '\r')
        {
            cur.push_back(c);
        }
    }
    cols.push_back(Trim(cur));
    return cols;
}

char DetectTabularDelimiter(std::string_view aText)
{
    int tabs = 0, commas = 0, semis = 0, pipes = 0;
    int lines = 0;
    for (char c : aText)
    {
        if (c == '\t') ++tabs;
        else if (c == ',') ++commas;
        else if (c == ';') ++semis;
        else if (c == '|') ++pipes;
        else if (c == '\n')
        {
            if (++lines >= 8) break;
        }
    }
    if (tabs >= commas && tabs >= semis && tabs > 0) return '\t';
    if (commas >= semis && commas > 0) return ',';
    if (semis > 0) return ';';
    if (pipes > 0) return '|';
    return ',';
}

// Liang-Barsky clip returning [t0, t1] portion of segment INSIDE rect; returns false if disjoint.
bool ClipSegmentInsideRect(const Segment2D& aSeg, const Rect2D& aRect, double& aOutT0, double& aOutT1)
{
    const double dx = aSeg.x1 - aSeg.x0;
    const double dy = aSeg.y1 - aSeg.y0;
    double       t0 = 0.0;
    double       t1 = 1.0;

    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {
        aSeg.x0 - aRect.min_x,
        aRect.max_x - aSeg.x0,
        aSeg.y0 - aRect.min_y,
        aRect.max_y - aSeg.y0,
    };

    for (int i = 0; i < 4; ++i)
    {
        if (std::abs(p[i]) < 1e-12)
        {
            if (q[i] < 0.0)
            {
                return false;
            }
        }
        else
        {
            const double r = q[i] / p[i];
            if (p[i] < 0.0)
            {
                if (r > t1) return false;
                if (r > t0) t0 = r;
            }
            else
            {
                if (r < t0) return false;
                if (r < t1) t1 = r;
            }
        }
    }
    if (t1 <= t0 + 1e-9)
    {
        return false;
    }
    aOutT0 = t0;
    aOutT1 = t1;
    return true;
}

double SegmentLength(const Segment2D& aSeg)
{
    return std::hypot(aSeg.x1 - aSeg.x0, aSeg.y1 - aSeg.y0);
}

// ----------------------------------------------------------------------------
// Minimal Native XLSX (OOXML ZIP + XML) Reader using zlib
// ----------------------------------------------------------------------------
#ifdef LIXTEEN_HAS_ZLIB
std::uint16_t ReadLe16(const std::vector<std::uint8_t>& aBuf, std::size_t aOff)
{
    return static_cast<std::uint16_t>(aBuf[aOff] | (static_cast<std::uint16_t>(aBuf[aOff + 1]) << 8));
}

std::uint32_t ReadLe32(const std::vector<std::uint8_t>& aBuf, std::size_t aOff)
{
    return static_cast<std::uint32_t>(aBuf[aOff])
         | (static_cast<std::uint32_t>(aBuf[aOff + 1]) << 8)
         | (static_cast<std::uint32_t>(aBuf[aOff + 2]) << 16)
         | (static_cast<std::uint32_t>(aBuf[aOff + 3]) << 24);
}

bool ExtractZipEntries(const std::vector<std::uint8_t>&     aZip,
                       std::map<std::string, std::string>&  aOutFiles)
{
    // Locate End-Of-Central-Directory (PK\x05\x06)
    if (aZip.size() < 22)
    {
        return false;
    }
    std::size_t eocd = std::string::npos;
    const std::size_t minSearch = aZip.size() > 65557 ? (aZip.size() - 65557) : 0;
    for (std::size_t i = aZip.size() - 22;; --i)
    {
        if (aZip[i] == 0x50 && aZip[i + 1] == 0x4B && aZip[i + 2] == 0x05 && aZip[i + 3] == 0x06)
        {
            eocd = i;
            break;
        }
        if (i == minSearch)
        {
            break;
        }
    }
    if (eocd == std::string::npos)
    {
        return false;
    }

    const std::uint16_t entryCount = ReadLe16(aZip, eocd + 10);
    std::size_t         cdOff      = ReadLe32(aZip, eocd + 16);

    for (std::uint16_t idx = 0; idx < entryCount && cdOff + 46 <= aZip.size(); ++idx)
    {
        if (ReadLe32(aZip, cdOff) != 0x02014B50u)
        {
            break;
        }
        const std::uint16_t method    = ReadLe16(aZip, cdOff + 10);
        const std::uint32_t compSize  = ReadLe32(aZip, cdOff + 20);
        const std::uint32_t uncompSz  = ReadLe32(aZip, cdOff + 24);
        const std::uint16_t nameLen   = ReadLe16(aZip, cdOff + 28);
        const std::uint16_t extraLen  = ReadLe16(aZip, cdOff + 30);
        const std::uint16_t commLen   = ReadLe16(aZip, cdOff + 32);
        const std::uint32_t localOff  = ReadLe32(aZip, cdOff + 42);

        if (cdOff + 46 + nameLen > aZip.size())
        {
            break;
        }
        const std::string name(reinterpret_cast<const char*>(aZip.data() + cdOff + 46), nameLen);
        cdOff += 46 + nameLen + extraLen + commLen;

        // Only inflate relevant OOXML worksheet / sharedStrings XML files
        if (name != "xl/sharedStrings.xml" && name.rfind("xl/worksheets/sheet", 0) != 0)
        {
            continue;
        }
        if (localOff + 30 > aZip.size() || ReadLe32(aZip, localOff) != 0x04034B50u)
        {
            continue;
        }
        const std::uint16_t lNameLen  = ReadLe16(aZip, localOff + 26);
        const std::uint16_t lExtraLen = ReadLe16(aZip, localOff + 28);
        const std::size_t   dataOff   = static_cast<std::size_t>(localOff) + 30 + lNameLen + lExtraLen;
        if (dataOff + compSize > aZip.size() || uncompSz > 32u * 1024u * 1024u)
        {
            continue;
        }

        if (method == 0)
        {
            aOutFiles[name].assign(reinterpret_cast<const char*>(aZip.data() + dataOff), compSize);
        }
        else if (method == 8)
        {
            std::string out(uncompSz, '\0');
            z_stream    zs{};
            zs.next_in   = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(aZip.data() + dataOff));
            zs.avail_in  = static_cast<uInt>(compSize);
            zs.next_out  = reinterpret_cast<Bytef*>(out.data());
            zs.avail_out = static_cast<uInt>(out.size());
            if (inflateInit2(&zs, -MAX_WBITS) == Z_OK)
            {
                const int rc = inflate(&zs, Z_FINISH);
                inflateEnd(&zs);
                if (rc == Z_STREAM_END || rc == Z_OK)
                {
                    out.resize(zs.total_out);
                    aOutFiles[name] = std::move(out);
                }
            }
        }
    }
    return !aOutFiles.empty();
}

std::string UnescapeXmlEntities(std::string_view aRaw)
{
    std::string out;
    out.reserve(aRaw.size());
    for (std::size_t i = 0; i < aRaw.size(); ++i)
    {
        if (aRaw[i] == '&')
        {
            const std::size_t semi = aRaw.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 8)
            {
                const std::string_view ent = aRaw.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi; continue; }
            }
        }
        out.push_back(aRaw[i]);
    }
    return out;
}

std::vector<std::string> ParseXlsxSharedStrings(std::string_view aXml)
{
    std::vector<std::string> sst;
    std::size_t              pos = 0;
    while (true)
    {
        const std::size_t siOpen = aXml.find("<si", pos);
        if (siOpen == std::string_view::npos) break;
        const std::size_t siEnd = aXml.find("</si>", siOpen);
        if (siEnd == std::string_view::npos) break;
        const std::string_view siBody = aXml.substr(siOpen, siEnd - siOpen);

        std::string combined;
        std::size_t tPos = 0;
        while (true)
        {
            const std::size_t tOpen = siBody.find("<t", tPos);
            if (tOpen == std::string_view::npos) break;
            const std::size_t tGt = siBody.find('>', tOpen);
            if (tGt == std::string_view::npos) break;
            if (tGt > 0 && siBody[tGt - 1] == '/')
            {
                tPos = tGt + 1;
                continue;
            }
            const std::size_t tClose = siBody.find("</t>", tGt + 1);
            if (tClose == std::string_view::npos) break;
            combined += UnescapeXmlEntities(siBody.substr(tGt + 1, tClose - (tGt + 1)));
            tPos = tClose + 4;
        }
        sst.push_back(std::move(combined));
        pos = siEnd + 5;
    }
    return sst;
}

int ParseExcelColIndex(std::string_view aCellRef)
{
    int col = 0;
    for (char c : aCellRef)
    {
        if (c >= 'A' && c <= 'Z')
        {
            col = col * 26 + (c - 'A' + 1);
        }
        else if (c >= 'a' && c <= 'z')
        {
            col = col * 26 + (c - 'a' + 1);
        }
        else
        {
            break;
        }
    }
    return col > 0 ? (col - 1) : -1;
}

std::string ExtractXmlAttr(std::string_view aTag, std::string_view aAttr)
{
    const std::string needle = std::string(aAttr) + "=\"";
    const std::size_t p      = aTag.find(needle);
    if (p == std::string_view::npos)
    {
        return {};
    }
    const std::size_t valStart = p + needle.size();
    const std::size_t valEnd   = aTag.find('"', valStart);
    if (valEnd == std::string_view::npos)
    {
        return {};
    }
    return std::string(aTag.substr(valStart, valEnd - valStart));
}

std::string ParseXlsxSheetToTsv(std::string_view aSheetXml, const std::vector<std::string>& aSst)
{
    std::ostringstream oss;
    std::size_t        pos = 0;
    while (true)
    {
        const std::size_t rowOpen = aSheetXml.find("<row", pos);
        if (rowOpen == std::string_view::npos) break;
        const std::size_t rowGt = aSheetXml.find('>', rowOpen);
        if (rowGt == std::string_view::npos) break;
        const std::size_t rowClose = aSheetXml.find("</row>", rowGt + 1);
        if (rowClose == std::string_view::npos) break;

        const std::string_view   rowBody = aSheetXml.substr(rowGt + 1, rowClose - (rowGt + 1));
        std::vector<std::string> cells;
        std::size_t              cPos = 0;
        while (true)
        {
            const std::size_t cOpen = rowBody.find("<c", cPos);
            if (cOpen == std::string_view::npos) break;
            if (cOpen + 2 < rowBody.size() && rowBody[cOpen + 2] != ' ' && rowBody[cOpen + 2] != '>')
            {
                cPos = cOpen + 2;
                continue;
            }
            const std::size_t cGt = rowBody.find('>', cOpen);
            if (cGt == std::string_view::npos) break;
            const std::string_view cTag = rowBody.substr(cOpen, cGt - cOpen + 1);
            const bool             selfClose = (cGt > cOpen && rowBody[cGt - 1] == '/');
            std::size_t            cEnd = cGt + 1;
            std::string_view       cBody;
            if (!selfClose)
            {
                const std::size_t cClose = rowBody.find("</c>", cGt + 1);
                if (cClose == std::string_view::npos) break;
                cBody = rowBody.substr(cGt + 1, cClose - (cGt + 1));
                cEnd  = cClose + 4;
            }

            const std::string refStr = ExtractXmlAttr(cTag, "r");
            const std::string type   = ExtractXmlAttr(cTag, "t");
            int               colIdx = ParseExcelColIndex(refStr);
            if (colIdx < 0)
            {
                colIdx = static_cast<int>(cells.size());
            }
            if (static_cast<std::size_t>(colIdx) >= cells.size())
            {
                cells.resize(static_cast<std::size_t>(colIdx) + 1);
            }

            std::string val;
            if (type == "inlineStr")
            {
                const std::size_t tO = cBody.find("<t");
                const std::size_t tG = (tO != std::string_view::npos) ? cBody.find('>', tO) : std::string_view::npos;
                const std::size_t tC = (tG != std::string_view::npos) ? cBody.find("</t>", tG + 1) : std::string_view::npos;
                if (tG != std::string_view::npos && tC != std::string_view::npos)
                {
                    val = UnescapeXmlEntities(cBody.substr(tG + 1, tC - (tG + 1)));
                }
            }
            else
            {
                const std::size_t vO = cBody.find("<v>");
                const std::size_t vC = (vO != std::string_view::npos) ? cBody.find("</v>", vO + 3) : std::string_view::npos;
                if (vO != std::string_view::npos && vC != std::string_view::npos)
                {
                    const std::string rawV = UnescapeXmlEntities(cBody.substr(vO + 3, vC - (vO + 3)));
                    if (type == "s")
                    {
                        try
                        {
                            const std::size_t sIdx = static_cast<std::size_t>(std::stoul(rawV));
                            if (sIdx < aSst.size())
                            {
                                val = aSst[sIdx];
                            }
                        }
                        catch (...)
                        {
                        }
                    }
                    else
                    {
                        val = rawV;
                    }
                }
            }

            for (char& ch : val)
            {
                if (ch == '\t' || ch == '\r' || ch == '\n') ch = ' ';
            }
            cells[static_cast<std::size_t>(colIdx)] = Trim(val);
            cPos = cEnd;
        }

        bool anyNonEmpty = false;
        for (const auto& cell : cells)
        {
            if (!cell.empty()) { anyNonEmpty = true; break; }
        }
        if (anyNonEmpty)
        {
            for (std::size_t i = 0; i < cells.size(); ++i)
            {
                if (i > 0) oss << '\t';
                oss << cells[i];
            }
            oss << '\n';
        }
        pos = rowClose + 6;
    }
    return oss.str();
}
#endif

}  // namespace

// ============================================================================
// 1. One-Pad Multi-Side Smart Pad Array Engine
// ============================================================================

std::string JedecBgaRowLabel(int aRowIndex)
{
    // Standard JEDEC BGA alphabet skips I, O, Q, S, X, Z (20 letters)
    static constexpr std::string_view kAlphabet = "ABCDEFGHJKLMNPRTUVWY";
    constexpr int                       kBase     = static_cast<int>(kAlphabet.size());

    if (aRowIndex < 0)
    {
        return "A";
    }
    if (aRowIndex < kBase)
    {
        return std::string(1, kAlphabet[static_cast<std::size_t>(aRowIndex)]);
    }
    const int hi = (aRowIndex / kBase) - 1;
    const int lo = aRowIndex % kBase;
    return JedecBgaRowLabel(hi) + std::string(1, kAlphabet[static_cast<std::size_t>(lo)]);
}

EpStencilPlan GenerateEpStencilAndVias(double aEpWidthMm,
                                       double aEpHeightMm,
                                       double aTargetCoverage,
                                       bool   aIncludeVias,
                                       double aViaPitchMm,
                                       double aViaDrillMm,
                                       double aViaPadMm)
{
    EpStencilPlan plan;
    if (aEpWidthMm <= 0.4 || aEpHeightMm <= 0.4)
    {
        return plan;
    }

    const double cov = std::clamp(aTargetCoverage, 0.40, 0.80);
    // Choose grid density so individual paste panes stay <= ~1.5mm square
    const int cols = std::clamp(static_cast<int>(std::ceil(aEpWidthMm / 1.45)), 2, 6);
    const int rows = std::clamp(static_cast<int>(std::ceil(aEpHeightMm / 1.45)), 2, 6);
    plan.grid_cols = cols;
    plan.grid_rows = rows;

    const double edgeMargin = std::min(0.18, std::min(aEpWidthMm, aEpHeightMm) * 0.08);
    const double usableW    = std::max(0.2, aEpWidthMm - 2.0 * edgeMargin);
    const double usableH    = std::max(0.2, aEpHeightMm - 2.0 * edgeMargin);

    // Solve pane dimensions so total aperture area / EP area == cov
    const double linearFill = std::sqrt(cov * (aEpWidthMm * aEpHeightMm) / (usableW * usableH));
    const double clampedFill = std::clamp(linearFill, 0.45, 0.90);

    const double cellW = usableW / static_cast<double>(cols);
    const double cellH = usableH / static_cast<double>(rows);
    const double paneW = Round3(cellW * clampedFill);
    const double paneH = Round3(cellH * clampedFill);

    const double startX = -usableW * 0.5 + cellW * 0.5;
    const double startY = -usableH * 0.5 + cellH * 0.5;

    double totalPasteArea = 0.0;
    for (int r = 0; r < rows; ++r)
    {
        for (int c = 0; c < cols; ++c)
        {
            EpStencilAperture ap;
            ap.x_mm = Round3(startX + c * cellW);
            ap.y_mm = Round3(startY + r * cellH);
            ap.w_mm = paneW;
            ap.h_mm = paneH;
            totalPasteArea += paneW * paneH;
            plan.paste_apertures.push_back(ap);
        }
    }
    plan.actual_coverage = Round3(totalPasteArea / (aEpWidthMm * aEpHeightMm));

    if (aIncludeVias && aViaPitchMm > 0.3 && aEpWidthMm >= 1.4 && aEpHeightMm >= 1.4)
    {
        const double safeW = aEpWidthMm - aViaPadMm - 0.30;
        const double safeH = aEpHeightMm - aViaPadMm - 0.30;
        const int    vxCnt = std::max(1, static_cast<int>(std::floor(safeW / aViaPitchMm)) + 1);
        const int    vyCnt = std::max(1, static_cast<int>(std::floor(safeH / aViaPitchMm)) + 1);
        const double vx0   = -0.5 * static_cast<double>(vxCnt - 1) * aViaPitchMm;
        const double vy0   = -0.5 * static_cast<double>(vyCnt - 1) * aViaPitchMm;
        for (int iy = 0; iy < vyCnt; ++iy)
        {
            for (int ix = 0; ix < vxCnt; ++ix)
            {
                EpThermalVia v;
                v.x_mm     = Round3(vx0 + ix * aViaPitchMm);
                v.y_mm     = Round3(vy0 + iy * aViaPitchMm);
                v.drill_mm = aViaDrillMm;
                v.pad_mm   = aViaPadMm;
                plan.thermal_vias.push_back(v);
            }
        }
    }
    return plan;
}

PadArrayResult GenerateMultiSidePadArray(const PadArraySpec& aSpec)
{
    PadArrayResult res;
    if (aSpec.count_primary < 1 || aSpec.master_w_mm <= 0.0 || aSpec.master_h_mm <= 0.0)
    {
        res.error = "焊盘数量或母焊盘尺寸无效";
        return res;
    }

    const int    n1     = std::clamp(aSpec.count_primary, 1, 256);
    const int    n2     = std::clamp(aSpec.count_secondary, 1, 256);
    const double px     = std::max(0.15, aSpec.pitch_x_mm);
    const double py     = std::max(0.15, aSpec.pitch_y_mm);
    const double spanX  = std::max(0.50, aSpec.span_x_mm);
    const double spanY  = std::max(0.50, aSpec.span_y_mm);
    const int    step   = (aSpec.number_step == 0) ? 1 : aSpec.number_step;

    auto pushPad = [&](const std::string& num, double x, double y, double w, double h,
                       double ang, bool isRound, bool isEp, bool isMaster)
    {
        GeneratedArrayPad p;
        p.number    = num;
        p.x_mm      = Round3(x);
        p.y_mm      = Round3(y);
        p.w_mm      = Round3(w);
        p.h_mm      = Round3(h);
        p.drill_mm  = isEp ? 0.0 : Round3(aSpec.master_drill_mm);
        p.angle_deg = ang;
        p.is_round  = isRound;
        p.is_ep     = isEp;
        p.is_master = isMaster;
        res.pads.push_back(std::move(p));
    };

    switch (aSpec.mode)
    {
    case PadArrayMode::SingleRow:
    {
        const double pitch = aSpec.single_horizontal ? px : py;
        const double start = aSpec.auto_center_origin ? (-0.5 * static_cast<double>(n1 - 1) * pitch) : 0.0;
        for (int i = 0; i < n1; ++i)
        {
            const double coord = start + i * pitch;
            const double x     = aSpec.single_horizontal ? coord : 0.0;
            const double y     = aSpec.single_horizontal ? 0.0 : coord;
            pushPad(std::to_string(aSpec.start_number + i * step),
                    x, y, aSpec.master_w_mm, aSpec.master_h_mm, 0.0, false, false, i == 0);
        }
        const double padAlongPitch = aSpec.single_horizontal ? aSpec.master_w_mm : aSpec.master_h_mm;
        res.estimated_bridge_mm    = ComputeSolderMaskBridgeMm(pitch, padAlongPitch, 0.05);
        break;
    }

    case PadArrayMode::DualRow:
    {
        const double halfX = spanX * 0.5;
        const double y0    = -0.5 * static_cast<double>(n1 - 1) * py;
        // Left column top -> bottom
        for (int i = 0; i < n1; ++i)
        {
            const int pinNo = (aSpec.dual_numbering == DualRowNumbering::OddEvenConnector)
                                  ? (aSpec.start_number + i * 2)
                                  : (aSpec.start_number + i);
            pushPad(std::to_string(pinNo), -halfX, y0 + i * py,
                    aSpec.master_w_mm, aSpec.master_h_mm, 0.0, false, false, i == 0);
        }
        // Right column
        for (int i = 0; i < n1; ++i)
        {
            const bool isOddEven = (aSpec.dual_numbering == DualRowNumbering::OddEvenConnector);
            const double y       = isOddEven ? (y0 + i * py) : (y0 + static_cast<double>(n1 - 1 - i) * py);
            const int    pinNo   = isOddEven ? (aSpec.start_number + i * 2 + 1)
                                             : (aSpec.start_number + n1 + i);
            pushPad(std::to_string(pinNo), halfX, y,
                    aSpec.master_w_mm, aSpec.master_h_mm, 0.0, false, false, false);
        }
        res.estimated_bridge_mm = ComputeSolderMaskBridgeMm(py, aSpec.master_h_mm, 0.05);
        break;
    }

    case PadArrayMode::QuadSide:
    {
        const double halfX = spanX * 0.5;
        const double halfY = spanY * 0.5;
        const double y0    = -0.5 * static_cast<double>(n1 - 1) * py;
        const double x0    = -0.5 * static_cast<double>(n2 - 1) * px;
        int          pinId = aSpec.start_number;

        // Left side (top -> bottom)
        for (int i = 0; i < n1; ++i)
        {
            pushPad(std::to_string(pinId++), -halfX, y0 + i * py,
                    aSpec.master_w_mm, aSpec.master_h_mm, 0.0, false, false, i == 0);
        }
        // Bottom side (left -> right)
        const double tbW   = aSpec.auto_rotate_quad ? aSpec.master_h_mm : aSpec.master_w_mm;
        const double tbH   = aSpec.auto_rotate_quad ? aSpec.master_w_mm : aSpec.master_h_mm;
        const double tbAng = aSpec.auto_rotate_quad ? 90.0 : 0.0;
        for (int i = 0; i < n2; ++i)
        {
            pushPad(std::to_string(pinId++), x0 + i * px, halfY,
                    tbW, tbH, tbAng, false, false, false);
        }
        // Right side (bottom -> top)
        for (int i = 0; i < n1; ++i)
        {
            pushPad(std::to_string(pinId++), halfX, -y0 - i * py,
                    aSpec.master_w_mm, aSpec.master_h_mm, 0.0, false, false, false);
        }
        // Top side (right -> left)
        for (int i = 0; i < n2; ++i)
        {
            pushPad(std::to_string(pinId++), -x0 - i * px, -halfY,
                    tbW, tbH, tbAng, false, false, false);
        }

        if (aSpec.add_center_ep)
        {
            const double epW = (aSpec.ep_width_mm > 0.2)
                                   ? aSpec.ep_width_mm
                                   : std::max(0.8, spanX - aSpec.master_w_mm - 0.75);
            const double epH = (aSpec.ep_height_mm > 0.2)
                                   ? aSpec.ep_height_mm
                                   : std::max(0.8, spanY - tbH - 0.75);
            const std::string epNum = aSpec.ep_pin_number.empty() ? std::to_string(pinId) : aSpec.ep_pin_number;
            pushPad(epNum, 0.0, 0.0, epW, epH, 0.0, false, true, false);
            if (aSpec.ep_segmented_paste)
            {
                res.ep_plan = GenerateEpStencilAndVias(epW, epH, aSpec.ep_paste_coverage, true);
            }
        }
        res.estimated_bridge_mm = ComputeSolderMaskBridgeMm(std::min(px, py), std::min(aSpec.master_w_mm, aSpec.master_h_mm), 0.05);
        break;
    }

    case PadArrayMode::BgaGrid:
    {
        const double x0   = -0.5 * static_cast<double>(n2 - 1) * px;
        const double y0   = -0.5 * static_cast<double>(n1 - 1) * py;
        const double diam = std::min(aSpec.master_w_mm, aSpec.master_h_mm);
        bool         markedMaster = false;
        for (int r = 0; r < n1; ++r)
        {
            const std::string rowLetter = JedecBgaRowLabel(r);
            for (int c = 0; c < n2; ++c)
            {
                const std::string ballId = rowLetter + std::to_string(c + 1);
                if (aSpec.depopulated_balls.count(ballId) > 0)
                {
                    continue;
                }
                pushPad(ballId, x0 + c * px, y0 + r * py, diam, diam, 0.0, true, false, !markedMaster);
                markedMaster = true;
            }
        }
        res.estimated_bridge_mm = ComputeSolderMaskBridgeMm(std::min(px, py), diam, 0.05);
        break;
    }

    case PadArrayMode::Circular:
    {
        const double radius = std::max(0.4, aSpec.circular_radius_mm);
        for (int i = 0; i < n1; ++i)
        {
            const double deg = aSpec.start_angle_deg + (360.0 * static_cast<double>(i)) / static_cast<double>(n1);
            const double rad = deg * kPi / 180.0;
            pushPad(std::to_string(aSpec.start_number + i * step),
                    radius * std::cos(rad), radius * std::sin(rad),
                    aSpec.master_w_mm, aSpec.master_h_mm, deg, false, false, i == 0);
        }
        const double chord      = 2.0 * radius * std::sin(kPi / static_cast<double>(std::max(2, n1)));
        res.estimated_bridge_mm = ComputeSolderMaskBridgeMm(chord, std::min(aSpec.master_w_mm, aSpec.master_h_mm), 0.05);
        break;
    }
    }

    if (res.pads.empty())
    {
        res.error = "未能生成有效焊盘（请检查是否全部空球剔除）";
        return res;
    }

    res.min_x_mm = std::numeric_limits<double>::max();
    res.max_x_mm = std::numeric_limits<double>::lowest();
    res.min_y_mm = std::numeric_limits<double>::max();
    res.max_y_mm = std::numeric_limits<double>::lowest();
    for (const auto& p : res.pads)
    {
        res.min_x_mm = std::min(res.min_x_mm, p.x_mm - p.w_mm * 0.5);
        res.max_x_mm = std::max(res.max_x_mm, p.x_mm + p.w_mm * 0.5);
        res.min_y_mm = std::min(res.min_y_mm, p.y_mm - p.h_mm * 0.5);
        res.max_y_mm = std::max(res.max_y_mm, p.y_mm + p.h_mm * 0.5);
    }
    res.ok = true;
    return res;
}

// ============================================================================
// 2. Reusable Named Padstack Presets & Solder Mask Bridge Calculator
// ============================================================================

std::vector<PadstackPreset> BuiltinPadstackPresets()
{
    return {
        {"SMD_0201_HD", "0201 高密贴片 (0.32×0.36)", "SMD", 0.32, 0.36, 0.0, 0.0, false, false, 0.25, 0.04, 1.0, 0.56},
        {"SMD_0402_N", "0402 标准贴片 (0.55×0.60)", "SMD", 0.55, 0.60, 0.0, 0.0, false, false, 0.25, 0.05, 1.0, 0.95},
        {"SMD_0402_HD", "0402 高密贴片 (0.48×0.52)", "SMD", 0.48, 0.52, 0.0, 0.0, false, false, 0.25, 0.04, 1.0, 0.88},
        {"SMD_0603_N", "0603 标准贴片 (0.85×0.95)", "SMD", 0.85, 0.95, 0.0, 0.0, false, false, 0.25, 0.05, 1.0, 1.60},
        {"SMD_QFN_P05_N", "QFN 0.5mm 标准 (0.28×0.85)", "QFN", 0.28, 0.85, 0.0, 0.0, false, false, 0.25, 0.05, 1.0, 0.50},
        {"SMD_QFN_P05_HD", "QFN 0.5mm 高密 (0.24×0.72)", "QFN", 0.24, 0.72, 0.0, 0.0, false, false, 0.25, 0.05, 1.0, 0.50},
        {"SMD_QFN_P04_HD", "QFN 0.4mm 高密 (0.21×0.70)", "QFN", 0.21, 0.70, 0.0, 0.0, false, false, 0.25, 0.04, 1.0, 0.40},
        {"SMD_SOP_P127", "SOP 1.27mm 标准 (0.62×1.55)", "SMD", 0.62, 1.55, 0.0, 0.0, false, false, 0.25, 0.05, 1.0, 1.27},
        {"SMD_BGA_080_NSMD", "BGA 0.8mm NSMD (Ø0.40)", "BGA", 0.40, 0.40, 0.0, 0.0, true, false, 0.0, 0.05, 1.0, 0.80},
        {"SMD_BGA_065_NSMD", "BGA 0.65mm NSMD (Ø0.32)", "BGA", 0.32, 0.32, 0.0, 0.0, true, false, 0.0, 0.05, 1.0, 0.65},
        {"SMD_BGA_050_NSMD", "BGA 0.50mm NSMD (Ø0.26)", "BGA", 0.26, 0.26, 0.0, 0.0, true, false, 0.0, 0.04, 1.0, 0.50},
        {"PTH_254_100_170", "排针 2.54mm 通孔 (Ø1.0/1.7)", "PTH", 1.70, 1.70, 1.00, 1.00, true, true, 0.0, 0.05, 0.0, 2.54},
        {"SLOT_USB_SHIELD", "USB 屏蔽脚金属槽孔 (0.8×1.8)", "Slot", 1.40, 2.40, 0.80, 1.80, false, true, 0.50, 0.05, 0.0, 3.00},
        {"THERMAL_VIA_025_050", "EP 散热过孔 (Ø0.25/0.50)", "ThermalVia", 0.50, 0.50, 0.25, 0.25, true, true, 0.0, 0.0, 0.0, 1.00},
    };
}

double ComputeSolderMaskBridgeMm(double aPitchMm, double aPadWidthMm, double aMaskMarginPerSideMm)
{
    return Round3(aPitchMm - aPadWidthMm - 2.0 * aMaskMarginPerSideMm);
}

// ============================================================================
// 3. Footprint Standardization: Silkscreen Clip, Courtyard/Fab, Density & LRC
// ============================================================================

std::vector<Segment2D> ClipSilkSegmentsAgainstPads(
    const std::vector<Segment2D>&       aSilkSegments,
    const std::vector<PadGeometryInfo>& aPads,
    double                              aClearanceMm,
    double                              aMinRemainLenMm)
{
    std::vector<Rect2D> keepouts;
    keepouts.reserve(aPads.size());
    for (const auto& p : aPads)
    {
        const double padInflate = std::max(0.0, aClearanceMm) + std::max(0.0, p.mask_exp_mm);
        keepouts.push_back({
            p.x_mm - p.w_mm * 0.5 - padInflate,
            p.y_mm - p.h_mm * 0.5 - padInflate,
            p.x_mm + p.w_mm * 0.5 + padInflate,
            p.y_mm + p.h_mm * 0.5 + padInflate,
        });
    }

    std::vector<Segment2D> result;
    for (const auto& seg : aSilkSegments)
    {
        if (SegmentLength(seg) < aMinRemainLenMm)
        {
            continue;
        }
        // Maintain surviving parameter intervals in [0, 1]
        std::vector<std::pair<double, double>> alive = {{0.0, 1.0}};
        for (const auto& box : keepouts)
        {
            double cut0 = 0.0, cut1 = 0.0;
            if (!ClipSegmentInsideRect(seg, box, cut0, cut1))
            {
                continue;
            }
            std::vector<std::pair<double, double>> nextAlive;
            for (const auto& [a, b] : alive)
            {
                if (cut1 <= a || cut0 >= b)
                {
                    nextAlive.emplace_back(a, b);
                }
                else
                {
                    if (cut0 > a + 1e-6) nextAlive.emplace_back(a, cut0);
                    if (cut1 < b - 1e-6) nextAlive.emplace_back(cut1, b);
                }
            }
            alive = std::move(nextAlive);
            if (alive.empty())
            {
                break;
            }
        }

        const double dx = seg.x1 - seg.x0;
        const double dy = seg.y1 - seg.y0;
        for (const auto& [a, b] : alive)
        {
            Segment2D out{
                Round3(seg.x0 + dx * a),
                Round3(seg.y0 + dy * a),
                Round3(seg.x0 + dx * b),
                Round3(seg.y0 + dy * b),
            };
            if (SegmentLength(out) >= aMinRemainLenMm)
            {
                result.push_back(out);
            }
        }
    }
    return result;
}

void ComputeRecommendedOriginShift(const std::vector<PadGeometryInfo>& aPads,
                                   OriginPolicy                        aPolicy,
                                   double&                             aOutShiftXMm,
                                   double&                             aOutShiftYMm)
{
    aOutShiftXMm = 0.0;
    aOutShiftYMm = 0.0;
    if (aPads.empty())
    {
        return;
    }

    int    thtCount = 0;
    double minX = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double minY = std::numeric_limits<double>::max();
    double maxY = std::numeric_limits<double>::lowest();

    const PadGeometryInfo* pin1 = &aPads.front();
    for (const auto& p : aPads)
    {
        if (p.is_tht) ++thtCount;
        minX = std::min(minX, p.x_mm - p.w_mm * 0.5);
        maxX = std::max(maxX, p.x_mm + p.w_mm * 0.5);
        minY = std::min(minY, p.y_mm - p.h_mm * 0.5);
        maxY = std::max(maxY, p.y_mm + p.h_mm * 0.5);
        if (p.number == "1" || ToUpper(p.number) == "A1")
        {
            pin1 = &p;
        }
    }

    const bool usePin1 = (aPolicy == OriginPolicy::AlwaysPin1)
                      || (aPolicy == OriginPolicy::SmdCenterThtPin1 && thtCount * 2 > static_cast<int>(aPads.size()));

    if (usePin1 && pin1)
    {
        aOutShiftXMm = Round3(-pin1->x_mm);
        aOutShiftYMm = Round3(-pin1->y_mm);
    }
    else
    {
        aOutShiftXMm = Round3(-0.5 * (minX + maxX));
        aOutShiftYMm = Round3(-0.5 * (minY + maxY));
    }
}

FootprintMetricsSummary ComputeFootprintMetrics(const std::vector<PadGeometryInfo>& aPads,
                                                const FootprintStandardizeConfig&   aCfg)
{
    FootprintMetricsSummary m;
    m.pad_count = static_cast<int>(aPads.size());
    if (aPads.empty())
    {
        return m;
    }

    double minX = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double minY = std::numeric_limits<double>::max();
    double maxY = std::numeric_limits<double>::lowest();
    int    thtCount = 0;

    const PadGeometryInfo* pin1 = &aPads.front();
    for (const auto& p : aPads)
    {
        if (p.is_tht) ++thtCount;
        minX = std::min(minX, p.x_mm - p.w_mm * 0.5);
        maxX = std::max(maxX, p.x_mm + p.w_mm * 0.5);
        minY = std::min(minY, p.y_mm - p.h_mm * 0.5);
        maxY = std::max(maxY, p.y_mm + p.h_mm * 0.5);
        if (p.number == "1" || ToUpper(p.number) == "A1")
        {
            pin1 = &p;
        }
    }

    m.is_tht_dominant = (thtCount * 2 > static_cast<int>(aPads.size()));
    m.pad_bounds      = {Round3(minX), Round3(minY), Round3(maxX), Round3(maxY)};
    m.outer_span_x_mm = Round3(maxX - minX);
    m.outer_span_y_mm = Round3(maxY - minY);
    m.centroid_x_mm   = Round3(0.5 * (minX + maxX));
    m.centroid_y_mm   = Round3(0.5 * (minY + maxY));
    m.pin1_x_mm       = Round3(pin1->x_mm);
    m.pin1_y_mm       = Round3(pin1->y_mm);

    // Pairwise minimum pitch, copper gap, and solder mask bridge
    double minPitch  = std::numeric_limits<double>::max();
    double minGap    = std::numeric_limits<double>::max();
    double minBridge = std::numeric_limits<double>::max();

    for (std::size_t i = 0; i < aPads.size(); ++i)
    {
        for (std::size_t j = i + 1; j < aPads.size(); ++j)
        {
            const auto& a = aPads[i];
            const auto& b = aPads[j];
            if (a.is_ep || b.is_ep)
            {
                continue;
            }
            const double dx = std::abs(a.x_mm - b.x_mm);
            const double dy = std::abs(a.y_mm - b.y_mm);
            const double d  = std::hypot(dx, dy);
            if (d > 1e-4)
            {
                minPitch = std::min(minPitch, d);
            }
            const double gapX = dx - 0.5 * (a.w_mm + b.w_mm);
            const double gapY = dy - 0.5 * (a.h_mm + b.h_mm);
            const double edgeGap = (gapX > 0.0 && gapY > 0.0) ? std::hypot(gapX, gapY) : std::max(gapX, gapY);
            minGap = std::min(minGap, edgeGap);

            const double maskGap = edgeGap - (std::max(0.0, a.mask_exp_mm) + std::max(0.0, b.mask_exp_mm));
            minBridge            = std::min(minBridge, maskGap);
        }
    }

    if (minPitch < 1e8) m.min_pitch_mm = Round3(minPitch);
    if (minGap < 1e8) m.min_pad_gap_mm = Round3(minGap);
    if (minBridge < 1e8) m.min_mask_bridge_mm = Round3(minBridge);

    // Estimate inner gap G between opposite rows across centroid
    double maxLeftInner = -1e9, minRightInner = 1e9;
    double maxTopInner  = -1e9, minBotInner   = 1e9;
    for (const auto& p : aPads)
    {
        if (p.is_ep) continue;
        if (p.x_mm < m.centroid_x_mm - 0.1) maxLeftInner = std::max(maxLeftInner, p.x_mm + p.w_mm * 0.5);
        if (p.x_mm > m.centroid_x_mm + 0.1) minRightInner = std::min(minRightInner, p.x_mm - p.w_mm * 0.5);
        if (p.y_mm < m.centroid_y_mm - 0.1) maxTopInner = std::max(maxTopInner, p.y_mm + p.h_mm * 0.5);
        if (p.y_mm > m.centroid_y_mm + 0.1) minBotInner = std::min(minBotInner, p.y_mm - p.h_mm * 0.5);
    }
    if (minRightInner > maxLeftInner && maxLeftInner > -1e8 && minRightInner < 1e8)
    {
        m.inner_gap_x_mm = Round3(minRightInner - maxLeftInner);
    }
    if (minBotInner > maxTopInner && maxTopInner > -1e8 && minBotInner < 1e8)
    {
        m.inner_gap_y_mm = Round3(minBotInner - maxTopInner);
    }

    double crtMargin = aCfg.courtyard_margin_n_mm;
    if (aCfg.density == FootprintDensityLevel::HighDensity) crtMargin = aCfg.courtyard_margin_hd_mm;
    else if (aCfg.density == FootprintDensityLevel::HandSolder) crtMargin = aCfg.courtyard_margin_m_mm;

    m.recommended_courtyard = {
        Round3(minX - crtMargin),
        Round3(minY - crtMargin),
        Round3(maxX + crtMargin),
        Round3(maxY + crtMargin),
    };
    const double fabInset = std::min(0.25, std::min(m.outer_span_x_mm, m.outer_span_y_mm) * 0.10);
    m.recommended_fab     = {
        Round3(minX + fabInset),
        Round3(minY + fabInset),
        Round3(maxX - fabInset),
        Round3(maxY - fabInset),
    };
    return m;
}

void GetDensityScalingFactors(FootprintDensityLevel aFrom,
                              FootprintDensityLevel aTo,
                              double&               aOutWidthFactor,
                              double&               aOutLengthFactor,
                              double&               aOutCourtyardMarginMm)
{
    auto factors = [](FootprintDensityLevel lv) -> std::pair<double, double>
    {
        switch (lv)
        {
        case FootprintDensityLevel::HighDensity: return {0.88, 0.82};
        case FootprintDensityLevel::HandSolder:  return {1.08, 1.18};
        case FootprintDensityLevel::Nominal:
        default:                                 return {1.00, 1.00};
        }
    };
    const auto [fw, fl] = factors(aFrom);
    const auto [tw, tl] = factors(aTo);
    aOutWidthFactor  = Round3(tw / fw);
    aOutLengthFactor = Round3(tl / fl);
    aOutCourtyardMarginMm = (aTo == FootprintDensityLevel::HighDensity)
                                ? 0.15
                                : (aTo == FootprintDensityLevel::HandSolder ? 0.40 : 0.25);
}

std::vector<StudioRuleFinding> RunFootprintStudioLrc(
    const std::vector<PadGeometryInfo>& aPads,
    const std::vector<Segment2D>&       aSilkSegments,
    bool                                aHasCourtyard,
    bool                                aHasFabOutline,
    bool                                aHasPin1Marker,
    bool                                aHasEpSegmentedPaste,
    double                              aMaxSilkLineWidthMm,
    const FootprintStandardizeConfig&   aCfg)
{
    using Sev = StudioRuleFinding::Severity;
    std::vector<StudioRuleFinding> out;

    if (aPads.empty())
    {
        out.push_back({Sev::Error, "FP_NO_PADS", "封装不含任何焊盘", "请先放置焊盘或使用一焊盘智能阵列生成"});
        return out;
    }

    const FootprintMetricsSummary m = ComputeFootprintMetrics(aPads, aCfg);

    // 1. Pad copper overlap / short check
    if (aPads.size() >= 2 && m.min_pad_gap_mm < 0.0)
    {
        out.push_back({Sev::Error, "FP_PAD_OVERLAP", "检测到焊盘铜皮重叠短路",
                       "最小焊盘净距为 " + std::to_string(m.min_pad_gap_mm) + " mm"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_PAD_OVERLAP", "焊盘无铜皮重叠短路", "铜皮净距安全"});
    }

    // 2. Solder mask bridge check (>= 0.08mm)
    if (aPads.size() >= 2 && m.min_mask_bridge_mm < aCfg.min_solder_mask_bridge_mm)
    {
        out.push_back({Sev::Error, "FP_MASK_BRIDGE", "相邻焊盘阻焊桥不足，存在连锡风险",
                       "当前阻焊桥 " + std::to_string(m.min_mask_bridge_mm) + " mm < 阈值 "
                           + std::to_string(aCfg.min_solder_mask_bridge_mm) + " mm"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_MASK_BRIDGE", "阻焊桥宽满足制造工艺要求",
                       "当前最小阻焊桥 " + std::to_string(m.min_mask_bridge_mm) + " mm"});
    }

    // 3. Pin 1 presence check
    bool hasPin1 = false;
    bool hasEp   = false;
    for (const auto& p : aPads)
    {
        if (p.number == "1" || ToUpper(p.number) == "A1") hasPin1 = true;
        if (p.is_ep) hasEp = true;
    }
    if (!hasPin1)
    {
        out.push_back({Sev::Error, "FP_NO_PIN1", "缺少 1 脚 / A1 起始引脚编号", "请使用扫线重编号核对引脚号"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_NO_PIN1", "起始引脚编号 (1 / A1) 完整", ""});
    }

    // 4. Silkscreen-on-pad overlap check
    bool silkHitsPad = false;
    for (const auto& seg : aSilkSegments)
    {
        for (const auto& p : aPads)
        {
            const double inf = std::max(0.0, aCfg.silk_pad_clearance_mm);
            const Rect2D r{p.x_mm - p.w_mm * 0.5 - inf, p.y_mm - p.h_mm * 0.5 - inf,
                           p.x_mm + p.w_mm * 0.5 + inf, p.y_mm + p.h_mm * 0.5 + inf};
            double t0 = 0.0, t1 = 0.0;
            if (ClipSegmentInsideRect(seg, r, t0, t1))
            {
                silkHitsPad = true;
                break;
            }
        }
        if (silkHitsPad) break;
    }
    if (silkHitsPad)
    {
        out.push_back({Sev::Error, "FP_SILK_ON_PAD", "丝印压焊盘或避让净距不足 (< 0.15 mm)",
                       "按 S 键可一键丝印避让裁切"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_SILK_ON_PAD", "丝印无压焊盘", "避让净距 >= 0.15 mm"});
    }

    // 5. Silkscreen line width standardization
    if (!aSilkSegments.empty() && aMaxSilkLineWidthMm > 0.16)
    {
        out.push_back({Sev::Warning, "FP_SILK_THICK", "丝印线宽偏粗 (> 0.15 mm)",
                       "建议一键统一为 0.10 mm 细丝印以适应高密板"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_SILK_THICK", "丝印线宽规范", ""});
    }

    // 6. Courtyard presence
    if (!aHasCourtyard)
    {
        out.push_back({Sev::Warning, "FP_NO_COURTYARD", "缺少 F.CrtYd 占位框", "按 C 键一键按标准余量生成"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_NO_COURTYARD", "Courtyard 占位框完整", ""});
    }

    // 7. Fab outline presence
    if (!aHasFabOutline)
    {
        out.push_back({Sev::Warning, "FP_NO_FAB", "缺少 F.Fab 装配外框", "按 C 键同步生成带 1 脚斜角装配框"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_NO_FAB", "Fab 装配外框完整", ""});
    }

    // 8. Pin 1 / polarity marker check
    if (aPads.size() >= 3 && !aHasPin1Marker)
    {
        out.push_back({Sev::Warning, "FP_NO_POLARITY", "缺少 1 脚圆点或极性标识", "按 S 键自动补齐 1 脚标识"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_NO_POLARITY", "1 脚 / 极性标识清晰", ""});
    }

    // 9. Origin alignment check
    double shiftX = 0.0, shiftY = 0.0;
    ComputeRecommendedOriginShift(aPads, aCfg.origin_policy, shiftX, shiftY);
    if (std::hypot(shiftX, shiftY) > 0.15)
    {
        out.push_back({Sev::Warning, "FP_ORIGIN_OFFSET", "封装原点偏离推荐基准 (> 0.15 mm)",
                       "按 Shift+O 一键归位（SMD 质心 / THT 1 脚）以防贴片偏移"});
    }
    else
    {
        out.push_back({Sev::Ok, "FP_ORIGIN_OFFSET", "封装原点基准准确", ""});
    }

    // 10. Thermal EP stencil segmentation check
    if (hasEp && !aHasEpSegmentedPaste)
    {
        out.push_back({Sev::Warning, "FP_EP_FULL_PASTE", "中心散热焊盘未做钢网分窗（易浮高连锡）",
                       "按 Shift+V 一键生成 62% 矩阵开窗 + 散热过孔"});
    }
    else if (hasEp)
    {
        out.push_back({Sev::Ok, "FP_EP_FULL_PASTE", "中心散热焊盘钢网分窗达标", ""});
    }

    return out;
}

// ============================================================================
// 4. Symbol Batch Pin Generator & External Excel (.xlsx/.csv) Diff Updater
// ============================================================================

std::vector<SymbolPinRecord> GenerateBatchSymbolPins(const BatchPinPlaceSpec& aSpec)
{
    std::vector<SymbolPinRecord> out;
    const int                    sIdx = aSpec.range_start;
    const int                    eIdx = aSpec.range_end;
    const int                    dir  = (eIdx >= sIdx) ? 1 : -1;
    const int                    numStep = (aSpec.number_step == 0) ? 1 : aSpec.number_step;
    const double                 grid = std::max(1.27, aSpec.grid_step_mm);
    const std::string            elec = NormalizeElectricalType(aSpec.electrical_type);
    const std::string            side = NormalizePinSide(aSpec.side);

    std::size_t seqIdx = 0;
    for (int i = sIdx;; i += dir)
    {
        std::vector<std::string> names;
        if (aSpec.diff_pair_mode)
        {
            names.push_back(aSpec.name_prefix + std::to_string(i) + "_P");
            names.push_back(aSpec.name_prefix + std::to_string(i) + "_N");
        }
        else
        {
            names.push_back(aSpec.name_prefix + std::to_string(i));
        }

        for (const auto& nm : names)
        {
            SymbolPinRecord rec;
            if (seqIdx < aSpec.explicit_numbers.size() && !Trim(aSpec.explicit_numbers[seqIdx]).empty())
            {
                rec.number = ToUpper(Trim(aSpec.explicit_numbers[seqIdx]));
            }
            else
            {
                rec.number = std::to_string(aSpec.start_number + static_cast<int>(seqIdx) * numStep);
            }
            rec.name            = nm;
            rec.electrical_type = elec;
            rec.side            = side;
            rec.group           = aSpec.diff_pair_mode ? "Diff" : "Bus";
            rec.unit            = std::max(1, aSpec.unit);
            rec.length_mm       = aSpec.pin_length_mm > 0.5 ? aSpec.pin_length_mm : 2.54;
            rec.active_low      = LooksLikeActiveLowName(nm);
            rec.x_mm            = 0.0;
            rec.y_mm            = Round3(static_cast<double>(seqIdx) * grid);
            out.push_back(std::move(rec));
            ++seqIdx;
        }
        if (i == eIdx || out.size() >= 1024)
        {
            break;
        }
    }
    return out;
}

bool ReadTabularFileToText(const std::filesystem::path& aPath,
                           std::string&                 aOutText,
                           std::string*                 aOutError)
{
    aOutText.clear();
    std::ifstream ifs(aPath, std::ios::binary);
    if (!ifs.is_open())
    {
        if (aOutError)
        {
            const auto u8 = aPath.u8string();
            *aOutError    = std::string("无法打开文件: ")
                         + std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        }
        return false;
    }

    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (bytes.empty())
    {
        if (aOutError) *aOutError = "文件内容为空";
        return false;
    }

    // Detect ZIP/XLSX magic (PK\x03\x04)
    const bool isZip = bytes.size() >= 4 && bytes[0] == 0x50 && bytes[1] == 0x4B && bytes[2] == 0x03 && bytes[3] == 0x04;
    if (isZip)
    {
#ifdef LIXTEEN_HAS_ZLIB
        std::map<std::string, std::string> xmlMap;
        if (!ExtractZipEntries(bytes, xmlMap))
        {
            if (aOutError) *aOutError = "XLSX 压缩包解析失败，请确认未加密或另存为 CSV";
            return false;
        }
        std::vector<std::string> sst;
        if (const auto it = xmlMap.find("xl/sharedStrings.xml"); it != xmlMap.end())
        {
            sst = ParseXlsxSharedStrings(it->second);
        }
        std::string sheetXml;
        if (const auto it = xmlMap.find("xl/worksheets/sheet1.xml"); it != xmlMap.end())
        {
            sheetXml = it->second;
        }
        else
        {
            for (const auto& [k, v] : xmlMap)
            {
                if (k.rfind("xl/worksheets/sheet", 0) == 0)
                {
                    sheetXml = v;
                    break;
                }
            }
        }
        if (sheetXml.empty())
        {
            if (aOutError) *aOutError = "XLSX 文件中未找到有效工作表";
            return false;
        }
        aOutText = ParseXlsxSheetToTsv(sheetXml, sst);
        return !aOutText.empty();
#else
        if (aOutError) *aOutError = "当前构建未启用 ZLIB，请将 Excel 另存为 CSV/TSV";
        return false;
#endif
    }

    // Plain CSV / TSV / TXT / IBIS .pkg (strip UTF-8 BOM if present)
    std::size_t off = 0;
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
    {
        off = 3;
    }
    aOutText.assign(reinterpret_cast<const char*>(bytes.data() + off), bytes.size() - off);
    return !aOutText.empty();
}

std::string ExportSymbolPinsToCsv(const std::vector<SymbolPinRecord>& aPins)
{
    std::ostringstream oss;
    oss << "Ball,PinName,Type,Side,Unit,DieLength_mm,DieDelay_ps\n";
    oss << std::fixed << std::setprecision(3);
    for (const auto& p : aPins)
    {
        oss << p.number << ','
            << p.name << ','
            << p.electrical_type << ','
            << p.side << ','
            << std::max(1, p.unit) << ','
            << p.die_length_mm << ','
            << p.die_delay_ps << '\n';
    }
    return oss.str();
}

SymbolExcelDiffResult ComputeSymbolPinExcelDiff(const std::vector<SymbolPinRecord>& aExistingPins,
                                                std::string_view                    aTabularText)
{
    SymbolExcelDiffResult res;
    if (Trim(aTabularText).empty())
    {
        res.error = "表格内容为空";
        return res;
    }

    const char delim = DetectTabularDelimiter(aTabularText);
    std::vector<SymbolPinRecord> incoming;

    // Column auto-detection indices
    int colNum = 0, colName = 1, colType = 2, colSide = 3, colUnit = 4, colDieLen = -1, colDieDelay = -1;
    bool sawHeader = false;

    std::size_t pos = 0;
    while (pos < aTabularText.size())
    {
        std::size_t nl = aTabularText.find('\n', pos);
        if (nl == std::string_view::npos) nl = aTabularText.size();
        const std::string_view line = aTabularText.substr(pos, nl - pos);
        pos = (nl < aTabularText.size()) ? (nl + 1) : aTabularText.size();

        if (Trim(line).empty()) continue;
        const auto cols = SplitCsvOrTsvLine(line, delim);
        if (cols.size() < 2) continue;

        if (!sawHeader && incoming.empty())
        {
            const std::string h0 = ToLower(cols[0]);
            const std::string h1 = ToLower(cols[1]);
            if (h0.find("ball") != std::string::npos || h0.find("pin") != std::string::npos
                || h0.find("num") != std::string::npos || h0.find("球") != std::string::npos
                || h0.find("号") != std::string::npos || h1.find("name") != std::string::npos
                || h1.find("signal") != std::string::npos || h1.find("名") != std::string::npos)
            {
                sawHeader = true;
                colNum = colName = colType = colSide = colUnit = colDieLen = colDieDelay = -1;
                for (int ci = 0; ci < static_cast<int>(cols.size()); ++ci)
                {
                    const std::string h = ToLower(cols[static_cast<std::size_t>(ci)]);
                    if (colNum < 0 && (h.find("ball") != std::string::npos || h.find("pin#") != std::string::npos
                                       || h.find("num") != std::string::npos || h == "pin"
                                       || h.find("球号") != std::string::npos || h.find("脚号") != std::string::npos))
                        colNum = ci;
                    else if (colName < 0 && (h.find("name") != std::string::npos || h.find("signal") != std::string::npos
                                             || h.find("net") != std::string::npos || h.find("名称") != std::string::npos))
                        colName = ci;
                    else if (colType < 0 && (h.find("type") != std::string::npos || h.find("dir") != std::string::npos
                                             || h.find("类型") != std::string::npos))
                        colType = ci;
                    else if (colSide < 0 && (h.find("side") != std::string::npos || h.find("边") != std::string::npos))
                        colSide = ci;
                    else if (colUnit < 0 && (h.find("unit") != std::string::npos || h.find("bank") != std::string::npos
                                             || h.find("区") != std::string::npos))
                        colUnit = ci;
                    else if (colDieLen < 0 && (h.find("length") != std::string::npos || h.find("线长") != std::string::npos))
                        colDieLen = ci;
                    else if (colDieDelay < 0 && (h.find("delay") != std::string::npos || h.find("延时") != std::string::npos))
                        colDieDelay = ci;
                }
                if (colNum < 0) colNum = 0;
                if (colName < 0) colName = 1;
                continue;
            }
        }

        auto getCol = [&](int idx) -> std::string
        {
            if (idx < 0 || static_cast<std::size_t>(idx) >= cols.size()) return {};
            return cols[static_cast<std::size_t>(idx)];
        };

        const std::string num = ToUpper(Trim(getCol(colNum)));
        const std::string nm  = Trim(getCol(colName));
        if (num.empty() || nm.empty()) continue;

        SymbolPinRecord rec;
        rec.number          = num;
        rec.name            = nm;
        rec.electrical_type = NormalizeElectricalType(getCol(colType));
        const std::string sRaw = getCol(colSide);
        rec.side            = sRaw.empty() ? "L" : NormalizePinSide(sRaw);
        rec.active_low      = LooksLikeActiveLowName(nm);

        const std::string uRaw = getCol(colUnit);
        if (!uRaw.empty())
        {
            const std::string uUp = ToUpper(uRaw);
            if (uUp.size() == 1 && uUp[0] >= 'A' && uUp[0] <= 'Z')
            {
                rec.unit = (uUp[0] - 'A') + 1;
            }
            else if (uUp.find("UNIT ") != std::string::npos)
            {
                const std::size_t p = uUp.find("UNIT ") + 5;
                if (p < uUp.size() && uUp[p] >= 'A' && uUp[p] <= 'Z')
                    rec.unit = (uUp[p] - 'A') + 1;
            }
            else
            {
                try { rec.unit = std::max(1, std::stoi(uRaw)); } catch (...) { rec.unit = 1; }
            }
        }

        double dl = 0.0, dd = 0.0;
        if (colDieLen >= 0 && TryParseDouble(getCol(colDieLen), dl) && dl > 0.0)
        {
            rec.die_length_mm = Round3(dl);
        }
        if (colDieDelay >= 0 && TryParseDouble(getCol(colDieDelay), dd) && dd > 0.0)
        {
            rec.die_delay_ps = Round3(dd);
        }
        incoming.push_back(std::move(rec));
    }

    if (incoming.empty())
    {
        res.error = "未解析到有效的引脚行（需至少包含 引脚号/球号 与 引脚名称 两列）";
        return res;
    }

    std::unordered_map<std::string, SymbolPinRecord> existMap;
    for (const auto& p : aExistingPins)
    {
        existMap[ToUpper(Trim(p.number))] = p;
    }

    std::set<std::string> seenIncoming;
    for (const auto& inc : incoming)
    {
        seenIncoming.insert(inc.number);
        SymbolPinDiffRow row;
        row.number = inc.number;
        row.after  = inc;
        if (const auto it = existMap.find(inc.number); it == existMap.end())
        {
            row.status  = PinDiffStatus::Added;
            row.summary = "+ 新增引脚 " + inc.name;
            ++res.added_count;
        }
        else
        {
            row.before = it->second;
            // Preserve existing geometric coordinates & side if incoming did not specify side explicitly
            row.after.x_mm      = it->second.x_mm;
            row.after.y_mm      = it->second.y_mm;
            row.after.length_mm = it->second.length_mm;
            if (row.after.die_length_mm <= 0.0) row.after.die_length_mm = it->second.die_length_mm;
            if (row.after.die_delay_ps <= 0.0) row.after.die_delay_ps = it->second.die_delay_ps;

            const bool changed = (row.before.name != row.after.name)
                              || (row.before.electrical_type != row.after.electrical_type)
                              || (row.before.unit != row.after.unit)
                              || (std::abs(row.before.die_length_mm - row.after.die_length_mm) > 1e-4)
                              || (std::abs(row.before.die_delay_ps - row.after.die_delay_ps) > 1e-3);
            if (changed)
            {
                row.status  = PinDiffStatus::Modified;
                row.summary = row.before.name + " -> " + row.after.name;
                ++res.modified_count;
            }
            else
            {
                row.status  = PinDiffStatus::Unchanged;
                row.summary = "无变化";
                ++res.unchanged_count;
            }
        }
        res.rows.push_back(std::move(row));
    }

    for (const auto& p : aExistingPins)
    {
        const std::string key = ToUpper(Trim(p.number));
        if (seenIncoming.count(key) == 0)
        {
            SymbolPinDiffRow row;
            row.status  = PinDiffStatus::KeptOnly;
            row.number  = key;
            row.before  = p;
            row.after   = p;
            row.summary = "Excel 未提及（默认安全保留）";
            ++res.kept_count;
            res.rows.push_back(std::move(row));
        }
    }

    res.ok = true;
    return res;
}

std::vector<SymbolPinRecord> ApplySymbolPinExcelDiff(const std::vector<SymbolPinRecord>& aExistingPins,
                                                     const SymbolExcelDiffResult&        aDiff,
                                                     bool                                aAddNewPins,
                                                     bool                                aRemoveMissing)
{
    std::unordered_map<std::string, const SymbolPinDiffRow*> diffMap;
    for (const auto& r : aDiff.rows)
    {
        diffMap[ToUpper(Trim(r.number))] = &r;
    }

    std::vector<SymbolPinRecord> out;
    out.reserve(aExistingPins.size() + static_cast<std::size_t>(std::max(0, aDiff.added_count)));
    for (const auto& p : aExistingPins)
    {
        const std::string key = ToUpper(Trim(p.number));
        const auto        it  = diffMap.find(key);
        if (it == diffMap.end())
        {
            out.push_back(p);
            continue;
        }
        if (it->second->status == PinDiffStatus::KeptOnly)
        {
            if (!aRemoveMissing)
            {
                out.push_back(p);
            }
        }
        else
        {
            out.push_back(it->second->after);
        }
    }

    if (aAddNewPins)
    {
        for (const auto& r : aDiff.rows)
        {
            if (r.status == PinDiffStatus::Added)
            {
                out.push_back(r.after);
            }
        }
    }
    return out;
}

// ============================================================================
// 5. Chip Internal Pin-to-Die Package Length / Delay Engine
// ============================================================================

std::string NormalizeSignalMatchKey(std::string_view aName)
{
    std::string out;
    out.reserve(aName.size());
    for (char c : aName)
    {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc))
        {
            out.push_back(static_cast<char>(std::toupper(uc)));
        }
    }
    return out;
}

PinDieImportResult ParsePinDieLengthTable(std::string_view aRawText, double aPsPerMm)
{
    PinDieImportResult res;
    const double       psPerMm = (aPsPerMm > 0.1) ? aPsPerMm : kDefaultSubstratePsPerMm;
    if (Trim(aRawText).empty())
    {
        res.error = "封装线长表内容为空";
        return res;
    }

    // Check IBIS `.pkg` style lines: e.g. `A1  len=4.85mm` or `B3 len=182.5mil`
    if (aRawText.find("len=") != std::string_view::npos || aRawText.find("[Pin Numbers]") != std::string_view::npos)
    {
        res.detected_unit = "mm";
        std::size_t pos   = 0;
        while (pos < aRawText.size())
        {
            std::size_t nl = aRawText.find('\n', pos);
            if (nl == std::string_view::npos) nl = aRawText.size();
            const std::string line = Trim(aRawText.substr(pos, nl - pos));
            pos = (nl < aRawText.size()) ? (nl + 1) : aRawText.size();
            if (line.empty() || line[0] == '|' || line[0] == '[' || line[0] == '#') continue;

            const std::size_t lenPos = line.find("len=");
            if (lenPos == std::string::npos) continue;

            std::istringstream iss(line);
            std::string        pinTok;
            iss >> pinTok;
            const std::string valTok = Trim(line.substr(lenPos + 4));
            double            val    = 0.0;
            if (!TryParseDouble(valTok, val) || val <= 0.0) continue;

            const std::string lowVal = ToLower(valTok);
            PinDieLengthEntry e;
            e.pin_number = ToUpper(pinTok);
            if (lowVal.find("mil") != std::string::npos)
            {
                e.length_mm   = Round3(val * 0.0254);
                e.delay_ps    = Round3(e.length_mm * psPerMm);
                e.source_unit = "mil";
            }
            else if (lowVal.find("um") != std::string::npos)
            {
                e.length_mm   = Round3(val * 0.001);
                e.delay_ps    = Round3(e.length_mm * psPerMm);
                e.source_unit = "um";
            }
            else if (lowVal.find("ps") != std::string::npos)
            {
                e.delay_ps    = Round3(val);
                e.length_mm   = Round3(val / psPerMm);
                e.source_unit = "ps";
            }
            else
            {
                // IBIS default len=0 is inches if unitless? In modern vendor .pkg mm is explicit; default mm
                e.length_mm   = Round3(val);
                e.delay_ps    = Round3(e.length_mm * psPerMm);
                e.source_unit = "mm";
            }
            res.entries.push_back(std::move(e));
        }
        res.ok = !res.entries.empty();
        if (!res.ok) res.error = "IBIS .pkg 中未找到有效 len= 封装线长记录";
        return res;
    }

    // Tabular CSV / TSV / XLSX-extracted text
    const char delim = DetectTabularDelimiter(aRawText);
    int        colBall = 0, colSig = 1, colVal = 2, colValMax = -1;
    std::string unit = "mm";
    bool       sawHeader = false;

    std::size_t pos = 0;
    while (pos < aRawText.size())
    {
        std::size_t nl = aRawText.find('\n', pos);
        if (nl == std::string_view::npos) nl = aRawText.size();
        const std::string_view line = aRawText.substr(pos, nl - pos);
        pos = (nl < aRawText.size()) ? (nl + 1) : aRawText.size();

        if (Trim(line).empty()) continue;
        const auto cols = SplitCsvOrTsvLine(line, delim);
        if (cols.size() < 2) continue;

        if (!sawHeader && res.entries.empty())
        {
            const std::string fullLow = ToLower(line);
            if (fullLow.find("ball") != std::string::npos || fullLow.find("pin") != std::string::npos
                || fullLow.find("net") != std::string::npos || fullLow.find("signal") != std::string::npos
                || fullLow.find("length") != std::string::npos || fullLow.find("delay") != std::string::npos
                || fullLow.find("线长") != std::string::npos || fullLow.find("延时") != std::string::npos)
            {
                sawHeader = true;
                if (fullLow.find("(um)") != std::string::npos || fullLow.find("um)") != std::string::npos
                    || fullLow.find("µm") != std::string::npos || fullLow.find("微米") != std::string::npos)
                    unit = "um";
                else if (fullLow.find("(mil") != std::string::npos || fullLow.find("mil)") != std::string::npos)
                    unit = "mil";
                else if (fullLow.find("(ps") != std::string::npos || fullLow.find("ps)") != std::string::npos
                         || fullLow.find("皮秒") != std::string::npos)
                    unit = "ps";
                else if (fullLow.find("(ns") != std::string::npos || fullLow.find("ns)") != std::string::npos)
                    unit = "ns";
                else if (fullLow.find("(fs") != std::string::npos || fullLow.find("fs)") != std::string::npos)
                    unit = "fs";
                else
                    unit = "mm";

                colBall = colSig = colVal = colValMax = -1;
                for (int ci = 0; ci < static_cast<int>(cols.size()); ++ci)
                {
                    const std::string h = ToLower(cols[static_cast<std::size_t>(ci)]);
                    if (colBall < 0 && (h.find("ball") != std::string::npos || h.find("pin#") != std::string::npos
                                        || h == "pin" || h.find("球号") != std::string::npos || h.find("脚号") != std::string::npos))
                        colBall = ci;
                    else if (colSig < 0 && (h.find("signal") != std::string::npos || h.find("net") != std::string::npos
                                            || h.find("name") != std::string::npos || h.find("网络") != std::string::npos
                                            || h.find("名称") != std::string::npos))
                        colSig = ci;
                    else if (h.find("min") != std::string::npos && (h.find("len") != std::string::npos || h.find("del") != std::string::npos || colVal < 0))
                        colVal = ci;
                    else if (h.find("max") != std::string::npos && (h.find("len") != std::string::npos || h.find("del") != std::string::npos || colVal >= 0))
                        colValMax = ci;
                    else if (colVal < 0 && (h.find("len") != std::string::npos || h.find("del") != std::string::npos
                                            || h.find("pkg") != std::string::npos || h.find("die") != std::string::npos
                                            || h.find("线长") != std::string::npos || h.find("延时") != std::string::npos))
                        colVal = ci;
                }
                // Support 2-column table: Signal/Ball + Value
                if (colVal < 0) colVal = static_cast<int>(cols.size()) - 1;
                if (colBall < 0 && colSig < 0) colBall = 0;
                continue;
            }
        }

        auto getCol = [&](int idx) -> std::string
        {
            if (idx < 0 || static_cast<std::size_t>(idx) >= cols.size()) return {};
            return cols[static_cast<std::size_t>(idx)];
        };

        const std::string ballStr = ToUpper(Trim(getCol(colBall)));
        const std::string sigStr  = Trim(getCol(colSig));
        const std::string valStr  = Trim(getCol(colVal));
        if (ballStr.empty() && sigStr.empty()) continue;

        double v1 = 0.0;
        if (!TryParseDouble(valStr, v1) || v1 <= 0.0) continue;
        if (colValMax >= 0)
        {
            double v2 = 0.0;
            if (TryParseDouble(getCol(colValMax), v2) && v2 > 0.0)
            {
                v1 = 0.5 * (v1 + v2);  // Average Min/Max when vendor supplies range
            }
        }

        // Per-cell unit suffix overrides header unit if present
        std::string rowUnit = unit;
        const std::string lowCell = ToLower(valStr);
        if (lowCell.find("um") != std::string::npos || lowCell.find("µm") != std::string::npos) rowUnit = "um";
        else if (lowCell.find("mil") != std::string::npos) rowUnit = "mil";
        else if (lowCell.find("mm") != std::string::npos) rowUnit = "mm";
        else if (lowCell.find("ps") != std::string::npos) rowUnit = "ps";
        else if (lowCell.find("ns") != std::string::npos) rowUnit = "ns";
        else if (lowCell.find("fs") != std::string::npos) rowUnit = "fs";

        PinDieLengthEntry e;
        e.pin_number  = ballStr;
        e.signal_name = sigStr;
        e.source_unit = rowUnit;
        if (rowUnit == "um")
        {
            e.length_mm = Round3(v1 * 0.001);
            e.delay_ps  = Round3(e.length_mm * psPerMm);
        }
        else if (rowUnit == "mil")
        {
            e.length_mm = Round3(v1 * 0.0254);
            e.delay_ps  = Round3(e.length_mm * psPerMm);
        }
        else if (rowUnit == "ps")
        {
            e.delay_ps  = Round3(v1);
            e.length_mm = Round3(v1 / psPerMm);
        }
        else if (rowUnit == "ns")
        {
            e.delay_ps  = Round3(v1 * 1000.0);
            e.length_mm = Round3(e.delay_ps / psPerMm);
        }
        else if (rowUnit == "fs")
        {
            e.delay_ps  = Round3(v1 * 0.001);
            e.length_mm = Round3(e.delay_ps / psPerMm);
        }
        else
        {
            e.length_mm = Round3(v1);
            e.delay_ps  = Round3(e.length_mm * psPerMm);
        }
        res.entries.push_back(std::move(e));
    }

    res.detected_unit = unit;
    res.ok            = !res.entries.empty();
    if (!res.ok)
    {
        res.error = "未解析到有效的芯片封装线长/延时记录";
    }
    return res;
}

PinDieImportResult MatchPinDieLengthsToSymbol(const std::vector<SymbolPinRecord>& aSymbolPins,
                                              std::string_view                    aRawTableText,
                                              double                              aPsPerMm)
{
    PinDieImportResult parsed = ParsePinDieLengthTable(aRawTableText, aPsPerMm);
    if (!parsed.ok)
    {
        return parsed;
    }

    std::unordered_map<std::string, const SymbolPinRecord*> byNum;
    std::unordered_map<std::string, const SymbolPinRecord*> byNormSig;
    for (const auto& p : aSymbolPins)
    {
        byNum[ToUpper(Trim(p.number))] = &p;
        const std::string nk = NormalizeSignalMatchKey(p.name);
        if (!nk.empty())
        {
            byNormSig[nk] = &p;
        }
    }

    for (auto& e : parsed.entries)
    {
        const SymbolPinRecord* hit = nullptr;
        if (!e.pin_number.empty())
        {
            if (const auto it = byNum.find(ToUpper(Trim(e.pin_number))); it != byNum.end())
            {
                hit            = it->second;
                e.match_method = "ball_exact";
                ++parsed.matched_by_pin;
            }
        }
        if (!hit && !e.signal_name.empty())
        {
            const std::string nk = NormalizeSignalMatchKey(e.signal_name);
            if (const auto it = byNormSig.find(nk); it != byNormSig.end())
            {
                hit            = it->second;
                e.pin_number   = ToUpper(Trim(hit->number));
                e.match_method = "net_normalized";
                ++parsed.matched_by_net;
            }
            else
            {
                // Substring suffix fallback (e.g., vendor "DDR0_DQ0" vs symbol "DQ0" or schematic net "SOC_MIPI_CLK_P")
                for (const auto& p : aSymbolPins)
                {
                    const std::string pk = NormalizeSignalMatchKey(p.name);
                    if (pk.size() >= 4 && (nk.ends_with(pk) || pk.ends_with(nk)))
                    {
                        hit            = &p;
                        e.pin_number   = ToUpper(Trim(hit->number));
                        e.match_method = "net_normalized";
                        ++parsed.matched_by_net;
                        break;
                    }
                }
            }
        }
        if (hit && e.signal_name.empty())
        {
            e.signal_name = hit->name;
        }
        if (!hit)
        {
            e.match_method = "unmatched";
            ++parsed.unmatched;
        }
    }
    return parsed;
}

std::string SerializePinDieMapJson(const std::vector<PinDieLengthEntry>& aEntries)
{
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& e : aEntries)
    {
        if (e.pin_number.empty() && e.signal_name.empty()) continue;
        if (e.length_mm <= 0.0 && e.delay_ps <= 0.0) continue;
        nlohmann::json obj = {
            {"p", ToUpper(Trim(e.pin_number))},
            {"mm", Round3(e.length_mm)},
            {"ps", Round3(e.delay_ps)},
        };
        if (!e.signal_name.empty()) obj["n"] = e.signal_name;
        if (!e.source_unit.empty()) obj["u"] = e.source_unit;
        arr.push_back(std::move(obj));
    }
    nlohmann::json root = {
        {"v", 1},
        {"pins", std::move(arr)},
    };
    return root.dump();
}

std::vector<PinDieLengthEntry> ParsePinDieMapJson(std::string_view aJsonText)
{
    std::vector<PinDieLengthEntry> out;
    if (Trim(aJsonText).empty())
    {
        return out;
    }
    const nlohmann::json root = nlohmann::json::parse(aJsonText.begin(), aJsonText.end(), nullptr, false);
    if (!root.is_object() || !root.contains("pins") || !root["pins"].is_array())
    {
        return out;
    }
    for (const auto& item : root["pins"])
    {
        if (!item.is_object()) continue;
        PinDieLengthEntry e;
        e.pin_number  = ToUpper(Trim(item.value("p", std::string())));
        e.signal_name = Trim(item.value("n", std::string()));
        e.length_mm   = item.value("mm", 0.0);
        e.delay_ps    = item.value("ps", 0.0);
        e.source_unit = item.value("u", std::string("mm"));
        if ((!e.pin_number.empty() || !e.signal_name.empty()) && (e.length_mm > 0.0 || e.delay_ps > 0.0))
        {
            out.push_back(std::move(e));
        }
    }
    return out;
}

bool ResolvePadDieLength(const std::vector<PinDieLengthEntry>& aEntries,
                         std::string_view                      aPadNumber,
                         std::string_view                      aNetName,
                         double&                               aOutLengthMm,
                         double&                               aOutDelayPs)
{
    const std::string padKey = ToUpper(Trim(aPadNumber));
    if (!padKey.empty())
    {
        for (const auto& e : aEntries)
        {
            if (e.pin_number == padKey)
            {
                aOutLengthMm = e.length_mm;
                aOutDelayPs  = e.delay_ps;
                return true;
            }
        }
    }

    const std::string netKey = NormalizeSignalMatchKey(aNetName);
    if (!netKey.empty())
    {
        for (const auto& e : aEntries)
        {
            const std::string sigKey = NormalizeSignalMatchKey(e.signal_name);
            if (!sigKey.empty() && (sigKey == netKey || (sigKey.size() >= 4 && netKey.ends_with(sigKey))))
            {
                aOutLengthMm = e.length_mm;
                aOutDelayPs  = e.delay_ps;
                return true;
            }
        }
    }
    return false;
}

// ============================================================================
// 6. Symbol Auto-Fit Box & 8-Rule Real-Time SRC
// ============================================================================

SymbolBoxFitResult ComputeSymbolAutoFitBox(const std::vector<SymbolPinRecord>& aPins, double aGridMm)
{
    SymbolBoxFitResult res;
    const double       grid = (aGridMm > 0.5) ? aGridMm : 2.54;
    std::size_t        maxLeftChars  = 0;
    std::size_t        maxRightChars = 0;
    int                leftCnt = 0, rightCnt = 0, topCnt = 0, botCnt = 0;

    for (const auto& p : aPins)
    {
        const std::size_t len = p.name.size();
        if (p.side == "L") { maxLeftChars = std::max(maxLeftChars, len); ++leftCnt; }
        else if (p.side == "R") { maxRightChars = std::max(maxRightChars, len); ++rightCnt; }
        else if (p.side == "T") ++topCnt;
        else if (p.side == "B") ++botCnt;
    }

    // 50mil (~1.27mm) char width + comfortable center breathing margin (~5.08mm)
    const double charW    = 1.15;
    const double minLRW   = static_cast<double>(maxLeftChars + maxRightChars) * charW + 6.35;
    const double minTBW   = static_cast<double>(std::max(topCnt, botCnt) + 1) * grid * 2.0;
    const double rawW     = std::max({10.16, minLRW, minTBW});
    const double rawH     = std::max(10.16, static_cast<double>(std::max(leftCnt, rightCnt) + 2) * grid);

    // Snap width & height to even grid multiples so center stays strictly on grid
    res.body_w_mm = Round3(std::ceil(rawW / (2.0 * grid)) * (2.0 * grid));
    res.body_h_mm = Round3(std::ceil(rawH / (2.0 * grid)) * (2.0 * grid));
    return res;
}

std::vector<StudioRuleFinding> RunSymbolStudioSrc(
    const std::vector<SymbolPinRecord>& aPins,
    double                              aBodyWidthMm,
    const std::vector<std::string>&     aFootprintPadNumbers,
    bool                                aHasRefAndValue,
    double                              aGridMm)
{
    using Sev = StudioRuleFinding::Severity;
    std::vector<StudioRuleFinding> out;
    const double                   grid = (aGridMm > 0.5) ? aGridMm : 2.54;

    if (aPins.empty())
    {
        out.push_back({Sev::Error, "SYM_NO_PINS", "符号不含任何电气引脚", "请放引脚或导入表格批量生成"});
        return out;
    }

    // 1. 100mil electrical grid alignment check
    int offGrid = 0;
    for (const auto& p : aPins)
    {
        const double ex = std::abs(p.x_mm - SnapToStep(p.x_mm, grid));
        const double ey = std::abs(p.y_mm - SnapToStep(p.y_mm, grid));
        if (ex > 0.02 || ey > 0.02) ++offGrid;
    }
    if (offGrid > 0)
    {
        out.push_back({Sev::Error, "SYM_OFF_GRID", "存在 " + std::to_string(offGrid) + " 个引脚偏离 100mil 电气格点",
                       "原理图连线易虚接，按 Ctrl+Shift+K 一键强制吸附格点"});
    }
    else
    {
        out.push_back({Sev::Ok, "SYM_OFF_GRID", "全引脚严格对齐 100mil 电气格点", ""});
    }

    // 2. Duplicate pin number & empty name check
    std::set<std::string> seenNums;
    int dupes = 0, emptyNames = 0;
    for (const auto& p : aPins)
    {
        const std::string k = ToUpper(Trim(p.number));
        if (!seenNums.insert(k).second) ++dupes;
        if (Trim(p.name).empty()) ++emptyNames;
    }
    if (dupes > 0 || emptyNames > 0)
    {
        out.push_back({Sev::Error, "SYM_DUP_OR_EMPTY", "存在重复引脚号 (" + std::to_string(dupes)
                                                            + ") 或空引脚名 (" + std::to_string(emptyNames) + ")",
                       "请在引脚全表核对并修复"});
    }
    else
    {
        out.push_back({Sev::Ok, "SYM_DUP_OR_EMPTY", "引脚编号唯一且名称完整", ""});
    }

    // 3. Body width vs text overlap risk
    const SymbolBoxFitResult fit = ComputeSymbolAutoFitBox(aPins, grid);
    if (aBodyWidthMm > 0.1 && aBodyWidthMm + 0.5 < fit.body_w_mm)
    {
        out.push_back({Sev::Warning, "SYM_TEXT_OVERLAP", "外框偏窄，左右引脚名称可能重叠",
                       "建议按 B 键一键自动拟合外框至 " + std::to_string(fit.body_w_mm) + " mm"});
    }
    else
    {
        out.push_back({Sev::Ok, "SYM_TEXT_OVERLAP", "外框宽度充裕，无引脚文字重叠", ""});
    }

    // 4. Electrical type diversity check (ICs with >= 6 pins shouldn't be 100% passive)
    int passiveCnt = 0;
    for (const auto& p : aPins)
    {
        if (p.electrical_type == "passive") ++passiveCnt;
    }
    if (aPins.size() >= 6 && passiveCnt == static_cast<int>(aPins.size()))
    {
        out.push_back({Sev::Warning, "SYM_ALL_PASSIVE", "所有引脚均为 Passive，ERC 电气检查将失效",
                       "建议导入 Excel 表格批量标注 PWR_IN / INPUT / OUTPUT / BIDIR"});
    }
    else
    {
        out.push_back({Sev::Ok, "SYM_ALL_PASSIVE", "引脚电气类型标注合理", ""});
    }

    // 5. Footprint 1:1 pad cross-check (if footprint pad list provided)
    if (!aFootprintPadNumbers.empty())
    {
        std::set<std::string> fpSet;
        for (const auto& pn : aFootprintPadNumbers)
        {
            fpSet.insert(ToUpper(Trim(pn)));
        }
        int missingInSym = 0, extraInSym = 0;
        for (const auto& pn : fpSet)
        {
            if (seenNums.count(pn) == 0) ++missingInSym;
        }
        for (const auto& pn : seenNums)
        {
            if (fpSet.count(pn) == 0) ++extraInSym;
        }
        if (missingInSym > 0 || extraInSym > 0)
        {
            out.push_back({Sev::Error, "SYM_FP_MISMATCH",
                           "符号引脚与绑定封装焊盘不匹配（漏引出 " + std::to_string(missingInSym)
                               + " 脚，多余 " + std::to_string(extraInSym) + " 脚）",
                           "请检查 EP 散热焊盘或球号是否 1:1 对应"});
        }
        else
        {
            out.push_back({Sev::Ok, "SYM_FP_MISMATCH", "符号引脚 ↔ 绑定封装焊盘 1:1 完美匹配", ""});
        }
    }

    // 6. Ref & Value completeness
    if (!aHasRefAndValue)
    {
        out.push_back({Sev::Warning, "SYM_NO_FIELDS", "缺少位号 (Reference) 或型号 (Value) 字段", ""});
    }
    else
    {
        out.push_back({Sev::Ok, "SYM_NO_FIELDS", "位号与型号字段完整", ""});
    }

    // 7. Pin-to-Die package length info readiness (informational)
    int dieCnt = 0;
    for (const auto& p : aPins)
    {
        if (p.die_length_mm > 0.0 || p.die_delay_ps > 0.0) ++dieCnt;
    }
    if (dieCnt > 0)
    {
        out.push_back({Sev::Ok, "SYM_DIE_LENGTH",
                       "已配置 " + std::to_string(dieCnt) + " 条芯片内部封装线长，更新 PCB 将自动计入等长", ""});
    }

    return out;
}

}  // namespace lixteen::library
