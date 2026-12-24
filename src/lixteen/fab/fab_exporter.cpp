#include "lixteen/fab/assembly_tables.h"
#include "lixteen/fab/smt_rotation_db.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/library/parts_database.h"
#include "lixteen/pcb/component_dnp_policy.h"
#include "lixteen/util/csv.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace lixteen::fab
{
namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

std::string StripFootprintLibraryPrefix(std::string_view raw)
{
    const std::size_t colon = raw.rfind(':');
    if (colon != std::string_view::npos && colon + 1 < raw.size())
    {
        return TrimAscii(raw.substr(colon + 1));
    }
    return TrimAscii(raw);
}

bool IsMechanicalNonBomFootprint(std::string_view raw_fp)
{
    const std::string low = ToLowerAscii(StripFootprintLibraryPrefix(raw_fp));
    return low.rfind("mountinghole", 0) == 0 ||
           low.rfind("mh_", 0) == 0 ||
           low.rfind("fiducial", 0) == 0 ||
           low.rfind("testpoint", 0) == 0 ||
           low.rfind("tp_", 0) == 0;
}

bool ShouldExcludeComponentFromBom(const FabComponentInput& c, bool exclude_dnp)
{
    const std::string ref = TrimAscii(c.ref);
    if (ref.empty() || ref.front() == '#')
    {
        return true;
    }
    // Unified BOM/CPL exclusion rule: Value == "NC" / "DNP" / "不贴装" and exclude_from_bom
    // are never orderable or placeable regardless of exclude_dnp toggle.
    if (c.exclude_from_bom || lixteen::pcb::IsComponentValueMarkedNc(c.value))
    {
        return true;
    }
    if (exclude_dnp && lixteen::pcb::ShouldExcludeFromBomOrPos(c.dnp, c.exclude_from_bom, c.value))
    {
        return true;
    }
    if (IsMechanicalNonBomFootprint(c.footprint))
    {
        return true;
    }
    return false;
}

bool ShouldExcludeComponentFromCpl(const FabComponentInput& c, bool smd_only, bool exclude_dnp)
{
    if (ShouldExcludeComponentFromBom(c, exclude_dnp))
    {
        return true;
    }
    if (c.exclude_from_pos)
    {
        return true;
    }
    if (smd_only && (!c.is_smd || c.is_tht))
    {
        return true;
    }
    return false;
}

bool IsCapacitorComponentForVoltageNote(std::string_view aRef,
                                        std::string_view aFootprint,
                                        const lixteen::library::PartRecord* aMatched)
{
    if (aMatched && ToLowerAscii(TrimAscii(aMatched->category)).rfind("capacitor", 0) == 0)
    {
        return true;
    }
    const std::string r = TrimAscii(aRef);
    if (!r.empty() && (r[0] == 'C' || r[0] == 'c') &&
        (r.size() == 1 || r[1] == '?' || std::isdigit(static_cast<unsigned char>(r[1])) != 0))
    {
        return true;
    }
    const std::string stem = ToLowerAscii(StripFootprintLibraryPrefix(aFootprint));
    return stem.rfind("c_", 0) == 0 || stem.rfind("cp_", 0) == 0 || stem.rfind("cap_", 0) == 0;
}

void AppendVoltageCheckNoteIfMissing(std::string& aSpecs)
{
    static constexpr std::string_view kNote = "[自动匹配·请核耐压]";
    if (aSpecs.find(kNote) != std::string::npos)
    {
        return;
    }
    if (!TrimAscii(aSpecs).empty())
    {
        aSpecs = TrimAscii(aSpecs) + " " + std::string(kNote);
    }
    else
    {
        aSpecs = std::string(kNote);
    }
}

std::string NormalizeFootprintForBom(std::string_view raw_fp, FabVendorProfile profile)
{
    const std::string trimmed = TrimAscii(raw_fp);
    if (trimmed.empty())
    {
        return {};
    }
    // Always strip land-pattern density suffixes (_HD / _HS / _L / _N / _M) so
    // HD and non-HD footprints of the same physical component merge cleanly into one BOM line.
    const std::string densityFree = lixteen::library::StripFootprintDensitySuffix(trimmed);
    const std::string basePkg =
        lixteen::library::NormalizeBomBasePackage(densityFree, profile == FabVendorProfile::Jlcpcb);
    if (!basePkg.empty())
    {
        return basePkg;
    }
    if (profile == FabVendorProfile::Jlcpcb)
    {
        const std::string compact = lixteen::agent::FormatCompactFootprintBadge(densityFree);
        if (!compact.empty())
        {
            return compact;
        }
    }
    return StripFootprintLibraryPrefix(densityFree);
}

std::string EscapeCsvCell(std::string_view cell)
{
    return lixteen::util::EscapeCsvCell(cell);
}

double NormalizeAngleDeg(double deg) noexcept
{
    double a = std::fmod(deg, 360.0);
    if (a < 0.0)
    {
        a += 360.0;
    }
    if (std::abs(a) < 0.05 || std::abs(a - 360.0) < 0.05)
    {
        a = 0.0;
    }
    return a;
}

std::string FormatFixed(double v, int precision)
{
    char buf[64]{};
    if (precision == 1)
    {
        std::snprintf(buf, sizeof(buf), "%.1f", v);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%.4f", v);
    }
    return std::string(buf);
}

void AppendLe16(std::string& out, std::uint16_t v)
{
    out.push_back(static_cast<char>(v & 0xFFU));
    out.push_back(static_cast<char>((v >> 8) & 0xFFU));
}

void AppendLe32(std::string& out, std::uint32_t v)
{
    out.push_back(static_cast<char>(v & 0xFFU));
    out.push_back(static_cast<char>((v >> 8) & 0xFFU));
    out.push_back(static_cast<char>((v >> 16) & 0xFFU));
    out.push_back(static_cast<char>((v >> 24) & 0xFFU));
}

}  // namespace

FabVendorProfile ParseVendorProfile(std::string_view profile_str) noexcept
{
    const std::string low = ToLowerAscii(TrimAscii(profile_str));
    if (low == "generic" || low == "standard" || low == "pcbway" || low == "allpcb")
    {
        return FabVendorProfile::Generic;
    }
    return FabVendorProfile::Jlcpcb;
}

std::string_view VendorProfileSlug(FabVendorProfile profile) noexcept
{
    return (profile == FabVendorProfile::Generic) ? "generic" : "jlcpcb";
}

int CompareNaturalDesignator(std::string_view a, std::string_view b) noexcept
{
    std::size_t ia = 0;
    std::size_t ib = 0;
    while (ia < a.size() && ib < b.size())
    {
        const unsigned char ca = static_cast<unsigned char>(a[ia]);
        const unsigned char cb = static_cast<unsigned char>(b[ib]);
        const bool da = std::isdigit(ca) != 0;
        const bool db = std::isdigit(cb) != 0;
        if (da && db)
        {
            while (ia < a.size() && a[ia] == '0')
            {
                ++ia;
            }
            while (ib < b.size() && b[ib] == '0')
            {
                ++ib;
            }
            std::size_t ja = ia;
            std::size_t jb = ib;
            while (ja < a.size() && std::isdigit(static_cast<unsigned char>(a[ja])) != 0)
            {
                ++ja;
            }
            while (jb < b.size() && std::isdigit(static_cast<unsigned char>(b[jb])) != 0)
            {
                ++jb;
            }
            const std::size_t lena = ja - ia;
            const std::size_t lenb = jb - ib;
            if (lena != lenb)
            {
                return (lena < lenb) ? -1 : 1;
            }
            for (std::size_t k = 0; k < lena; ++k)
            {
                if (a[ia + k] != b[ib + k])
                {
                    return (a[ia + k] < b[ib + k]) ? -1 : 1;
                }
            }
            ia = ja;
            ib = jb;
        }
        else
        {
            const unsigned char ua = static_cast<unsigned char>(std::toupper(ca));
            const unsigned char ub = static_cast<unsigned char>(std::toupper(cb));
            if (ua != ub)
            {
                return (ua < ub) ? -1 : 1;
            }
            if (ca != cb)
            {
                return (ca < cb) ? -1 : 1;
            }
            ++ia;
            ++ib;
        }
    }
    if (ia == a.size() && ib == b.size())
    {
        return 0;
    }
    return (ia == a.size()) ? -1 : 1;
}

std::vector<FabBomGroupRow> BuildNormalizedBomRows(
    const std::vector<FabComponentInput>& comps,
    FabVendorProfile profile,
    bool exclude_dnp)
{
    // Merge key: (normalized Value, density-stripped Base Package, electrical rating e.g. 16V/X7R/Isat, LCSC, MPN).
    // Guarantees HD & non-HD footprints of the exact same physical component merge into ONE BOM row,
    // while different voltage ratings or part numbers stay cleanly separated.
    using GroupKey = std::tuple<std::string, std::string, std::string, std::string, std::string>;
    std::map<GroupKey, FabBomGroupRow> groups;
    std::map<GroupKey, std::string>    seenDensityTier;

    for (const auto& c : comps)
    {
        if (ShouldExcludeComponentFromBom(c, exclude_dnp))
        {
            continue;
        }
        const std::string ref = TrimAscii(c.ref);

        const std::string val       = TrimAscii(c.value);
        const std::string valKey    = lixteen::library::NormalizeComponentValueToken(val);
        const std::string fp        = NormalizeFootprintForBom(c.footprint, profile);
        const std::string fpKey     = ToLowerAscii(lixteen::library::NormalizeBomBasePackage(c.footprint, false));
        const std::string ratingKey = lixteen::library::ExtractBomElectricalRatingKey(val, c.specs);
        const std::string lcsc      = TrimAscii(c.lcsc_part);
        const std::string mpn       = TrimAscii(c.mpn);
        const std::string tier      = lixteen::library::ExtractFootprintDensityTier(c.footprint);
        const GroupKey key{
            valKey.empty() ? ToLowerAscii(val) : valKey,
            fpKey.empty() ? ToLowerAscii(fp) : fpKey,
            ratingKey,
            ToLowerAscii(lcsc),
            ToLowerAscii(mpn)
        };
        auto& row = groups[key];
        if (row.value.empty() && row.footprint_display.empty())
        {
            row.value             = val;
            row.footprint_display = fp;
            row.lcsc_part         = lcsc;
            row.mpn               = mpn;
            row.manufacturer      = TrimAscii(c.manufacturer);
            row.specs             = TrimAscii(c.specs);
            row.unit_price_cny    = c.unit_price_cny;
            row.lcsc_stock        = c.lcsc_stock;
            row.datasheet_url     = TrimAscii(c.datasheet_url);
            row.purchase_url      = TrimAscii(c.purchase_url);
            seenDensityTier[key]  = tier;
        }
        else
        {
            if (seenDensityTier[key] != tier)
            {
                row.merged_density_variants = true;
            }
            if (row.manufacturer.empty() && !c.manufacturer.empty()) row.manufacturer = TrimAscii(c.manufacturer);
            if (row.specs.empty() && !c.specs.empty()) row.specs = TrimAscii(c.specs);
            if (row.unit_price_cny <= 0.0 && c.unit_price_cny > 0.0) row.unit_price_cny = c.unit_price_cny;
            if (row.lcsc_stock < 0 && c.lcsc_stock >= 0) row.lcsc_stock = c.lcsc_stock;
            if (row.datasheet_url.empty() && !c.datasheet_url.empty()) row.datasheet_url = TrimAscii(c.datasheet_url);
            if (row.purchase_url.empty() && !c.purchase_url.empty()) row.purchase_url = TrimAscii(c.purchase_url);
        }
        row.designators.push_back(ref);
        ++row.quantity;
    }

    std::vector<FabBomGroupRow> out;
    out.reserve(groups.size());
    for (auto& [k, row] : groups)
    {
        (void)k;
        std::sort(row.designators.begin(), row.designators.end(),
                  [](const std::string& x, const std::string& y)
                  { return CompareNaturalDesignator(x, y) < 0; });
        out.push_back(std::move(row));
    }

    std::sort(out.begin(), out.end(),
              [](const FabBomGroupRow& x, const FabBomGroupRow& y)
              {
                  const std::string& rx = x.designators.empty() ? std::string() : x.designators.front();
                  const std::string& ry = y.designators.empty() ? std::string() : y.designators.front();
                  return CompareNaturalDesignator(rx, ry) < 0;
              });
    return out;
}

namespace
{
using Table = std::vector<std::vector<std::string>>;

Table BomTable(const std::vector<FabBomGroupRow>& rows, FabVendorProfile profile)
{
    const bool jlc = profile == FabVendorProfile::Jlcpcb;
    const bool prices = !jlc && std::any_of(rows.begin(), rows.end(), [](const auto& r) {
        return r.unit_price_cny > 0 || r.lcsc_stock >= 0 ||
               !r.datasheet_url.empty() || !r.purchase_url.empty();
    });
    Table table;
    table.reserve(rows.size() + 1);
    if (jlc)
        table.push_back({"Comment", "Designator", "Footprint", "LCSC Part #", "Quantity"});
    else
        table.push_back({"Reference", "Quantity", "Value", "Footprint", "MPN", "LCSC", "Manufacturer", "Specs"});
    if (prices)
        table.front().insert(table.front().end(), {"UnitPrice(CNY)", "Stock", "Datasheet", "PurchaseLink"});

    for (const auto& row : rows)
    {
        std::string refs;
        for (std::size_t i = 0; i < row.designators.size(); ++i)
        {
            if (i) refs += jlc ? "," : ", ";
            refs += row.designators[i];
        }
        const auto qty = std::to_string(row.quantity);
        if (jlc)
            table.push_back({row.value, refs, row.footprint_display, row.lcsc_part, qty});
        else
            table.push_back({refs, qty, row.value, row.footprint_display, row.mpn, row.lcsc_part,
                             row.manufacturer, row.specs});
        if (prices)
            table.back().insert(table.back().end(), {
                row.unit_price_cny > 0 ? FormatFixed(row.unit_price_cny, 4) : "",
                row.lcsc_stock >= 0 ? std::to_string(row.lcsc_stock) : "",
                row.datasheet_url, row.purchase_url});
    }
    return table;
}

std::string SheetText(std::string_view s)
{
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = s[i];
        // Protect literal Excel escape sequences in part numbers.
        if (c == '_' && i + 6 < s.size() && s[i + 1] == 'x' && s[i + 6] == '_' &&
            s.substr(i + 2, 4).find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos)
            out += "_x005F_";
        else if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '\r') out += "&#13;";
        else if (c >= 32 || c == '\n' || c == '\t') out += static_cast<char>(c);
    }
    return out;
}
} // namespace

std::string FormatBomCsvUtf8Bom(const std::vector<FabBomGroupRow>& rows, FabVendorProfile profile)
{
    std::string out = "\xEF\xBB\xBF";
    for (const auto& row : BomTable(rows, profile))
    {
        for (std::size_t col = 0; col < row.size(); ++col)
        {
            if (col) out += ',';
            out += EscapeCsvCell(row[col]);
        }
        out += '\n';
    }
    return out;
}

bool WriteBomXlsx(const std::filesystem::path& path, const std::vector<FabBomGroupRow>& rows,
                  FabVendorProfile profile, std::string* error)
{
    const Table table = BomTable(rows, profile);
    std::ostringstream sheet;
    sheet << R"xml(<?xml version="1.0" encoding="UTF-8"?>
<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
<sheetViews><sheetView workbookViewId="0"><pane ySplit="1" topLeftCell="A2" activePane="bottomLeft" state="frozen"/></sheetView></sheetViews>
<cols>)xml";
    for (std::size_t i = 0; i < table.front().size(); ++i)
    {
        const auto& title = table.front()[i];
        const int width = title == "Quantity" || title == "Stock" ? 12 :
                          title == "Reference" || title == "Designator" ? 42 : 26;
        sheet << "<col min=\"" << i + 1 << "\" max=\"" << i + 1 << "\" width=\"" << width
              << "\" customWidth=\"1\"/>";
    }
    sheet << "</cols><sheetData>";
    for (std::size_t r = 0; r < table.size(); ++r)
    {
        sheet << "<row r=\"" << r + 1 << "\">";
        for (std::size_t c = 0; c < table[r].size(); ++c)
        {
            const auto& title = table[0][c];
            const auto& value = table[r][c];
            if (r >= 1048576 || std::count_if(value.begin(), value.end(),
                    [](unsigned char ch) { return (ch & 0xc0) != 0x80; }) > 32767)
            {
                if (error) *error = "物料表超过 Excel 行数或单元格长度限制，请使用 CSV。";
                return false;
            }
            sheet << "<c r=\"" << char('A' + c) << r + 1 << "\"";
            if (r && (title == "Quantity" || title == "Stock" || title == "UnitPrice(CNY)") &&
                lixteen::util::IsPlainCsvNumber(value))
                sheet << "><v>" << value << "</v></c>";
            else
                sheet << " t=\"inlineStr\"" << (r ? "" : " s=\"1\"")
                      << "><is><t xml:space=\"preserve\">" << SheetText(value) << "</t></is></c>";
        }
        sheet << "</row>";
    }
    sheet << "</sheetData><autoFilter ref=\"A1:" << char('A' + table[0].size() - 1)
          << table.size() << "\"/></worksheet>";
    return WriteZipArchive(path, {
        {"[Content_Types].xml", R"xml(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
<Default Extension="xml" ContentType="application/xml"/>
<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>
<Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>
<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/></Types>)xml"},
        {"_rels/.rels", R"xml(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/></Relationships>)xml"},
        {"xl/workbook.xml", R"xml(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">
<sheets><sheet name="BOM" sheetId="1" r:id="rId1"/></sheets></workbook>)xml"},
        {"xl/_rels/workbook.xml.rels", R"xml(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>
<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/></Relationships>)xml"},
        {"xl/styles.xml", R"xml(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
<fonts count="2"><font><sz val="11"/><name val="Calibri"/></font><font><b/><sz val="11"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font></fonts>
<fills count="3"><fill><patternFill patternType="none"/></fill><fill><patternFill patternType="gray125"/></fill><fill><patternFill patternType="solid"><fgColor rgb="FF1B547A"/><bgColor indexed="64"/></patternFill></fill></fills>
<borders count="1"><border/></borders><cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>
<cellXfs count="2"><xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/><xf numFmtId="0" fontId="1" fillId="2" borderId="0" xfId="0" applyFill="1" applyFont="1"/></cellXfs>
<cellStyles count="1"><cellStyle name="Normal" xfId="0" builtinId="0"/></cellStyles></styleSheet>)xml"},
        {"xl/worksheets/sheet1.xml", sheet.str()}}, error);
}

AssemblyCheck CheckAssembly(const std::vector<FabComponentInput>& schematic,
                            const std::vector<FabComponentInput>& board,
                            const std::vector<FabBomGroupRow>& bom,
                            bool smdOnly, bool excludeDnp)
{
    AssemblyCheck result;
    std::set<std::string> expected, ignored, seen, ordered, placed;
    for (const auto& part : schematic)
    {
        const auto ref = TrimAscii(part.ref);
        if (part.exclude_from_board || ShouldExcludeComponentFromBom(part, true))
            ignored.insert(ref);
        else if (!expected.insert(ref).second || ref.find('?') != std::string::npos)
            result.duplicate_refs.push_back(ref);
    }
    int groupNumber = 0;
    for (const auto& group : bom)
    {
        ++groupNumber;
        if (group.quantity <= 0 || static_cast<std::size_t>(group.quantity) != group.designators.size())
            result.invalid_quantity_rows.push_back(groupNumber);
        for (const auto& designator : group.designators)
        {
            const auto ref = TrimAscii(designator);
            if (!ordered.insert(ref).second)
                result.duplicate_refs.push_back(ref);
            if (!expected.count(ref))
                result.extra_bom.push_back(ref);
        }
    }

    for (const auto& part : board)
    {
        const auto ref = TrimAscii(part.ref);
        if (ref.empty() || ref.front() == '#') continue;
        if (!seen.insert(ref).second)
            result.duplicate_refs.push_back(ref);
        if (!expected.count(ref))
        {
            if (!ShouldExcludeComponentFromBom(part, excludeDnp))
                result.extra_refs.push_back(ref);
            continue;
        }
        if (!ShouldExcludeComponentFromCpl(part, smdOnly, excludeDnp))
            placed.insert(ref);
        else if ((part.exclude_from_pos || (smdOnly && part.is_tht)) &&
                 !ShouldExcludeComponentFromBom(part, excludeDnp))
            result.manual_refs.push_back(ref);
        else
            result.missing_cpl.push_back(ref);
        if (part.specs.find("[自动匹配·请核耐压]") != std::string::npos)
            result.review_refs.push_back(ref);
    }
    result.excluded_refs.assign(ignored.begin(), ignored.end());
    for (const auto& ref : expected)
    {
        if (!seen.count(ref)) result.missing_refs.push_back(ref);
        if (!ordered.count(ref)) result.missing_bom.push_back(ref);
        if (!seen.count(ref) && !placed.count(ref)) result.missing_cpl.push_back(ref);
    }
    result.verified = !expected.empty() && result.missing_refs.empty() && result.extra_refs.empty() &&
        result.duplicate_refs.empty() && result.missing_bom.empty() && result.missing_cpl.empty() &&
        result.extra_bom.empty() && result.invalid_quantity_rows.empty();
    return result;
}

int EnrichBomInputsFromDatabase(
    std::vector<FabComponentInput>& comps,
    const lixteen::library::PartsDatabase& db,
    bool normalize_footprint_code,
    FabBomEnrichReport* out_report)
{
    if (out_report)
    {
        out_report->enriched_count = 0;
        out_report->sku_mismatch_warnings.clear();
    }

    int enriched = 0;
    for (auto& c : comps)
    {
        if (ShouldExcludeComponentFromBom(c, true))
        {
            continue;
        }
        const std::string ref       = TrimAscii(c.ref);
        const std::string origLcsc  = TrimAscii(c.lcsc_part);
        const std::string origMpn   = TrimAscii(c.mpn);
        const std::string origSpecs = TrimAscii(c.specs);

        const auto parsedValOnly = lixteen::library::ParseComponentValueAndSpecs(ref, c.value, c.footprint, "");
        const auto parsedFull    = lixteen::library::ParseComponentValueAndSpecs(ref, c.value, c.footprint, origSpecs);

        bool                              hadStaleConflict = false;
        const lixteen::library::PartRecord* matched        = nullptr;

        if (!origLcsc.empty() || !origMpn.empty())
        {
            // Verify existing LCSC / MPN compatibility against c.value and c.footprint!
            // Note: pass empty specs when checking stale conflict so stale specs copied from the old SKU
            // do not mask a user's Value / Footprint edit.
            const auto rematch = db.MatchByValueAndFootprint(ref, c.value, c.footprint, origLcsc, origMpn, {}, {});
            if (rematch.has_stale_conflict)
            {
                hadStaleConflict = true;
                c.lcsc_part.clear();
                c.mpn.clear();
                c.manufacturer.clear();
                c.specs.clear();
                c.unit_price_cny = 0.0;
                c.lcsc_stock     = -1;
                c.datasheet_url.clear();
                c.purchase_url.clear();

                matched = rematch.best_match;

                if (out_report)
                {
                    FabSkuMismatchWarning warn;
                    warn.ref                 = ref;
                    warn.schematic_value     = TrimAscii(c.value);
                    warn.schematic_footprint = TrimAscii(c.footprint);
                    warn.stale_lcsc          = !origLcsc.empty() ? origLcsc : origMpn;
                    warn.resolved_lcsc       = matched ? matched->lcsc_part : std::string();
                    warn.message             = ref + ": " + rematch.conflict_reason;
                    if (matched && !matched->lcsc_part.empty())
                    {
                        warn.message += " → 已忽略旧料号并按当前数值/封装重匹配为 " + matched->lcsc_part;
                    }
                    else
                    {
                        warn.message += " → 已忽略冲突旧料号（请人工核查选型）";
                    }
                    out_report->sku_mismatch_warnings.push_back(std::move(warn));
                }
            }
        }

        const bool autoInferringSku = origLcsc.empty() || hadStaleConflict;
        if (!hadStaleConflict)
        {
            if (!origLcsc.empty() || !origMpn.empty())
            {
                matched = db.MatchBestPart(ref, c.value, c.footprint, c.lcsc_part, c.mpn);
            }
            else if (!TrimAscii(c.footprint).empty())
            {
                // Strict base-package matching when footprint is present so an 0805 pad never receives an 0402 SKU
                const auto rematch = db.MatchByValueAndFootprint(ref, c.value, c.footprint, {}, {}, {}, origSpecs);
                matched = rematch.best_match;
            }
            else
            {
                matched = db.MatchBestPart(ref, c.value, c.footprint, {}, {});
            }
        }

        if (!matched)
        {
            if (normalize_footprint_code && !c.footprint.empty())
            {
                if (const auto* fpRec = db.FindFootprint(c.footprint))
                {
                    if (!fpRec->standard_code.empty())
                    {
                        c.footprint = fpRec->standard_code;
                    }
                }
            }
            if (hadStaleConflict)
            {
                ++enriched;
            }
            continue;
        }

        // An explicit MPN/brand cannot be combined with another supplier's candidate.
        // Keep the original design untouched and suppress the conflicting ordering code
        // in both export profiles, even if the caller did not request a report.
        auto brand = [](std::string_view name) {
            auto key = ToLowerAscii(TrimAscii(name));
            const auto suffix = key.find('(');
            return TrimAscii(key.substr(0, suffix));
        };
        auto differs = [](const std::string& a, const std::string& b) {
            return !a.empty() && !b.empty() && ToLowerAscii(a) != ToLowerAscii(b);
        };
        if (!hadStaleConflict &&
            (differs(origLcsc, TrimAscii(matched->lcsc_part)) ||
             differs(origMpn, TrimAscii(matched->mpn)) ||
             differs(brand(c.manufacturer), brand(matched->manufacturer))))
        {
            if (out_report)
            {
                const auto message = ref + " 采购信息不一致，已移除导出料号。原值 " + origLcsc +
                    " / " + c.manufacturer + " / " + origMpn + "，候选 " + matched->lcsc_part +
                    " / " + matched->manufacturer + " / " + matched->mpn;
                out_report->sku_mismatch_warnings.push_back(
                    {ref, c.value, c.footprint, origLcsc, {}, message});
            }
            c.lcsc_part.clear();
            c.purchase_url.clear();
            c.unit_price_cny = 0;
            c.lcsc_stock = -1;
            c.specs += " [采购信息冲突·请核对]";
            ++enriched;
            continue;
        }

        bool changed = hadStaleConflict;
        if (TrimAscii(c.lcsc_part).empty() && !matched->lcsc_part.empty())
        {
            c.lcsc_part = matched->lcsc_part;
            changed     = true;
        }
        if (TrimAscii(c.mpn).empty() && !matched->mpn.empty())
        {
            c.mpn   = matched->mpn;
            changed = true;
        }
        if (TrimAscii(c.manufacturer).empty() && !matched->manufacturer.empty())
        {
            c.manufacturer = matched->manufacturer;
            changed        = true;
        }
        if (TrimAscii(c.specs).empty() && !matched->specs.empty())
        {
            c.specs = matched->specs;
            changed = true;
        }

        // Tag auto-inferred voltage-less capacitors with `[自动匹配·请核耐压]`
        const double explicitUserVolt = hadStaleConflict ? parsedValOnly.voltage_v : parsedFull.voltage_v;
        if (autoInferringSku && explicitUserVolt <= 0.0 &&
            IsCapacitorComponentForVoltageNote(ref, c.footprint, matched))
        {
            AppendVoltageCheckNoteIfMissing(c.specs);
            changed = true;
        }

        if (c.unit_price_cny <= 0.0 && matched->lcsc_price_cny > 0.0)
        {
            c.unit_price_cny = matched->lcsc_price_cny;
        }
        if (c.lcsc_stock < 0 && matched->lcsc_stock >= 0)
        {
            c.lcsc_stock = matched->lcsc_stock;
        }
        if (TrimAscii(c.datasheet_url).empty() && !matched->datasheet_url.empty())
        {
            c.datasheet_url = matched->datasheet_url;
        }
        if (TrimAscii(c.purchase_url).empty() && !matched->purchase_url.empty())
        {
            c.purchase_url = matched->purchase_url;
        }
        if (TrimAscii(c.footprint).empty() && !matched->footprint_id.empty())
        {
            c.footprint = matched->footprint_id;
            changed     = true;
        }
        else if (normalize_footprint_code && !matched->package_code.empty())
        {
            c.footprint = matched->package_code;
        }
        if (changed)
        {
            ++enriched;
        }
    }
    if (out_report)
    {
        out_report->enriched_count = enriched;
    }
    return enriched;
}

int CountJlcpcbRotationCompensatedComponents(
    const std::vector<FabComponentInput>& comps,
    bool smd_only,
    bool exclude_dnp)
{
    int compensated = 0;
    for (const auto& c : comps)
    {
        if (ShouldExcludeComponentFromCpl(c, smd_only, exclude_dnp))
        {
            continue;
        }
        const std::string layerLow = ToLowerAscii(TrimAscii(c.layer));
        const bool        isBack   = (layerLow == "b.cu") || (layerLow == "bottom");
        const double      rawRot   = NormalizeSmtAngle360(c.rotation_deg);
        const double      jlcRot   = ComputeJlcpcbCplRotationDeg(c.footprint, c.lcsc_part, c.rotation_deg, isBack);
        const auto        lookup   = LookupJlcpcbPackageRotationOffset(c.footprint, c.lcsc_part);
        if (isBack || std::abs(lookup.offset_deg) > 1e-3 || std::abs(jlcRot - rawRot) > 1e-3)
        {
            ++compensated;
        }
    }
    return compensated;
}

static std::string FormatCpl(const std::vector<FabComponentInput>& comps,
                             FabVendorProfile profile, bool smd_only, bool exclude_dnp, char sep)
{
    std::vector<const FabComponentInput*> filtered;
    filtered.reserve(comps.size());
    for (const auto& c : comps)
    {
        if (ShouldExcludeComponentFromCpl(c, smd_only, exclude_dnp))
        {
            continue;
        }
        filtered.push_back(&c);
    }

    std::sort(filtered.begin(), filtered.end(),
              [](const FabComponentInput* a, const FabComponentInput* b)
              {
                  const bool aback = ToLowerAscii(a->layer).find('b') == 0;
                  const bool bback = ToLowerAscii(b->layer).find('b') == 0;
                  if (aback != bback)
                  {
                      return !aback;
                  }
                  return CompareNaturalDesignator(a->ref, b->ref) < 0;
              });

    std::ostringstream oss;
    oss << "\xEF\xBB\xBF";
    auto writeRow = [&](std::initializer_list<std::string> cells) {
        bool first = true;
        for (const auto& cell : cells)
        {
            if (!first) oss << sep;
            first = false;
            std::string escaped = EscapeCsvCell(cell);
            if (sep == '\t' && cell.find('\t') != std::string::npos && !escaped.starts_with('"'))
                escaped = '"' + escaped + '"';
            oss << escaped;
        }
        oss << '\n';
    };
    if (profile == FabVendorProfile::Jlcpcb)
        writeRow({"Designator", "Mid X", "Mid Y", "Layer", "Rotation"});
    else
        writeRow({"Ref", "Val", "Package", "PosX", "PosY", "Rot", "Side"});

    for (const FabComponentInput* c : filtered)
    {
        const std::string layerLow = ToLowerAscii(TrimAscii(c->layer));
        const bool is_back = (layerLow == "b.cu") || (layerLow == "bottom");
        const double mid_x = c->x_mm;
        const double mid_y = -c->y_mm;
        const double rot   = (profile == FabVendorProfile::Jlcpcb)
                                 ? ComputeJlcpcbCplRotationDeg(c->footprint, c->lcsc_part, c->rotation_deg, is_back)
                                 : NormalizeAngleDeg(is_back ? (180.0 - c->rotation_deg) : c->rotation_deg);

        if (profile == FabVendorProfile::Jlcpcb)
        {
            // These values are generated numbers. Escaping the "mm" suffix as
            // user text would turn a negative Y coordinate into '-25.4000mm.
            oss << EscapeCsvCell(TrimAscii(c->ref)) << sep << FormatFixed(mid_x, 4) << "mm"
                << sep << FormatFixed(mid_y, 4) << "mm" << sep << (is_back ? "Bottom" : "Top")
                << sep << FormatFixed(rot, 1) << '\n';
        }
        else
        {
            writeRow({TrimAscii(c->ref), TrimAscii(c->value), StripFootprintLibraryPrefix(c->footprint),
                      FormatFixed(mid_x, 4), FormatFixed(mid_y, 4), FormatFixed(rot, 1),
                      is_back ? "bottom" : "top"});
        }
    }
    return oss.str();
}

std::string FormatCplCsvUtf8Bom(const std::vector<FabComponentInput>& comps, FabVendorProfile profile,
                                bool smdOnly, bool excludeDnp)
{
    return FormatCpl(comps, profile, smdOnly, excludeDnp, ',');
}

std::string FormatCplTxt(const std::vector<FabComponentInput>& comps, FabVendorProfile profile,
                         bool smdOnly, bool excludeDnp)
{
    return FormatCpl(comps, profile, smdOnly, excludeDnp, '\t');
}

std::uint32_t ComputeCrc32(std::string_view data) noexcept
{
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const unsigned char b : data)
    {
        crc ^= static_cast<std::uint32_t>(b);
        for (int k = 0; k < 8; ++k)
        {
            const std::uint32_t mask = (crc & 1U) ? 0xEDB88320U : 0U;
            crc = (crc >> 1) ^ mask;
        }
    }
    return ~crc;
}

bool WriteZipArchive(
    const std::filesystem::path& zip_path,
    const std::vector<std::pair<std::string, std::string>>& files,
    std::string* out_err)
{
    if (files.empty())
    {
        if (out_err)
        {
            *out_err = "没有可打包的制造输出文件。";
        }
        return false;
    }

    struct CdEntry
    {
        std::string   name;
        std::uint32_t crc32 = 0;
        std::uint32_t size = 0;
        std::uint32_t local_offset = 0;
    };

    static constexpr std::uint16_t kDosTime = 0x6000U;  // 12:00:00
    static constexpr std::uint16_t kDosDate = static_cast<std::uint16_t>(((2026U - 1980U) << 9) | (12U << 5) | 11U);
    static constexpr std::uint16_t kUtf8Flag = 0x0800U;

    std::string out;
    std::vector<CdEntry> cd_entries;
    cd_entries.reserve(files.size());

    for (const auto& [raw_name, bytes] : files)
    {
        if (bytes.size() > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)()))
        {
            if (out_err)
            {
                *out_err = "单个 Gerber/制造文件体积超出 4GB PKZIP 限制: " + raw_name;
            }
            return false;
        }
        std::string norm_name = raw_name;
        std::replace(norm_name.begin(), norm_name.end(), '\\', '/');
        while (!norm_name.empty() && norm_name.front() == '/')
        {
            norm_name.erase(norm_name.begin());
        }
        bool unsafe_entry = norm_name.empty() ||
                            norm_name.size() > static_cast<std::size_t>((std::numeric_limits<std::uint16_t>::max)()) ||
                            norm_name.find(':') != std::string::npos ||
                            norm_name.find("..") != std::string::npos;
        if (!unsafe_entry)
        {
            for (unsigned char ch : norm_name)
            {
                if (ch < 0x20 || ch == 0x7F)
                {
                    unsafe_entry = true;
                    break;
                }
            }
        }
        if (unsafe_entry)
        {
            continue;
        }

        const std::uint32_t local_off = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc       = ComputeCrc32(bytes);
        const std::uint32_t sz        = static_cast<std::uint32_t>(bytes.size());
        const std::uint16_t name_len  = static_cast<std::uint16_t>(norm_name.size());

        // Local file header (30 bytes)
        AppendLe32(out, 0x04034B50U);
        AppendLe16(out, 20U);
        AppendLe16(out, kUtf8Flag);
        AppendLe16(out, 0U);  // STORE
        AppendLe16(out, kDosTime);
        AppendLe16(out, kDosDate);
        AppendLe32(out, crc);
        AppendLe32(out, sz);
        AppendLe32(out, sz);
        AppendLe16(out, name_len);
        AppendLe16(out, 0U);
        out.append(norm_name);
        out.append(bytes);

        cd_entries.push_back({std::move(norm_name), crc, sz, local_off});
    }

    if (cd_entries.empty())
    {
        if (out_err)
        {
            *out_err = "没有有效的压缩包条目。";
        }
        return false;
    }

    const std::uint32_t cd_offset = static_cast<std::uint32_t>(out.size());
    for (const auto& entry : cd_entries)
    {
        const std::uint16_t name_len = static_cast<std::uint16_t>(entry.name.size());
        AppendLe32(out, 0x02014B50U);
        AppendLe16(out, 20U);
        AppendLe16(out, 20U);
        AppendLe16(out, kUtf8Flag);
        AppendLe16(out, 0U);
        AppendLe16(out, kDosTime);
        AppendLe16(out, kDosDate);
        AppendLe32(out, entry.crc32);
        AppendLe32(out, entry.size);
        AppendLe32(out, entry.size);
        AppendLe16(out, name_len);
        AppendLe16(out, 0U);
        AppendLe16(out, 0U);
        AppendLe16(out, 0U);
        AppendLe16(out, 0U);
        AppendLe32(out, 0U);
        AppendLe32(out, entry.local_offset);
        out.append(entry.name);
    }

    const std::uint32_t cd_size = static_cast<std::uint32_t>(out.size()) - cd_offset;
    const std::uint16_t count16 = static_cast<std::uint16_t>(
        (std::min<std::size_t>)(cd_entries.size(), (std::numeric_limits<std::uint16_t>::max)()));
    AppendLe32(out, 0x06054B50U);
    AppendLe16(out, 0U);
    AppendLe16(out, 0U);
    AppendLe16(out, count16);
    AppendLe16(out, count16);
    AppendLe32(out, cd_size);
    AppendLe32(out, cd_offset);
    AppendLe16(out, 0U);

    std::error_code ec;
    if (zip_path.has_parent_path())
    {
        std::filesystem::create_directories(zip_path.parent_path(), ec);
    }
    std::ofstream ofs(zip_path, std::ios::binary | std::ios::trunc);
    if (!ofs)
    {
        if (out_err)
        {
            *out_err = "无法创建 ZIP 输出文件: " + zip_path.string();
        }
        return false;
    }
    ofs.write(out.data(), static_cast<std::streamsize>(out.size()));
    ofs.close();
    if (!ofs.good())
    {
        if (out_err)
        {
            *out_err = "写入 ZIP 文件失败: " + zip_path.string();
        }
        return false;
    }
    // Validate the actual bytes without allocating a second copy of the archive.
    std::ifstream input(zip_path, std::ios::binary);
    std::array<char, 32768> block;
    for (std::size_t pos = 0; pos < out.size();)
    {
        const auto length = (std::min)(block.size(), out.size() - pos);
        if (!input.read(block.data(), static_cast<std::streamsize>(length)) ||
            out.compare(pos, length, block.data(), length) != 0)
        {
            if (out_err) *out_err = "ZIP 文件回读校验失败。";
            return false;
        }
        pos += length;
    }
    if (input.peek() != std::char_traits<char>::eof() || input.bad())
    {
        if (out_err) *out_err = "ZIP 文件长度校验失败。";
        return false;
    }
    return true;
}

}  // namespace lixteen::fab
