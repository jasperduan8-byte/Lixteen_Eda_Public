#include "library/parts_database_internal.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/csv.h"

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

#if defined(LIXTEEN_HAS_SQLITE3)
#include <sqlite3.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{
using namespace lixteen::library::db_detail;

namespace
{
std::vector<std::string> SplitSearchTokens(std::string_view query)
{
    std::vector<std::string> tokens;
    std::string              cur;
    for (const char ch : query)
    {
        if (std::isspace(static_cast<unsigned char>(ch)))
        {
            if (!cur.empty())
            {
                tokens.push_back(ToLowerAscii(cur));
                cur.clear();
            }
        }
        else
        {
            cur.push_back(ch);
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(ToLowerAscii(cur));
    }
    return tokens;
}

bool ContainsAllTokens(const std::string& haystackLower, const std::vector<std::string>& tokens)
{
    for (const auto& tok : tokens)
    {
        if (haystackLower.find(tok) == std::string::npos)
        {
            return false;
        }
    }
    return true;
}

}  // namespace

std::vector<SymbolRecord> PartsDatabase::QuerySymbols(const SymbolFilterQuery& q) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return querySymbolsLocked(q);
}

std::vector<SymbolRecord> PartsDatabase::querySymbolsLocked(const SymbolFilterQuery& q) const
{
    const auto tokens = SplitSearchTokens(q.search_query);
    const std::string qCatLow = ToLowerAscii(TrimAscii(q.category));
    const std::string qSrcLow = ToLowerAscii(TrimAscii(q.source_kind));
    const std::string qVerLow = ToLowerAscii(TrimAscii(q.verify_status));
    const std::string qSort   = ToLowerAscii(TrimAscii(q.sort_mode));

    std::vector<SymbolRecord> out;
    out.reserve(m_symbols.size());
    for (const auto& s : m_symbols)
    {
        if (!qCatLow.empty())
        {
            if (qCatLow == "user")
            {
                if (s.source_kind == "builtin") continue;
            }
            else
            {
                const std::string sCat = ToLowerAscii(s.category);
                bool match = (sCat == qCatLow);
                if (!match && qCatLow == "connector" &&
                    (sCat == "connector_mech" || sCat == "crystal_clock" || sCat == "switch_relay" ||
                     sCat == "rf_antenna" || sCat == "motor_audio"))
                {
                    match = true;
                }
                if (!match && qCatLow == "passive" && (sCat == "resistor" || sCat == "capacitor" || sCat == "inductor")) match = true;
                if (!match) continue;
            }
        }
        if (!qSrcLow.empty() && ToLowerAscii(s.source_kind) != qSrcLow) continue;
        if (!qVerLow.empty() && ToLowerAscii(s.verify_status.empty() ? "verified" : s.verify_status) != qVerLow) continue;
        if (q.multi_unit_only && s.unit_count <= 1) continue;
        if (!tokens.empty())
        {
            const std::string hay = ToLowerAscii(
                s.symbol_id + " " + s.lib_nick + " " + s.symbol_name + " " + s.display_name + " " +
                s.category + " " + s.archetype + " " + s.reference_prefix + " " +
                s.default_footprint_id + " " + s.description + " " + s.keywords);
            if (!ContainsAllTokens(hay, tokens)) continue;
        }
        out.push_back(s);
    }

    if (qSort == "recent")
    {
        std::stable_sort(out.begin(), out.end(), [](const SymbolRecord& a, const SymbolRecord& b) {
            if (a.updated_at_epoch != b.updated_at_epoch) return a.updated_at_epoch > b.updated_at_epoch;
            return a.symbol_name < b.symbol_name;
        });
    }
    else if (qSort == "pins_asc")
    {
        std::stable_sort(out.begin(), out.end(), [](const SymbolRecord& a, const SymbolRecord& b) {
            if (a.pin_count != b.pin_count) return a.pin_count < b.pin_count;
            return a.symbol_name < b.symbol_name;
        });
    }
    return out;
}

const SymbolRecord* PartsDatabase::FindSymbol(std::string_view symbol_id_or_name) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findSymbolLocked(symbol_id_or_name);
}

const SymbolRecord* PartsDatabase::findSymbolLocked(std::string_view symbol_id_or_name) const
{
    const std::string q = TrimAscii(symbol_id_or_name);
    if (q.empty()) return nullptr;
    const std::string qLow  = ToLowerAscii(q);
    const std::string qItem = ToLowerAscii(StripLibPrefix(q));
    for (const auto& s : m_symbols)
    {
        if (ToLowerAscii(s.symbol_id) == qLow) return &s;
    }
    for (const auto& s : m_symbols)
    {
        if (ToLowerAscii(s.symbol_name) == qItem) return &s;
    }
    return nullptr;
}

std::vector<PartRecord> PartsDatabase::FindPartsForSymbol(std::string_view symbol_id_or_name) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    PartFilterQuery q;
    q.symbol_lib_id = std::string(symbol_id_or_name);
    return queryPartsLocked(q);
}

int PartsDatabase::CountPartsUsingSymbol(std::string_view symbol_id_or_name) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string qLow  = ToLowerAscii(TrimAscii(symbol_id_or_name));
    const std::string qItem = ToLowerAscii(StripLibPrefix(qLow));
    if (qItem.empty()) return 0;
    int cnt = 0;
    for (const auto& p : m_parts)
    {
        const std::string pLow  = ToLowerAscii(TrimAscii(p.symbol_lib_id));
        const std::string pItem = ToLowerAscii(StripLibPrefix(pLow));
        if (pLow == qLow || pItem == qItem) ++cnt;
    }
    return cnt;
}

int PartsDatabase::CountPartsUsingFootprint(std::string_view footprint_id_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const FootprintRecord* fp = findFootprintLocked(footprint_id_or_code);
    const std::string target  = fp ? fp->footprint_id : std::string(footprint_id_or_code);
    const std::string qFpBase = ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(target)));
    if (qFpBase.empty()) return 0;
    const std::string qPkg    = NormalizePackageToken(qFpBase);
    int cnt = 0;
    for (const auto& p : m_parts)
    {
        const std::string pFpBase = ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(p.footprint_id)));
        if (pFpBase == qFpBase || (!qPkg.empty() && NormalizePackageToken(p.package_code) == qPkg &&
                                   ToLowerAscii(StripLibPrefix(p.footprint_id)).rfind(qFpBase.substr(0, std::min<size_t>(2, qFpBase.size())), 0) == 0))
        {
            ++cnt;
        }
    }
    return cnt;
}

std::vector<FootprintRecord> PartsDatabase::QueryFootprints(const FootprintFilterQuery& q) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return queryFootprintsLocked(q);
}

std::vector<FootprintRecord> PartsDatabase::queryFootprintsLocked(const FootprintFilterQuery& q) const
{
    const auto tokens = SplitSearchTokens(q.search_query);
    const std::string qVerLow = ToLowerAscii(TrimAscii(q.verify_status));
    const std::string qSort   = ToLowerAscii(TrimAscii(q.sort_mode));
    std::vector<FootprintRecord> out;
    out.reserve(m_footprints.size());

    for (const auto& f : m_footprints)
    {
        if (!q.mount_type.empty() && ToLowerAscii(f.mount_type) != ToLowerAscii(q.mount_type))
        {
            continue;
        }
        if (!q.package_family.empty() &&
            NormalizeFootprintFamilyDb(f.package_family) != NormalizeFootprintFamilyDb(q.package_family))
        {
            continue;
        }
        if (q.exact_pin_count > 0 && f.pin_count != q.exact_pin_count)
        {
            continue;
        }
        if (q.min_pin_count > 0 && f.pin_count < q.min_pin_count)
        {
            continue;
        }
        if (q.max_pin_count > 0 && f.pin_count > q.max_pin_count)
        {
            continue;
        }
        if (q.pitch_mm > 0.05 && std::abs(f.pitch_mm - q.pitch_mm) > 0.04)
        {
            continue;
        }
        if (q.max_height_mm > 0.0 && (f.body_z_mm <= 0.0 || f.body_z_mm > q.max_height_mm + 1e-4))
        {
            continue;
        }
        if (q.global_only && ToLowerAscii(f.source_kind) == "project")
        {
            continue;
        }
        if (!q.source_kind.empty() && ToLowerAscii(f.source_kind) != ToLowerAscii(q.source_kind))
        {
            continue;
        }
        if (!qVerLow.empty() && ToLowerAscii(f.verify_status.empty() ? "verified" : f.verify_status) != qVerLow)
        {
            continue;
        }
        const std::string qDens = ToLowerAscii(TrimAscii(q.density_tier));
        const std::string fDens = ToLowerAscii(f.density_tier.empty() ? ExtractFootprintDensityTier(f.footprint_id) : f.density_tier);
        if (qDens.empty())
        {
            // Default listing shows standard (N) footprints to avoid doubling every row; pass "ALL" or "HD" to inspect high-density variants
            if (fDens != "n" && q.search_query.find("hd") == std::string::npos && q.search_query.find("HD") == std::string::npos)
            {
                continue;
            }
        }
        else if (qDens != "all" && fDens != qDens)
        {
            continue;
        }
        if (q.has_3d_only && f.model_3d_path.empty() && f.source_kind != "builtin")
        {
            continue;
        }
        if (!tokens.empty())
        {
            const std::string hay = ToLowerAscii(
                f.footprint_id + " " + f.standard_code + " " + f.display_name + " " +
                f.package_family + " " + f.mount_type + " " + f.keywords + " " +
                f.description + " " + f.kicad_fpid + " " + f.density_tier + " " + f.aliases_json);
            if (!ContainsAllTokens(hay, tokens))
            {
                continue;
            }
        }
        out.push_back(f);
    }

    if (qSort == "recent")
    {
        std::stable_sort(out.begin(), out.end(), [](const FootprintRecord& a, const FootprintRecord& b) {
            if (a.updated_at_epoch != b.updated_at_epoch) return a.updated_at_epoch > b.updated_at_epoch;
            return a.footprint_id < b.footprint_id;
        });
    }
    else if (qSort == "pins_asc")
    {
        std::stable_sort(out.begin(), out.end(), [](const FootprintRecord& a, const FootprintRecord& b) {
            if (a.pin_count != b.pin_count) return a.pin_count < b.pin_count;
            return a.footprint_id < b.footprint_id;
        });
    }
    else if (qSort == "height_asc")
    {
        std::stable_sort(out.begin(), out.end(), [](const FootprintRecord& a, const FootprintRecord& b) {
            const double ha = (a.body_z_mm > 0.0) ? a.body_z_mm : 1e9;
            const double hb = (b.body_z_mm > 0.0) ? b.body_z_mm : 1e9;
            if (std::abs(ha - hb) > 1e-4) return ha < hb;
            return a.footprint_id < b.footprint_id;
        });
    }
    return out;
}

std::vector<PartRecord> PartsDatabase::QueryParts(const PartFilterQuery& q) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return queryPartsLocked(q);
}

bool PartsDatabase::partMatchesCategoryTreeLocked(const PartRecord& p, std::string_view cat_code_lower) const
{
    if (cat_code_lower.empty()) return true;
    const std::string pCat = ToLowerAscii(p.category);
    const std::string pSub = ToLowerAscii(p.subcategory);
    if (pCat == cat_code_lower || pSub == cat_code_lower) return true;
    const std::string prefix = std::string(cat_code_lower) + "/";
    if (pCat.rfind(prefix, 0) == 0 || pSub.rfind(prefix, 0) == 0) return true;

    // Also match any descendant category in `m_categories` whose parent_code == cat_code_lower
    for (const auto& c : m_categories)
    {
        if (ToLowerAscii(c.parent_code) == cat_code_lower)
        {
            const std::string cLow = ToLowerAscii(c.code);
            if (pCat == cLow || pSub == cLow) return true;
        }
    }

    // Backward compatibility with legacy category filters
    if (cat_code_lower == "basic")
        return (pCat == "resistor" || pCat == "capacitor" || pCat == "inductor");
    if (cat_code_lower == "mos_bjt" || cat_code_lower == "diode_protection")
        return (pCat == "discrete");
    if (cat_code_lower == "connector")
        return (pCat == "connector_mech");
    if (cat_code_lower == "crystal_osc" || cat_code_lower == "crystal")
        return (pCat == "crystal_clock");
    return false;
}

std::vector<PartRecord> PartsDatabase::queryPartsLocked(const PartFilterQuery& q) const
{
    const auto tokens         = SplitSearchTokens(q.search_query);
    const std::string pkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(q.package_code));
    const std::string qCatLow = ToLowerAscii(TrimAscii(q.category));
    const std::string qTagLow = ToLowerAscii(TrimAscii(q.spec_tag));
    const std::string qVerLow = ToLowerAscii(TrimAscii(q.verify_status));
    const std::string qSrcLow = ToLowerAscii(TrimAscii(q.sync_source));
    const std::string qVinLow = ToLowerAscii(TrimAscii(q.vin_filter));
    const std::string qVoutLow = ToLowerAscii(TrimAscii(q.vout_filter));
    const std::string qSort   = ToLowerAscii(TrimAscii(q.sort_mode));

    auto vinRangeCoversFilter = [](const std::string& vinRange, const std::string& filterLow) -> bool
    {
        if (filterLow.empty()) return true;
        const std::string vrLow = ToLowerAscii(vinRange);
        if (vrLow.empty()) return false;
        if (vrLow.find(filterLow) != std::string::npos) return true;

        // Parse numeric rail target like "5v", "12v", "24v", "36v" and test against "4.5~17v"
        char* endPtr = nullptr;
        const double targetV = std::strtod(filterLow.c_str(), &endPtr);
        if (!endPtr || endPtr == filterLow.c_str() || targetV <= 0.0) return false;

        double vMin = 0.0, vMax = 0.0;
        char* p1 = nullptr;
        vMin = std::strtod(vrLow.c_str(), &p1);
        if (!p1 || p1 == vrLow.c_str()) return false;
        while (*p1 && (*p1 == '~' || *p1 == '-' || *p1 == ' ' || *p1 == 'v')) ++p1;
        char* p2 = nullptr;
        vMax = std::strtod(p1, &p2);
        if (!p2 || p2 == p1) vMax = vMin;
        return (vMin <= targetV + 0.05 && targetV <= vMax + 0.05);
    };

    // Pre-index alternate vendor searchable strings per part_id when search query is non-empty
    std::map<std::string, std::string> altSearchByPart;
    if (!tokens.empty() && !m_alternates.empty())
    {
        for (const auto& a : m_alternates)
        {
            std::string& buf = altSearchByPart[ToLowerAscii(a.part_id)];
            buf += " " + a.manufacturer + " " + a.mpn + " " + a.lcsc_part;
        }
    }

    struct ScoredPart
    {
        int         score = 0;
        std::size_t idx   = 0;
    };
    std::vector<ScoredPart> scored;
    scored.reserve(m_parts.size());

    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        const auto& p = m_parts[i];
        if (!qCatLow.empty() && !partMatchesCategoryTreeLocked(p, qCatLow)) continue;
        if (!q.symbol_lib_id.empty())
        {
            const std::string qSymLow  = ToLowerAscii(TrimAscii(q.symbol_lib_id));
            const std::string qSymItem = ToLowerAscii(StripLibPrefix(qSymLow));
            const std::string pSymLow  = ToLowerAscii(TrimAscii(p.symbol_lib_id));
            const std::string pSymItem = ToLowerAscii(StripLibPrefix(pSymLow));
            if (pSymLow != qSymLow && pSymItem != qSymItem)
            {
                continue;
            }
        }
        if (!q.footprint_id.empty())
        {
            const std::string qFpBase = ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(q.footprint_id)));
            const std::string pFpBase = ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(p.footprint_id)));
            if (pFpBase != qFpBase &&
                NormalizePackageToken(p.package_code) != NormalizePackageToken(qFpBase))
            {
                continue;
            }
        }
        if (!pkgNorm.empty())
        {
            const std::string qPkgRawLow = ToLowerAscii(TrimAscii(q.package_code));
            const bool rawMatch = (!qPkgRawLow.empty() &&
                                   (ToLowerAscii(p.package_code) == qPkgRawLow ||
                                    ToLowerAscii(StripLibPrefix(p.footprint_id)) == qPkgRawLow));
            const bool normMatch = (NormalizePackageToken(p.package_code) == pkgNorm ||
                                    NormalizePackageToken(p.footprint_id) == pkgNorm);
            if (!rawMatch && !normMatch)
            {
                continue;
            }
        }
        if (q.jlcpcb_basic_only && ToLowerAscii(p.jlcpcb_class) != "basic")
        {
            continue;
        }
        if (q.favorites_only && !p.is_favorite)
        {
            continue;
        }
        if (q.favorites_or_custom_only && !p.is_favorite && !p.is_user_custom)
        {
            continue;
        }
        // Category-specific numeric & attribute filters
        if (q.min_voltage_v > 0.0 && p.voltage_rating_v + 1e-6 < q.min_voltage_v) continue;
        if (q.exact_voltage_v > 0.0)
        {
            const double tolV = std::max(0.15, q.exact_voltage_v * 0.05);
            if (p.voltage_rating_v <= 0.0 || std::abs(p.voltage_rating_v - q.exact_voltage_v) > tolV)
            {
                continue;
            }
        }
        if (!q.primary_value_filter.empty())
        {
            const std::string qValRaw  = TrimAscii(q.primary_value_filter);
            const std::string qValLow  = ToLowerAscii(qValRaw);
            const std::string qValNorm = NormalizeComponentValueToken(qValRaw);
            const std::string pValNorm = NormalizeComponentValueToken(p.value);
            const std::string pValLow  = ToLowerAscii(TrimAscii(p.value));
            const bool        exactPassive = (!qValNorm.empty() && !pValNorm.empty() && pValNorm == qValNorm);
            bool              matchedVal   = exactPassive || (!qValLow.empty() && pValLow == qValLow);
            if (!matchedVal && ParsePhysicalValueSortKey(qValRaw) >= 1e29)
            {
                // Non-numeric IC/model value (e.g. "AMS1117", "STM32F103", "AO3400") -> substring match
                const std::string hay = ToLowerAscii(p.value + " " + p.mpn + " " + p.title);
                matchedVal            = (hay.find(qValLow) != std::string::npos);
            }
            if (!matchedVal) continue;
        }
        if (q.min_current_a > 0.0 && p.current_rating_a + 1e-6 < q.min_current_a) continue;
        if (q.max_dcr_or_rds_mohm > 0.0 && (p.dcr_or_rds_mohm <= 0.0 || p.dcr_or_rds_mohm > q.max_dcr_or_rds_mohm + 1e-6)) continue;
        if (q.min_efficiency_pct > 0.0 && p.efficiency_pct + 1e-6 < q.min_efficiency_pct) continue;
        if (q.max_tolerance_pct > 0.0 && (p.tolerance_pct <= 0.0 || p.tolerance_pct > q.max_tolerance_pct + 1e-6)) continue;
        if (q.min_temp_max_c > 0 && p.temp_max_c < q.min_temp_max_c) continue;
        if (q.max_height_mm > 0.0 && (p.height_mm <= 0.0 || p.height_mm > q.max_height_mm + 1e-4)) continue;
        if (!qVinLow.empty() && !vinRangeCoversFilter(p.vin_range, qVinLow)) continue;
        if (!qVoutLow.empty())
        {
            const std::string voLow = ToLowerAscii(p.vout_range + " " + p.specs);
            if (qVoutLow == "\xE5\x8F\xAF\xE8\xB0\x83" || qVoutLow == "adj")
            {
                if (voLow.find('~') == std::string::npos && voLow.find("adj") == std::string::npos) continue;
            }
            else if (voLow.find(qVoutLow) == std::string::npos)
            {
                continue;
            }
        }
        if (q.max_ripple_mv > 0.0 && (p.ripple_mv <= 0.0 || p.ripple_mv > q.max_ripple_mv + 1e-4)) continue;
        if (!qVerLow.empty() && ToLowerAscii(p.verify_status.empty() ? "verified" : p.verify_status) != qVerLow) continue;
        if (!qSrcLow.empty() && ToLowerAscii(p.sync_source.empty() ? "builtin" : p.sync_source) != qSrcLow) continue;
        if (!qTagLow.empty())
        {
            const std::string pTagHay = ToLowerAscii(p.spec_tag + " " + p.specs + " " + p.params_json + " " + p.subcategory);
            if (pTagHay.find(qTagLow) == std::string::npos) continue;
        }
        if (q.in_stock_only && p.lcsc_stock == 0) continue;

        if (!q.extra_facet_filters.empty())
        {
            nlohmann::json exObj = nlohmann::json::object();
            if (!p.extra_specs_json.empty())
            {
                auto parsed = nlohmann::json::parse(p.extra_specs_json, nullptr, false);
                if (parsed.is_object()) exObj = std::move(parsed);
            }
            if (!p.params_json.empty())
            {
                auto parsed = nlohmann::json::parse(p.params_json, nullptr, false);
                if (parsed.is_object())
                {
                    for (auto it = parsed.begin(); it != parsed.end(); ++it)
                        if (!exObj.contains(it.key())) exObj[it.key()] = it.value();
                }
            }
            bool extraOk = true;
            for (const auto& [fk, fv] : q.extra_facet_filters)
            {
                if (fk.empty() || fv.empty()) continue;
                const auto it = exObj.find(fk);
                if (it == exObj.end()) { extraOk = false; break; }
                const std::string actual = it->is_string() ? it->get<std::string>() : it->dump();
                if (ToLowerAscii(actual).find(ToLowerAscii(fv)) == std::string::npos)
                {
                    extraOk = false;
                    break;
                }
            }
            if (!extraOk) continue;
        }

        int rank = 0;
        if (!tokens.empty())
        {
            std::string hay = ToLowerAscii(
                p.part_id + " " + p.title + " " + p.symbol_lib_id + " " + p.value + " " +
                p.footprint_id + " " + p.package_code + " " + p.mpn + " " + p.manufacturer + " " +
                p.lcsc_part + " " + p.specs + " " + p.keywords + " " + p.spec_tag + " " +
                p.params_json + " " + p.vin_range + " " + p.vout_range + " " + p.extra_specs_json);
            if (auto ait = altSearchByPart.find(ToLowerAscii(p.part_id)); ait != altSearchByPart.end())
            {
                hay += ToLowerAscii(ait->second);
            }
            const std::string valNorm = NormalizeComponentValueToken(p.value);
            if (!valNorm.empty()) hay += " " + valNorm;

            bool allMatched = true;
            for (const auto& tok : tokens)
            {
                if (hay.find(tok) != std::string::npos) continue;
                const std::string tokNorm = NormalizeComponentValueToken(tok);
                if (!tokNorm.empty() && tokNorm != tok && hay.find(tokNorm) != std::string::npos) continue;
                allMatched = false;
                break;
            }
            if (!allMatched) continue;

            const std::string qFull     = ToLowerAscii(TrimAscii(q.search_query));
            const std::string qFullNorm = NormalizeComponentValueToken(qFull);
            if (ToLowerAscii(p.lcsc_part) == qFull || ToLowerAscii(p.mpn) == qFull) rank += 200;
            else if (ToLowerAscii(p.value) == qFull || (!qFullNorm.empty() && valNorm == qFullNorm)) rank += 120;
        }
        if (p.is_favorite) rank += 30;
        if (p.is_user_custom) rank += 15;
        if (ToLowerAscii(p.jlcpcb_class) == "basic") rank += 10;
        if (p.lcsc_stock > 0) rank += 5;

        scored.push_back({rank, i});
    }

    if (qSort == "recent")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            const auto& pa = m_parts[a.idx];
            const auto& pb = m_parts[b.idx];
            if (pa.updated_at_epoch != pb.updated_at_epoch) return pa.updated_at_epoch > pb.updated_at_epoch;
            return a.score > b.score;
        });
    }
    else if (qSort == "height_asc")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            const double ha = (m_parts[a.idx].height_mm > 0.0) ? m_parts[a.idx].height_mm : 1e9;
            const double hb = (m_parts[b.idx].height_mm > 0.0) ? m_parts[b.idx].height_mm : 1e9;
            if (std::abs(ha - hb) > 1e-4) return ha < hb;
            return m_parts[a.idx].part_id < m_parts[b.idx].part_id;
        });
    }
    else if (qSort == "value_asc")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            const double va = ParsePhysicalValueSortKey(m_parts[a.idx].value);
            const double vb = ParsePhysicalValueSortKey(m_parts[b.idx].value);
            if (std::abs(va - vb) > 1e-18) return va < vb;
            return m_parts[a.idx].value < m_parts[b.idx].value;
        });
    }
    else if (qSort == "stock_desc")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            if (m_parts[a.idx].lcsc_stock != m_parts[b.idx].lcsc_stock)
                return m_parts[a.idx].lcsc_stock > m_parts[b.idx].lcsc_stock;
            return m_parts[a.idx].part_id < m_parts[b.idx].part_id;
        });
    }
    else if (!tokens.empty())
    {
        std::stable_sort(scored.begin(), scored.end(),
                         [](const ScoredPart& a, const ScoredPart& b) { return a.score > b.score; });
    }

    std::vector<PartRecord> out;
    out.reserve(scored.size());
    for (const auto& sp : scored)
    {
        out.push_back(m_parts[sp.idx]);
    }
    return out;
}

std::vector<PartRecord> PartsDatabase::FindPartsForFootprint(std::string_view footprint_id_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    PartFilterQuery q;
    const FootprintRecord* fp = findFootprintLocked(footprint_id_or_code);
    if (fp)
    {
        q.footprint_id = fp->footprint_id;
    }
    else
    {
        q.footprint_id = std::string(footprint_id_or_code);
    }
    return queryPartsLocked(q);
}

const FootprintRecord* PartsDatabase::FindFootprint(std::string_view id_or_fpid_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findFootprintLocked(id_or_fpid_or_code);
}

std::optional<FootprintRecord> PartsDatabase::FindFootprintCopy(std::string_view id_or_fpid_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const FootprintRecord* p = findFootprintLocked(id_or_fpid_or_code))
    {
        return *p;
    }
    return std::nullopt;
}

const FootprintRecord* PartsDatabase::findFootprintLocked(std::string_view id_or_fpid_or_code) const
{
    const std::string q    = TrimAscii(id_or_fpid_or_code);
    if (q.empty())
    {
        return nullptr;
    }
    const std::string qLow  = ToLowerAscii(q);
    const std::string qItem = ToLowerAscii(StripLibPrefix(q));
    const std::string qDens = ExtractFootprintDensityTier(q);

    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == qLow || ToLowerAscii(f.kicad_fpid) == qLow)
        {
            return &f;
        }
    }
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == qItem || ToLowerAscii(StripLibPrefix(f.kicad_fpid)) == qItem)
        {
            return &f;
        }
    }
    // Try canonical standardized footprint name mapping (supports KiCad/Altium/EasyEDA aliases)
    const auto stdNorm = NormalizeFootprintNameToLixteenStandard(q);
    const std::string stdFullLow = ToLowerAscii(stdNorm.full_fpid);
    const std::string stdNameLow = ToLowerAscii(stdNorm.fp_name);
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.kicad_fpid) == stdFullLow || ToLowerAscii(f.footprint_id) == stdNameLow)
        {
            return &f;
        }
    }
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.standard_code) == qItem &&
            (qDens == "N" || ToLowerAscii(f.density_tier) == ToLowerAscii(qDens)))
        {
            return &f;
        }
    }
    const std::string qPkg = NormalizePackageToken(StripFootprintDensitySuffix(q));
    for (const auto& f : m_footprints)
    {
        if (!qPkg.empty() && ToLowerAscii(f.standard_code) == qPkg &&
            ToLowerAscii(f.density_tier) == ToLowerAscii(qDens))
        {
            return &f;
        }
    }
    for (const auto& f : m_footprints)
    {
        if (!qPkg.empty() && ToLowerAscii(f.standard_code) == qPkg)
        {
            return &f;
        }
    }
    return nullptr;
}

const FootprintRecord* PartsDatabase::FindFootprintByGeometryFingerprint(std::string_view fingerprint) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findFootprintByGeometryFingerprintLocked(fingerprint);
}

std::optional<FootprintRecord> PartsDatabase::FindFootprintByGeometryFingerprintCopy(std::string_view fingerprint) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const FootprintRecord* p = findFootprintByGeometryFingerprintLocked(fingerprint))
    {
        return *p;
    }
    return std::nullopt;
}

const FootprintRecord* PartsDatabase::findFootprintByGeometryFingerprintLocked(std::string_view fingerprint) const
{
    const std::string q = ToLowerAscii(TrimAscii(fingerprint));
    if (q.empty()) return nullptr;
    for (const auto& f : m_footprints)
    {
        if (f.density_tier == "N" && ToLowerAscii(f.geom_fingerprint) == q) return &f;
    }
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.geom_fingerprint) == q) return &f;
    }
    return nullptr;
}

const PartRecord* PartsDatabase::FindPartByLcscOrMpn(std::string_view lcsc, std::string_view mpn) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findPartByLcscOrMpnLocked(lcsc, mpn);
}

std::optional<PartRecord> PartsDatabase::FindPartByLcscOrMpnCopy(std::string_view lcsc, std::string_view mpn) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const PartRecord* p = findPartByLcscOrMpnLocked(lcsc, mpn))
    {
        return *p;
    }
    return std::nullopt;
}

const PartRecord* PartsDatabase::findPartByLcscOrMpnLocked(std::string_view lcsc, std::string_view mpn) const
{
    const std::string l = ToLowerAscii(TrimAscii(lcsc));
    const std::string m = ToLowerAscii(TrimAscii(mpn));
    if (!l.empty())
    {
        for (const auto& p : m_parts)
        {
            if (ToLowerAscii(TrimAscii(p.lcsc_part)) == l) return &p;
        }
        for (const auto& a : m_alternates)
        {
            if (ToLowerAscii(TrimAscii(a.lcsc_part)) == l)
            {
                if (const PartRecord* p = findPartLocked(a.part_id)) return p;
            }
        }
    }
    if (!m.empty())
    {
        for (const auto& p : m_parts)
        {
            if (ToLowerAscii(TrimAscii(p.mpn)) == m) return &p;
        }
        for (const auto& a : m_alternates)
        {
            if (ToLowerAscii(TrimAscii(a.mpn)) == m)
            {
                if (const PartRecord* p = findPartLocked(a.part_id)) return p;
            }
        }
    }
    return nullptr;
}

const PartRecord* PartsDatabase::FindPart(std::string_view part_id) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findPartLocked(part_id);
}

std::optional<PartRecord> PartsDatabase::FindPartCopy(std::string_view part_id) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const PartRecord* p = findPartLocked(part_id))
    {
        return *p;
    }
    return std::nullopt;
}

const PartRecord* PartsDatabase::findPartLocked(std::string_view part_id) const
{
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    for (const auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == low)
        {
            return &p;
        }
    }
    return nullptr;
}

const PartRecord* PartsDatabase::MatchBestPart(std::string_view ref_or_lib,
                                               std::string_view value,
                                               std::string_view footprint,
                                               std::string_view lcsc,
                                               std::string_view mpn) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return matchBestPartLocked(ref_or_lib, value, footprint, lcsc, mpn);
}

const PartRecord* PartsDatabase::matchBestPartLocked(std::string_view ref_or_lib,
                                                     std::string_view value,
                                                     std::string_view footprint,
                                                     std::string_view lcsc,
                                                     std::string_view mpn) const
{
    const ParsedComponentSpec parsed   = ParseComponentValueAndSpecs(ref_or_lib, value, footprint, "");
    const std::string         valNorm  = !parsed.primary_value_norm.empty()
                                             ? parsed.primary_value_norm
                                             : NormalizeComponentValueToken(value);
    const std::string         pkgNorm  = !parsed.package_code.empty()
                                             ? parsed.package_code
                                             : NormalizePackageToken(StripFootprintDensitySuffix(footprint));
    const std::string         pfx      = ExtractRefPrefix(ref_or_lib);
    const std::string         itemLow  = ToLowerAscii(StripLibPrefix(ref_or_lib));

    const std::string lcscLow = ToLowerAscii(TrimAscii(lcsc));
    const std::string mpnLow  = ToLowerAscii(TrimAscii(mpn));
    if (!lcscLow.empty() || !mpnLow.empty())
    {
        // When multiple logical parts share the same physical 0R SKU (e.g. RES_0603_0R vs RES_JMP_0603_0R),
        // prefer the candidate whose normalized package matches the requested footprint/package.
        if (!pkgNorm.empty())
        {
            auto matchesPkgAndSku = [&](const PartRecord& p) -> bool
            {
                const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                    p.package_code.empty() ? p.footprint_id : p.package_code));
                if (pPkg != pkgNorm) return false;
                if (!lcscLow.empty() && ToLowerAscii(TrimAscii(p.lcsc_part)) == lcscLow) return true;
                if (!mpnLow.empty() && ToLowerAscii(TrimAscii(p.mpn)) == mpnLow) return true;
                return false;
            };
            for (const auto& p : m_parts)
            {
                if (matchesPkgAndSku(p)) return &p;
            }
            for (const auto& a : m_alternates)
            {
                const bool skuHit = (!lcscLow.empty() && ToLowerAscii(TrimAscii(a.lcsc_part)) == lcscLow) ||
                                    (!mpnLow.empty() && ToLowerAscii(TrimAscii(a.mpn)) == mpnLow);
                if (!skuHit) continue;
                if (const PartRecord* p = findPartLocked(a.part_id))
                {
                    const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                        p->package_code.empty() ? p->footprint_id : p->package_code));
                    if (pPkg == pkgNorm) return p;
                }
            }
        }
        if (const PartRecord* byAlt = findPartByLcscOrMpnLocked(lcsc, mpn))
        {
            return byAlt;
        }
    }

    const PartRecord* best      = nullptr;
    int               bestScore = 0;

    for (const auto& p : m_parts)
    {
        int               score    = 0;
        const std::string pValNorm = NormalizeComponentValueToken(p.value);
        const std::string pPkgNorm = NormalizePackageToken(p.package_code);
        const std::string pLibLow  = ToLowerAscii(StripLibPrefix(p.symbol_lib_id));
        const std::string pPfx     = ExtractRefPrefix(p.symbol_lib_id);

        if (!valNorm.empty() && !pValNorm.empty() && valNorm == pValNorm)
        {
            score += 60;
        }
        else if (!valNorm.empty() && valNorm == pLibLow)
        {
            score += 45;
            if (!itemLow.empty() && itemLow == pLibLow && pfx != pPfx)
            {
                score += 15;
            }
        }
        else if (!itemLow.empty() && itemLow == pLibLow && valNorm.empty())
        {
            score += 30;
        }
        else if (!valNorm.empty() && !p.mpn.empty() && ToLowerAscii(p.mpn).find(valNorm) != std::string::npos)
        {
            score += 40;
        }
        else
        {
            continue;
        }

        if (!pfx.empty() && pfx == pPfx)
        {
            score += 20;
        }
        if (!pkgNorm.empty() && !pPkgNorm.empty() && pkgNorm == pPkgNorm)
        {
            score += 25;
        }
        else if (pkgNorm.empty())
        {
            // When no package was specified, prefer general-purpose 0603 (then 0402) over ultra-tiny 0201
            if (pPkgNorm == "0603") score += 2;
            else if (pPkgNorm == "0402") score += 1;
        }
        if (parsed.voltage_v > 0.0 && p.voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, parsed.voltage_v * 0.05);
            if (std::abs(p.voltage_rating_v - parsed.voltage_v) <= tolV) score += 20;
            else if (p.voltage_rating_v < parsed.voltage_v) score -= 15;
        }
        else if (parsed.voltage_v <= 0.0 && p.category == "capacitor" && p.voltage_rating_v >= 50.0)
        {
            // Conservative general-purpose default when voltage rating is unspecified
            score += 1;
        }
        if (ToLowerAscii(p.jlcpcb_class) == "basic")
        {
            score += 3;
        }
        if (p.is_user_custom)
        {
            score += 4;
        }

        if (score > bestScore && score >= 60)
        {
            bestScore = score;
            best      = &p;
        }
    }
    return best;
}

ValueFootprintRematchResult PartsDatabase::MatchByValueAndFootprint(
    std::string_view ref_or_lib,
    std::string_view value,
    std::string_view footprint,
    std::string_view current_lcsc,
    std::string_view current_mpn,
    std::string_view current_part_id,
    std::string_view current_specs) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return matchByValueAndFootprintLocked(
        ref_or_lib, value, footprint, current_lcsc, current_mpn, current_part_id, current_specs);
}

ValueFootprintRematchResult PartsDatabase::matchByValueAndFootprintLocked(
    std::string_view ref_or_lib,
    std::string_view value,
    std::string_view footprint,
    std::string_view current_lcsc,
    std::string_view current_mpn,
    std::string_view current_part_id,
    std::string_view current_specs) const
{
    ValueFootprintRematchResult res;

    const ParsedComponentSpec parsedValueOnly = ParseComponentValueAndSpecs(ref_or_lib, value, footprint, "");
    const ParsedComponentSpec parsedFull      = ParseComponentValueAndSpecs(ref_or_lib, value, footprint, current_specs);
    const std::string         valNorm         = !parsedValueOnly.primary_value_norm.empty()
                                                    ? parsedValueOnly.primary_value_norm
                                                    : NormalizeComponentValueToken(value);
    const std::string         fpStripped      = StripFootprintDensitySuffix(footprint);
    const std::string         pkgNorm         = !parsedFull.package_code.empty()
                                                    ? parsedFull.package_code
                                                    : NormalizePackageToken(fpStripped);
    const std::string         pfx             = ExtractRefPrefix(ref_or_lib);
    const std::string         itemLow         = ToLowerAscii(StripLibPrefix(ref_or_lib));
    const std::string         ratingHint      = ExtractBomElectricalRatingKey(value, current_specs);

    auto formatVoltageShort = [](double aV) -> std::string
    {
        char buf[32]{};
        if (std::abs(aV - std::round(aV)) < 0.05)
            std::snprintf(buf, sizeof(buf), "%.0fV", std::round(aV));
        else
            std::snprintf(buf, sizeof(buf), "%.1fV", aV);
        return std::string(buf);
    };

    // 1. Check whether existing LCSC/MPN/PartID contradicts current Value, Voltage/Dielectric, or Base Footprint
    const PartRecord* existingById = nullptr;
    if (!TrimAscii(current_part_id).empty()) existingById = findPartLocked(current_part_id);
    if (!existingById && (!TrimAscii(current_lcsc).empty() || !TrimAscii(current_mpn).empty()))
    {
        const std::string l = ToLowerAscii(TrimAscii(current_lcsc));
        const std::string m = ToLowerAscii(TrimAscii(current_mpn));
        if (!pkgNorm.empty())
        {
            for (const auto& p : m_parts)
            {
                const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                    p.package_code.empty() ? p.footprint_id : p.package_code));
                if (pPkg != pkgNorm) continue;
                if ((!l.empty() && ToLowerAscii(TrimAscii(p.lcsc_part)) == l) ||
                    (!m.empty() && ToLowerAscii(TrimAscii(p.mpn)) == m))
                {
                    existingById = &p;
                    break;
                }
            }
            if (!existingById)
            {
                for (const auto& a : m_alternates)
                {
                    const bool skuHit = (!l.empty() && ToLowerAscii(TrimAscii(a.lcsc_part)) == l) ||
                                        (!m.empty() && ToLowerAscii(TrimAscii(a.mpn)) == m);
                    if (!skuHit) continue;
                    if (const PartRecord* p = findPartLocked(a.part_id))
                    {
                        const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                            p->package_code.empty() ? p->footprint_id : p->package_code));
                        if (pPkg == pkgNorm)
                        {
                            existingById = p;
                            break;
                        }
                    }
                }
            }
        }
        if (!existingById)
        {
            existingById = findPartByLcscOrMpnLocked(current_lcsc, current_mpn);
        }
    }
    if (existingById)
    {
        const std::string exValNorm = NormalizeComponentValueToken(existingById->value);
        const std::string exPkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(
            existingById->package_code.empty() ? existingById->footprint_id : existingById->package_code));
        const bool valMismatch = (!valNorm.empty() && !exValNorm.empty() && valNorm != exValNorm &&
                                  ToLowerAscii(TrimAscii(value)) != ToLowerAscii(TrimAscii(existingById->mpn)) &&
                                  ToLowerAscii(TrimAscii(parsedValueOnly.primary_value)) != ToLowerAscii(TrimAscii(existingById->mpn)));
        const bool pkgMismatch = (!pkgNorm.empty() && !exPkgNorm.empty() && pkgNorm != exPkgNorm);

        bool voltMismatch = false;
        if (parsedValueOnly.voltage_v > 0.0 && existingById->voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, parsedValueOnly.voltage_v * 0.05);
            if (std::abs(parsedValueOnly.voltage_v - existingById->voltage_rating_v) > tolV)
            {
                voltMismatch = true;
            }
        }
        bool dielMismatch = false;
        if (!parsedValueOnly.dielectric.empty())
        {
            const std::string exTag = ToLowerAscii(existingById->spec_tag + " " + existingById->specs);
            const std::string reqD  = ToLowerAscii(parsedValueOnly.dielectric);
            const bool        exHasC0g = (exTag.find("c0g") != std::string::npos || exTag.find("np0") != std::string::npos);
            const bool        exHasX7r = (exTag.find("x7r") != std::string::npos);
            const bool        exHasX5r = (exTag.find("x5r") != std::string::npos);
            const bool        exKnown  = exHasC0g || exHasX7r || exHasX5r;
            if (exKnown)
            {
                const bool match = (reqD == "c0g" || reqD == "np0") ? exHasC0g : (exTag.find(reqD) != std::string::npos);
                if (!match) dielMismatch = true;
            }
        }

        if (valMismatch || pkgMismatch || voltMismatch || dielMismatch)
        {
            res.has_stale_conflict = true;
            std::ostringstream os;
            if (voltMismatch && !valMismatch && !pkgMismatch)
            {
                os << "耐压不一致: 原理图要求 " << formatVoltageShort(parsedValueOnly.voltage_v)
                   << "，绑定料号 " << (!existingById->lcsc_part.empty() ? existingById->lcsc_part : existingById->mpn)
                   << " 为 " << formatVoltageShort(existingById->voltage_rating_v);
            }
            else if (dielMismatch && !valMismatch && !pkgMismatch)
            {
                os << "介质不一致: 原理图要求 " << parsedValueOnly.dielectric
                   << "，绑定料号 " << (!existingById->lcsc_part.empty() ? existingById->lcsc_part : existingById->mpn)
                   << " 为 " << existingById->spec_tag;
            }
            else
            {
                os << "参数/料号冲突: 当前(" << TrimAscii(value);
                if (!pkgNorm.empty()) os << " / " << pkgNorm;
                os << ") 与绑定料号 " << (!existingById->lcsc_part.empty() ? existingById->lcsc_part : existingById->mpn)
                   << "(" << existingById->value << " / " << existingById->package_code;
                if (existingById->voltage_rating_v > 0.0)
                    os << " / " << formatVoltageShort(existingById->voltage_rating_v);
                os << ") 不一致";
            }
            res.conflict_reason = os.str();
        }
    }

    // 2. Score all database parts strictly by (Category/Ref, Value, density-free Base Package, optional rating hint)
    //    completely IGNORING stale current_lcsc / current_mpn / current_part_id!
    struct ScoredCand
    {
        int               score = 0;
        const PartRecord* part  = nullptr;
    };
    std::vector<ScoredCand> cands;
    for (const auto& p : m_parts)
    {
        const std::string pValNorm = NormalizeComponentValueToken(p.value);
        const std::string pPkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(p.package_code.empty() ? p.footprint_id : p.package_code));
        const std::string pLibLow  = ToLowerAscii(StripLibPrefix(p.symbol_lib_id));
        const std::string pPfx     = ExtractRefPrefix(p.symbol_lib_id);

        int score = 0;
        if (!valNorm.empty() && !pValNorm.empty() && valNorm == pValNorm)
        {
            score += 70;
        }
        else if (!valNorm.empty() && !p.mpn.empty() && ToLowerAscii(p.mpn) == ToLowerAscii(TrimAscii(value)))
        {
            score += 75;
        }
        else if (!valNorm.empty() && !p.mpn.empty() && ToLowerAscii(p.mpn).find(valNorm) != std::string::npos)
        {
            score += 45;
        }
        else if (!valNorm.empty() && valNorm == pLibLow)
        {
            score += 45;
        }
        else
        {
            continue;
        }

        // Strict category/prefix coherence for passives so R "10k" never matches a cap/IC
        if (!pfx.empty() && !pPfx.empty())
        {
            if (pfx == pPfx) score += 25;
            else if ((pfx == "r" || pfx == "c" || pfx == "l") && pfx != pPfx) continue;
        }

        // Strict base package coherence when footprint is specified on schematic!
        if (!pkgNorm.empty() && !pPkgNorm.empty())
        {
            if (pkgNorm == pPkgNorm) score += 40;
            else continue;  // User explicitly edited footprint -> do not match a wrong package!
        }

        // Bonus / penalty for voltage & dielectric ratings parsed from Value/Specs
        if (parsedFull.voltage_v > 0.0 && p.voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, parsedFull.voltage_v * 0.05);
            if (std::abs(p.voltage_rating_v - parsedFull.voltage_v) <= tolV)
            {
                score += 35;
            }
            else if (p.voltage_rating_v < parsedFull.voltage_v)
            {
                score -= 25;
            }
        }
        if (!parsedFull.dielectric.empty())
        {
            const std::string pTagLow = ToLowerAscii(p.spec_tag + " " + p.specs);
            if (pTagLow.find(ToLowerAscii(parsedFull.dielectric)) != std::string::npos)
            {
                score += 15;
            }
        }
        if (!ratingHint.empty())
        {
            const std::string pRating = ExtractBomElectricalRatingKey(p.value, p.specs);
            if (!pRating.empty() && pRating == ratingHint) score += 20;
            else if (!pRating.empty() && pRating.find(ratingHint) != std::string::npos) score += 10;
        }

        if (p.is_favorite) score += 8;
        if (p.is_user_custom) score += 6;
        if (ToLowerAscii(p.jlcpcb_class) == "basic") score += 4;
        if (p.lcsc_stock > 0) score += 2;
        if (!itemLow.empty() && itemLow == pLibLow) score += 5;

        if (score >= 70)
        {
            cands.push_back({score, &p});
        }
    }

    std::sort(cands.begin(), cands.end(), [](const ScoredCand& a, const ScoredCand& b)
    {
        if (a.score != b.score) return a.score > b.score;
        return a.part->part_id < b.part->part_id;
    });

    for (const auto& c : cands)
    {
        res.candidates.push_back(c.part);
    }
    if (!res.candidates.empty())
    {
        res.best_match = res.candidates.front();
        if (res.candidates.size() >= 2)
        {
            const std::string r0 = ExtractBomElectricalRatingKey(res.candidates[0]->value, res.candidates[0]->specs);
            const std::string r1 = ExtractBomElectricalRatingKey(res.candidates[1]->value, res.candidates[1]->specs);
            if (r0 != r1 && std::abs(cands[0].score - cands[1].score) <= 10)
            {
                res.multiple_ratings_ambiguous = true;
            }
        }
    }
    return res;
}

std::vector<FacetGroup> PartsDatabase::ComputePartFacets(const PartFilterQuery& scope_query) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);

    // Scope parts to active category + search query only (so facet counts reflect options within this category)
    PartFilterQuery baseQ;
    baseQ.category     = scope_query.category;
    baseQ.search_query = scope_query.search_query;
    const auto scoped  = queryPartsLocked(baseQ);

    const std::string catLow = ToLowerAscii(TrimAscii(scope_query.category));
    const std::size_t sl     = catLow.find('/');
    const std::string topCat = (sl == std::string::npos) ? catLow : catLow.substr(0, sl);

    auto fmtNum = [](double v, const char* unit) -> std::string {
        char buf[48]{};
        if (std::abs(v - std::round(v)) < 1e-3)
            std::snprintf(buf, sizeof(buf), "%.0f%s", v, unit);
        else
            std::snprintf(buf, sizeof(buf), "%.2g%s", v, unit);
        return buf;
    };

    auto buildStringFacet = [](std::string key, std::string label,
                               const std::map<std::string, int>& counts,
                               bool physicalSort = false) -> FacetGroup {
        FacetGroup g;
        g.key   = std::move(key);
        g.label = std::move(label);
        for (const auto& [val, cnt] : counts)
        {
            if (val.empty() || cnt <= 0) continue;
            FacetOption opt;
            opt.value    = val;
            opt.label    = val;
            opt.count    = cnt;
            opt.sort_key = physicalSort ? ParsePhysicalValueSortKey(val) : 0.0;
            g.options.push_back(std::move(opt));
        }
        std::sort(g.options.begin(), g.options.end(), [&](const FacetOption& a, const FacetOption& b) {
            if (physicalSort && std::abs(a.sort_key - b.sort_key) > 1e-18) return a.sort_key < b.sort_key;
            if (a.count != b.count && !physicalSort) return a.count > b.count;
            return a.label < b.label;
        });
        return g;
    };

    auto buildNumericFacet = [&](std::string key, std::string label,
                                 const std::map<int, std::pair<double, int>>& buckets,
                                 const char* prefix, const char* unit) -> FacetGroup {
        FacetGroup g;
        g.key   = std::move(key);
        g.label = std::move(label);
        for (const auto& [k, pr] : buckets)
        {
            (void)k;
            if (pr.second <= 0) continue;
            FacetOption opt;
            char vbuf[32]{};
            std::snprintf(vbuf, sizeof(vbuf), "%.4g", pr.first);
            opt.value    = vbuf;
            opt.label    = std::string(prefix) + fmtNum(pr.first, unit);
            opt.count    = pr.second;
            opt.sort_key = pr.first;
            g.options.push_back(std::move(opt));
        }
        std::sort(g.options.begin(), g.options.end(),
                  [](const FacetOption& a, const FacetOption& b) { return a.sort_key < b.sort_key; });
        return g;
    };

    std::map<std::string, int> pkgCounts, tagCounts, voutCounts, srcCounts, verCounts;
    std::map<int, std::pair<double, int>> voltBuckets, currBuckets, tolBuckets, dcrBuckets, effBuckets, tempBuckets;
    int h08 = 0, h10 = 0, h15 = 0, h20 = 0, h50 = 0;
    int vin5 = 0, vin12 = 0, vin24 = 0, vin36 = 0;
    int rip10 = 0, rip20 = 0, rip50 = 0;

    for (const auto& p : scoped)
    {
        const std::string effPkg = !p.package_code.empty() ? p.package_code : StripLibPrefix(p.footprint_id);
        if (!effPkg.empty()) ++pkgCounts[effPkg];
        if (!p.spec_tag.empty()) ++tagCounts[p.spec_tag];
        if (!p.vout_range.empty()) ++voutCounts[p.vout_range];
        const std::string src = p.sync_source.empty() ? "builtin" : p.sync_source;
        ++srcCounts[src];
        const std::string ver = p.verify_status.empty() ? "verified" : p.verify_status;
        ++verCounts[ver];

        if (p.voltage_rating_v > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.voltage_rating_v * 10.0));
            voltBuckets[k].first = p.voltage_rating_v;
            ++voltBuckets[k].second;
        }
        if (p.current_rating_a > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.current_rating_a * 100.0));
            currBuckets[k].first = p.current_rating_a;
            ++currBuckets[k].second;
        }
        if (p.tolerance_pct > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.tolerance_pct * 100.0));
            tolBuckets[k].first = p.tolerance_pct;
            ++tolBuckets[k].second;
        }
        if (p.dcr_or_rds_mohm > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.dcr_or_rds_mohm));
            dcrBuckets[k].first = p.dcr_or_rds_mohm;
            ++dcrBuckets[k].second;
        }
        if (p.efficiency_pct > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.efficiency_pct));
            effBuckets[k].first = p.efficiency_pct;
            ++effBuckets[k].second;
        }
        if (p.temp_max_c > 0)
        {
            tempBuckets[p.temp_max_c].first = static_cast<double>(p.temp_max_c);
            ++tempBuckets[p.temp_max_c].second;
        }
        if (p.height_mm > 0.0)
        {
            if (p.height_mm <= 0.8 + 1e-4) ++h08;
            if (p.height_mm <= 1.0 + 1e-4) ++h10;
            if (p.height_mm <= 1.5 + 1e-4) ++h15;
            if (p.height_mm <= 2.0 + 1e-4) ++h20;
            if (p.height_mm <= 5.0 + 1e-4) ++h50;
        }
        if (!p.vin_range.empty())
        {
            const std::string vrLow = ToLowerAscii(p.vin_range);
            char* p1 = nullptr;
            const double vmin = std::strtod(vrLow.c_str(), &p1);
            double vmax = vmin;
            if (p1 && p1 != vrLow.c_str())
            {
                while (*p1 && (*p1 == '~' || *p1 == '-' || *p1 == ' ' || *p1 == 'v')) ++p1;
                char* p2 = nullptr;
                const double v2 = std::strtod(p1, &p2);
                if (p2 && p2 != p1) vmax = v2;
                if (vmin <= 5.05 && 5.0 <= vmax + 0.05) ++vin5;
                if (vmin <= 12.05 && 12.0 <= vmax + 0.05) ++vin12;
                if (vmin <= 24.05 && 24.0 <= vmax + 0.05) ++vin24;
                if (vmin <= 36.05 && 36.0 <= vmax + 0.05) ++vin36;
            }
        }
        if (p.ripple_mv > 0.0)
        {
            if (p.ripple_mv <= 10.0 + 1e-4) ++rip10;
            if (p.ripple_mv <= 20.0 + 1e-4) ++rip20;
            if (p.ripple_mv <= 50.0 + 1e-4) ++rip50;
        }
    }

    auto buildHeightFacet = [&]() -> FacetGroup {
        FacetGroup g{"height_mm", "高度", {}};
        if (h08 > 0) g.options.push_back({"0.8", "≤ 0.8mm", h08, 0.8});
        if (h10 > 0) g.options.push_back({"1.0", "≤ 1.0mm", h10, 1.0});
        if (h15 > 0) g.options.push_back({"1.5", "≤ 1.5mm", h15, 1.5});
        if (h20 > 0) g.options.push_back({"2.0", "≤ 2.0mm", h20, 2.0});
        if (h50 > 0) g.options.push_back({"5.0", "≤ 5.0mm", h50, 5.0});
        return g;
    };

    std::vector<FacetGroup> out;
    auto pushIfNonEmpty = [&](FacetGroup g) {
        if (!g.options.empty()) out.push_back(std::move(g));
    };

    if (topCat == "resistor")
    {
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts, true));
        pushIfNonEmpty(buildNumericFacet("tolerance_pct", "精度", tolBuckets, "≤±", "%"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "capacitor")
    {
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts, true));
        pushIfNonEmpty(buildNumericFacet("voltage_v", "耐压", voltBuckets, "≥", "V"));
        pushIfNonEmpty(buildStringFacet("spec_tag", "介质", tagCounts));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "inductor")
    {
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("current_a", "饱和电流", currBuckets, "≥", "A"));
        pushIfNonEmpty(buildNumericFacet("dcr_mohm", "内阻 DCR", dcrBuckets, "≤", "mΩ"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "discrete")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "子类", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("voltage_v", "耐压", voltBuckets, "≥", "V"));
        pushIfNonEmpty(buildNumericFacet("current_a", "电流", currBuckets, "≥", "A"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "power_ic")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "拓扑", tagCounts));
        FacetGroup vinG{"vin", "输入电压", {}};
        if (vin5 > 0) vinG.options.push_back({"5V", "支持 5V", vin5, 5.0});
        if (vin12 > 0) vinG.options.push_back({"12V", "支持 12V", vin12, 12.0});
        if (vin24 > 0) vinG.options.push_back({"24V", "支持 24V", vin24, 24.0});
        if (vin36 > 0) vinG.options.push_back({"36V", "支持 36V", vin36, 36.0});
        pushIfNonEmpty(std::move(vinG));
        pushIfNonEmpty(buildStringFacet("vout", "输出电压", voutCounts, true));
        pushIfNonEmpty(buildNumericFacet("current_a", "电流", currBuckets, "≥", "A"));
        FacetGroup ripG{"ripple_mv", "纹波", {}};
        if (rip10 > 0) ripG.options.push_back({"10", "≤ 10mV", rip10, 10.0});
        if (rip20 > 0) ripG.options.push_back({"20", "≤ 20mV", rip20, 20.0});
        if (rip50 > 0) ripG.options.push_back({"50", "≤ 50mV", rip50, 50.0});
        pushIfNonEmpty(std::move(ripG));
        pushIfNonEmpty(buildNumericFacet("efficiency_pct", "效率", effBuckets, "≥", "%"));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "mcu_mpu")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "平台", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("temp_max_c", "温度", tempBuckets, "≥", "°C"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "memory")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "存储类型", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("voltage_v", "供电", voltBuckets, "≥", "V"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "类型", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildHeightFacet());
    }

    // Append any custom facet keys configured on this category (`part_categories.facet_keys_json`)
    if (!catLow.empty())
    {
        for (const auto& c : m_categories)
        {
            if (ToLowerAscii(c.code) != catLow || c.facet_keys_json.empty()) continue;
            const auto fkArr = nlohmann::json::parse(c.facet_keys_json, nullptr, false);
            if (!fkArr.is_array()) break;
            static const std::set<std::string> kBuiltInKeys = {
                "package", "tolerance_pct", "height_mm", "voltage_v", "spec_tag", "current_a",
                "dcr_mohm", "vin", "vout", "ripple_mv", "efficiency_pct", "temp_max_c", "verify_status", "sync_source"
            };
            for (const auto& item : fkArr)
            {
                if (!item.is_string()) continue;
                const std::string fk = TrimAscii(item.get<std::string>());
                if (fk.empty() || kBuiltInKeys.count(ToLowerAscii(fk)) != 0) continue;
                std::map<std::string, int> customCounts;
                for (const auto& p : scoped)
                {
                    auto scanJson = [&](const std::string& js) -> bool {
                        if (js.empty()) return false;
                        const auto obj = nlohmann::json::parse(js, nullptr, false);
                        if (!obj.is_object() || !obj.contains(fk)) return false;
                        const std::string val = obj[fk].is_string() ? obj[fk].get<std::string>() : obj[fk].dump();
                        if (!val.empty()) { ++customCounts[val]; return true; }
                        return false;
                    };
                    if (!scanJson(p.extra_specs_json)) (void)scanJson(p.params_json);
                }
                pushIfNonEmpty(buildStringFacet("extra:" + fk, fk, customCounts));
            }
            break;
        }
    }

    // Verification status facet (only show when unverified or error rows exist)
    if (verCounts.size() > 1 || verCounts["unverified"] > 0 || verCounts["error"] > 0)
    {
        FacetGroup vg{"verify_status", "核查", {}};
        if (verCounts["verified"] > 0) vg.options.push_back({"verified", "已校验", verCounts["verified"], 1.0});
        if (verCounts["unverified"] > 0) vg.options.push_back({"unverified", "待核查", verCounts["unverified"], 2.0});
        if (verCounts["error"] > 0) vg.options.push_back({"error", "异常", verCounts["error"], 3.0});
        pushIfNonEmpty(std::move(vg));
    }

    return out;
}

std::vector<FacetGroup> PartsDatabase::ComputeFootprintFacets(const FootprintFilterQuery& scope_query) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);

    FootprintFilterQuery baseQ;
    baseQ.package_family = scope_query.package_family;
    baseQ.search_query   = scope_query.search_query;
    baseQ.density_tier   = "ALL";
    baseQ.global_only    = scope_query.global_only;
    const auto scoped    = queryFootprintsLocked(baseQ);

    std::map<std::string, int> mountCounts, srcCounts, verCounts;
    std::map<int, int>         pinCounts;
    std::map<int, std::pair<double, int>> pitchBuckets;
    int densN = 0, densHd = 0, has3d = 0, h10 = 0, h15 = 0, h20 = 0, h50 = 0;

    for (const auto& f : scoped)
    {
        if (!f.mount_type.empty()) ++mountCounts[f.mount_type];
        if (!f.source_kind.empty()) ++srcCounts[f.source_kind];
        const std::string ver = f.verify_status.empty() ? "verified" : f.verify_status;
        ++verCounts[ver];

        const std::string d = ToLowerAscii(f.density_tier.empty() ? ExtractFootprintDensityTier(f.footprint_id) : f.density_tier);
        if (d == "hd") ++densHd;
        else ++densN;

        if (!f.model_3d_path.empty() || f.source_kind == "builtin") ++has3d;
        if (f.pin_count > 0) ++pinCounts[f.pin_count];
        if (f.pitch_mm > 0.05)
        {
            const int pk = static_cast<int>(std::llround(f.pitch_mm * 100.0));
            pitchBuckets[pk].first = f.pitch_mm;
            ++pitchBuckets[pk].second;
        }
        if (f.body_z_mm > 0.0)
        {
            if (f.body_z_mm <= 1.0 + 1e-4) ++h10;
            if (f.body_z_mm <= 1.5 + 1e-4) ++h15;
            if (f.body_z_mm <= 2.0 + 1e-4) ++h20;
            if (f.body_z_mm <= 5.0 + 1e-4) ++h50;
        }
    }

    std::vector<FacetGroup> out;
    auto pushIf = [&](FacetGroup g) { if (!g.options.empty()) out.push_back(std::move(g)); };

    {
        FacetGroup mg{"mount_type", "贴装", {}};
        for (const auto& [m, c] : mountCounts) mg.options.push_back({m, m, c, 0.0});
        pushIf(std::move(mg));
    }
    {
        FacetGroup dg{"density_tier", "密度", {}};
        if (densN > 0) dg.options.push_back({"N", "标准 N", densN, 1.0});
        if (densHd > 0) dg.options.push_back({"HD", "高密 HD", densHd, 2.0});
        dg.options.push_back({"ALL", "标准+高密", densN + densHd, 3.0});
        pushIf(std::move(dg));
    }
    {
        FacetGroup pg{"pin_count", "引脚数", {}};
        for (const auto& [pins, cnt] : pinCounts)
        {
            pg.options.push_back({std::to_string(pins), std::to_string(pins) + "P", cnt, static_cast<double>(pins)});
        }
        pushIf(std::move(pg));
    }
    {
        FacetGroup ptg{"pitch_mm", "间距", {}};
        for (const auto& [pk, pr] : pitchBuckets)
        {
            (void)pk;
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.2f", pr.first);
            ptg.options.push_back({buf, std::string(buf) + "mm", pr.second, pr.first});
        }
        pushIf(std::move(ptg));
    }
    {
        FacetGroup hg{"height_mm", "高度", {}};
        if (h10 > 0) hg.options.push_back({"1.0", "≤ 1.0mm", h10, 1.0});
        if (h15 > 0) hg.options.push_back({"1.5", "≤ 1.5mm", h15, 1.5});
        if (h20 > 0) hg.options.push_back({"2.0", "≤ 2.0mm", h20, 2.0});
        if (h50 > 0) hg.options.push_back({"5.0", "≤ 5.0mm", h50, 5.0});
        pushIf(std::move(hg));
    }
    if (has3d > 0)
    {
        out.push_back({"has_3d", "3D", {{"1", "含 3D 模型", has3d, 1.0}}});
    }
    return out;
}


}  // namespace lixteen::library
