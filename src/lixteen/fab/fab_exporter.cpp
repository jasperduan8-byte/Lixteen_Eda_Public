#include "lixteen/fab/fab_exporter.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/library/parts_database.h"
#include "lixteen/pcb/component_dnp_policy.h"
#include "lixteen/util/csv.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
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
        const std::string ref = TrimAscii(c.ref);
        if (ref.empty() || ref.front() == '#' || c.exclude_from_bom)
        {
            continue;
        }
        if (exclude_dnp && lixteen::pcb::ShouldExcludeFromBomOrPos(c.dnp, c.exclude_from_bom, c.value))
        {
            continue;
        }
        if (IsMechanicalNonBomFootprint(c.footprint))
        {
            continue;
        }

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

std::string FormatBomCsvUtf8Bom(
    const std::vector<FabBomGroupRow>& rows,
    FabVendorProfile profile)
{
    std::ostringstream oss;
    oss << "\xEF\xBB\xBF";
    bool includeCommercialCols = false;
    if (profile != FabVendorProfile::Jlcpcb)
    {
        for (const auto& row : rows)
        {
            if (row.unit_price_cny > 0.0 || row.lcsc_stock >= 0 ||
                !row.datasheet_url.empty() || !row.purchase_url.empty())
            {
                includeCommercialCols = true;
                break;
            }
        }
    }

    if (profile == FabVendorProfile::Jlcpcb)
    {
        oss << "Comment,Designator,Footprint,LCSC Part #,Quantity\n";
    }
    else if (includeCommercialCols)
    {
        oss << "Reference,Quantity,Value,Footprint,MPN,LCSC,Manufacturer,Specs,UnitPrice(CNY),Stock,Datasheet,PurchaseLink\n";
    }
    else
    {
        oss << "Reference,Quantity,Value,Footprint,MPN,LCSC,Manufacturer,Specs\n";
    }

    for (const auto& row : rows)
    {
        std::string desig;
        for (std::size_t i = 0; i < row.designators.size(); ++i)
        {
            if (i > 0)
            {
                desig += (profile == FabVendorProfile::Jlcpcb) ? "," : ", ";
            }
            desig += row.designators[i];
        }

        if (profile == FabVendorProfile::Jlcpcb)
        {
            oss << EscapeCsvCell(row.value) << ','
                << EscapeCsvCell(desig) << ','
                << EscapeCsvCell(row.footprint_display) << ','
                << EscapeCsvCell(row.lcsc_part) << ','
                << row.quantity << '\n';
        }
        else
        {
            oss << EscapeCsvCell(desig) << ','
                << row.quantity << ','
                << EscapeCsvCell(row.value) << ','
                << EscapeCsvCell(row.footprint_display) << ','
                << EscapeCsvCell(row.mpn) << ','
                << EscapeCsvCell(row.lcsc_part) << ','
                << EscapeCsvCell(row.manufacturer) << ','
                << EscapeCsvCell(row.specs);
            if (includeCommercialCols)
            {
                oss << ',' << (row.unit_price_cny > 0.0 ? FormatFixed(row.unit_price_cny, 4) : std::string())
                    << ',' << (row.lcsc_stock >= 0 ? std::to_string(row.lcsc_stock) : std::string())
                    << ',' << EscapeCsvCell(row.datasheet_url)
                    << ',' << EscapeCsvCell(row.purchase_url);
            }
            oss << '\n';
        }
    }
    return oss.str();
}

int EnrichBomInputsFromDatabase(
    std::vector<FabComponentInput>& comps,
    const lixteen::library::PartsDatabase& db,
    bool normalize_footprint_code)
{
    int enriched = 0;
    for (auto& c : comps)
    {
        const std::string ref = TrimAscii(c.ref);
        if (ref.empty() || ref.front() == '#' ||
            lixteen::pcb::ShouldExcludeFromBomOrPos(c.dnp, c.exclude_from_bom, c.value))
        {
            continue;
        }
        if (IsMechanicalNonBomFootprint(c.footprint))
        {
            continue;
        }

        const auto* matched = db.MatchBestPart(ref, c.value, c.footprint, c.lcsc_part, c.mpn);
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
            continue;
        }

        bool changed = false;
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
    return enriched;
}

std::string FormatCplCsvUtf8Bom(
    const std::vector<FabComponentInput>& comps,
    FabVendorProfile profile,
    bool smd_only,
    bool exclude_dnp)
{
    std::vector<const FabComponentInput*> filtered;
    filtered.reserve(comps.size());
    for (const auto& c : comps)
    {
        const std::string ref = TrimAscii(c.ref);
        if (ref.empty() || ref.front() == '#' || c.exclude_from_pos)
        {
            continue;
        }
        if (exclude_dnp && lixteen::pcb::ShouldExcludeFromBomOrPos(c.dnp, c.exclude_from_bom, c.value))
        {
            continue;
        }
        if (IsMechanicalNonBomFootprint(c.footprint))
        {
            continue;
        }
        if (smd_only && (!c.is_smd || c.is_tht))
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
    if (profile == FabVendorProfile::Jlcpcb)
    {
        oss << "Designator,Mid X,Mid Y,Layer,Rotation\n";
    }
    else
    {
        oss << "Ref,Val,Package,PosX,PosY,Rot,Side\n";
    }

    for (const FabComponentInput* c : filtered)
    {
        const bool is_back = (ToLowerAscii(c->layer) == "b.cu") || (ToLowerAscii(c->layer) == "bottom");
        const double mid_x = c->x_mm;
        const double mid_y = -c->y_mm;
        const double rot   = NormalizeAngleDeg(c->rotation_deg);

        if (profile == FabVendorProfile::Jlcpcb)
        {
            oss << EscapeCsvCell(TrimAscii(c->ref)) << ','
                << FormatFixed(mid_x, 4) << "mm,"
                << FormatFixed(mid_y, 4) << "mm,"
                << (is_back ? "Bottom" : "Top") << ','
                << FormatFixed(rot, 1) << '\n';
        }
        else
        {
            const std::string pkg = StripFootprintLibraryPrefix(c->footprint);
            oss << EscapeCsvCell(TrimAscii(c->ref)) << ','
                << EscapeCsvCell(TrimAscii(c->value)) << ','
                << EscapeCsvCell(pkg) << ','
                << FormatFixed(mid_x, 4) << ','
                << FormatFixed(mid_y, 4) << ','
                << FormatFixed(rot, 1) << ','
                << (is_back ? "bottom" : "top") << '\n';
        }
    }
    return oss.str();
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
    ofs.flush();
    if (!ofs.good())
    {
        if (out_err)
        {
            *out_err = "写入 ZIP 文件失败: " + zip_path.string();
        }
        return false;
    }
    return true;
}

}  // namespace lixteen::fab
