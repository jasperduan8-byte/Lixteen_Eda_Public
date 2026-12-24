#include "lixteen/ai/design_evidence.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/net_classify.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>
#include <utility>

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

namespace lixteen::ai
{
namespace
{

using json = nlohmann::json;

using lixteen::util::ToLowerAscii;

inline bool ContainsAsciiICase(std::string_view haystack, std::string_view needle)
{
    return lixteen::util::ContainsInsensitiveAscii(haystack, needle);
}

double Round3(double value)
{
    if (!std::isfinite(value))
    {
        return 0.0;
    }
    return std::round(value * 1000.0) / 1000.0;
}

std::string NormalizeNetKey(std::string_view net_name)
{
    std::string out;
    out.reserve(net_name.size());
    for (unsigned char ch : net_name)
    {
        if (ch == '_' || ch == '-' || ch == ' ' || ch == '\t' || ch == '/')
        {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::vector<std::string> SplitNetTokens(std::string_view net_name)
{
    std::vector<std::string> tokens;
    std::string cur;
    for (unsigned char ch : net_name)
    {
        if (ch == '_' || ch == '-' || ch == ' ' || ch == '/' || ch == '.')
        {
            if (!cur.empty())
            {
                tokens.push_back(ToLowerAscii(cur));
                cur.clear();
            }
        }
        else
        {
            cur.push_back(static_cast<char>(ch));
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(ToLowerAscii(cur));
    }
    return tokens;
}

bool IsIntentionalPairSuffix(std::string_view a_tok, std::string_view b_tok)
{
    struct Pair
    {
        std::string_view x;
        std::string_view y;
    };
    static constexpr Pair kExcludedPairs[] = {
        {"in", "out"},
        {"p", "n"},
        {"pos", "neg"},
        {"dp", "dm"},
        {"d+", "d-"},
        {"+", "-"},
        {"tx", "rx"},
        {"txd", "rxd"},
        {"sda", "scl"},
        {"mosi", "miso"},
        {"clk", "data"},
        {"en", "pg"},
        {"sw", "fb"},
        {"vin", "vout"},
    };

    for (const auto& pair : kExcludedPairs)
    {
        if ((a_tok == pair.x && b_tok == pair.y) || (a_tok == pair.y && b_tok == pair.x))
        {
            return true;
        }
    }
    return false;
}

bool ShouldExcludeNetPair(std::string_view a, std::string_view b)
{
    if (a == b)
    {
        return true;
    }

    const auto ta = SplitNetTokens(a);
    const auto tb = SplitNetTokens(b);
    if (!ta.empty() && !tb.empty())
    {
        if (ta.size() == tb.size())
        {
            std::size_t diff_idx   = 0;
            std::size_t diff_count = 0;
            for (std::size_t i = 0; i < ta.size(); ++i)
            {
                if (ta[i] != tb[i])
                {
                    diff_idx = i;
                    ++diff_count;
                }
            }
            if (diff_count == 1 && IsIntentionalPairSuffix(ta[diff_idx], tb[diff_idx]))
            {
                return true;
            }
        }

        if (IsIntentionalPairSuffix(ta.back(), tb.back()))
        {
            return true;
        }
    }

    // Also handle compact forms ending directly with P/N, DP/DM, TX/RX, + / -
    const std::string la = ToLowerAscii(a);
    const std::string lb = ToLowerAscii(b);
    auto endsWith = [](std::string_view s, std::string_view suf)
    {
        return s.size() > suf.size() && s.substr(s.size() - suf.size()) == suf;
    };
    if ((endsWith(la, "dp") && endsWith(lb, "dm")) || (endsWith(la, "dm") && endsWith(lb, "dp")) ||
        (endsWith(la, "d+") && endsWith(lb, "d-")) || (endsWith(la, "d-") && endsWith(lb, "d+")) ||
        (endsWith(la, "tx") && endsWith(lb, "rx")) || (endsWith(la, "rx") && endsWith(lb, "tx")) ||
        (endsWith(la, "in") && endsWith(lb, "out")) || (endsWith(la, "out") && endsWith(lb, "in")))
    {
        return true;
    }
    return false;
}

bool IsCharConfusionMatch(std::string_view a, std::string_view b)
{
    const std::string na = NormalizeNetKey(a);
    const std::string nb = NormalizeNetKey(b);
    if (na.empty() || nb.empty())
    {
        return false;
    }
    if (na == nb)
    {
        return a != b;
    }
    if (na.size() != nb.size() || na.size() < 4)
    {
        return false;
    }
    std::size_t diffs = 0;
    for (std::size_t i = 0; i < na.size(); ++i)
    {
        if (na[i] == nb[i])
        {
            continue;
        }
        ++diffs;
        if (diffs > 1)
        {
            return false;
        }
        const char ca = na[i];
        const char cb = nb[i];
        const bool is_confusion =
            (ca == '0' && cb == 'o') || (ca == 'o' && cb == '0') ||
            (ca == '1' && (cb == 'i' || cb == 'l')) ||
            (cb == '1' && (ca == 'i' || ca == 'l')) ||
            (ca == 'i' && cb == 'l') || (ca == 'l' && cb == 'i');
        if (!is_confusion)
        {
            return false;
        }
    }
    return diffs == 1;
}

inline bool IsPowerControlOrSenseNetName(std::string_view net_name)
{
    if (net_name.empty())
        return false;

    // Strip leading hierarchy path to inspect the local net label (e.g. "/PMIC/CAM_PWR_EN" -> "CAM_PWR_EN")
    if (const std::size_t slash = net_name.rfind('/'); slash != std::string_view::npos && slash + 1 < net_name.size())
        net_name.remove_prefix(slash + 1);

    std::string up;
    up.reserve(net_name.size());
    for (char c : net_name)
        up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));

    // Split on common EDA net delimiters: '_', '-', '.', ' ', '~', '#'
    std::vector<std::string> tokens;
    std::string              cur;
    for (char c : up)
    {
        if (c == '_' || c == '-' || c == '.' || c == ' ' || c == '~' || c == '#')
        {
            if (!cur.empty())
            {
                tokens.push_back(std::move(cur));
                cur.clear();
            }
        }
        else
        {
            cur.push_back(c);
        }
    }
    if (!cur.empty())
        tokens.push_back(std::move(cur));

    static constexpr std::string_view kControlTokens[] = {
        "EN",     "ENA",    "ENABLE", "DIS",   "DISABLE", "SHDN",  "ON",     "OFF",
        "GOOD",   "PG",     "PGOOD",  "PWRGD", "PWRGOOD", "OK",    "POK",    "DET",
        "DETECT", "FLT",    "FAULT",  "RST",   "NRST",    "RESET", "KEY",    "BTN",
        "SW",     "CTRL",   "CNTL",   "SEL",   "IRQ",     "INT",   "NINT",   "STAT",
        "STATUS", "LED",    "SENSE",  "ISENSE","VSENSE",  "SNS",   "FB",     "VFB",
        "IFB",    "COMP",   "PWM",    "ALERT", "SDA",     "SCL",   "TX",     "RX",
    };

    if (tokens.size() >= 2)
    {
        for (const auto& tok : tokens)
        {
            for (std::string_view ctl : kControlTokens)
            {
                if (tok == ctl)
                    return true;
            }
        }
    }

    // Also catch concatenated control suffixes without underscore (e.g. PWREN, PWRGOOD, VDDPG, VBATSENSE)
    static constexpr std::string_view kConcatSuffixes[] = {
        "PWREN",   "VDDEN",   "VCCEN",   "VBUSEN",  "PWRON",   "PWROFF",
        "PWRGOOD", "PGOOD",   "PWRGD",   "PWROK",   "VDDPG",   "VCCPG",
        "PWRDET",  "VBUSDET", "VBATDET", "PWRFLT",  "PWRFAULT","PWRRST",
        "PWRKEY",  "PWRBTN",  "PWRSW",   "PWRCTRL", "PWRSEL",  "PWRIRQ",
        "PWRINT",  "PWRSTAT", "PWRLED",  "SENSE",   "VFB",
    };
    for (std::string_view sfx : kConcatSuffixes)
    {
        if (up.size() >= sfx.size() &&
            std::string_view(up).substr(up.size() - sfx.size()) == sfx)
        {
            return true;
        }
    }

    return false;
}

inline bool LooksLikePowerNetName(std::string_view net_name)
{
    if (IsPowerControlOrSenseNetName(net_name))
        return false;
    return lixteen::util::IsPowerRailNetName(net_name) ||
           lixteen::util::LooksLikePowerOrGroundNetName(net_name);
}

using lixteen::util::LooksLikeGroundNetName;

bool IsCapacitorRefOrValue(std::string_view ref_des, std::string_view value)
{
    if (!ref_des.empty() && (ref_des[0] == 'C' || ref_des[0] == 'c'))
    {
        if (ref_des.size() == 1 || std::isdigit(static_cast<unsigned char>(ref_des[1])))
        {
            return true;
        }
    }
    return ContainsAsciiICase(value, "uf") || ContainsAsciiICase(value, "nf") ||
           ContainsAsciiICase(value, "pf");
}

bool IsResistorRef(std::string_view ref_des)
{
    if (ref_des.size() >= 2 && (ref_des[0] == 'R' || ref_des[0] == 'r') &&
        std::isdigit(static_cast<unsigned char>(ref_des[1])))
    {
        return true;
    }
    return ContainsAsciiICase(ref_des, "rn");
}

bool IsConnectorRef(std::string_view ref_des)
{
    return (!ref_des.empty() && (ref_des[0] == 'J' || ref_des[0] == 'j')) ||
           ContainsAsciiICase(ref_des, "con") || ContainsAsciiICase(ref_des, "usb");
}

bool IsProtectionRefOrVal(std::string_view ref_des, std::string_view value)
{
    if (ContainsAsciiICase(value, "led") || ContainsAsciiICase(ref_des, "led"))
    {
        return false;
    }
    if (ContainsAsciiICase(value, "tvs") || ContainsAsciiICase(value, "esd") ||
        ContainsAsciiICase(value, "pesd") || ContainsAsciiICase(value, "smbj") ||
        ContainsAsciiICase(value, "smaj") || ContainsAsciiICase(value, "smcj") ||
        ContainsAsciiICase(value, "zener") || ContainsAsciiICase(value, "varistor") ||
        ContainsAsciiICase(value, "mov") || ContainsAsciiICase(value, "ptc") ||
        ContainsAsciiICase(value, "fuse") || ContainsAsciiICase(value, "usblc") ||
        ContainsAsciiICase(value, "tpd") || ContainsAsciiICase(value, "srv05") ||
        ContainsAsciiICase(ref_des, "tvs") || ContainsAsciiICase(ref_des, "esd"))
    {
        return true;
    }
    // Generic diode ref (D*) without an LED value only counts if value is non-empty and looks like a protection/clamping diode
    return !ref_des.empty() && (ref_des[0] == 'D' || ref_des[0] == 'd') &&
           (ContainsAsciiICase(value, "1n58") || ContainsAsciiICase(value, "ss") ||
            ContainsAsciiICase(value, "bat54") || ContainsAsciiICase(value, "b581") ||
            ContainsAsciiICase(value, "bzx") || ContainsAsciiICase(value, "mmbz"));
}

bool IsIcOrActiveRef(std::string_view ref_des)
{
    return !ref_des.empty() &&
           (ref_des[0] == 'U' || ref_des[0] == 'u' || ref_des[0] == 'Q' || ref_des[0] == 'q' ||
            ref_des[0] == 'J' || ref_des[0] == 'j');
}

bool LooksLikeBgaBallNumber(std::string_view pin_num)
{
    const std::string trimmed = std::string(lixteen::util::TrimAscii(pin_num));
    if (trimmed.size() < 2 || trimmed.size() > 4)
    {
        return false;
    }
    std::size_t alpha = 0;
    while (alpha < trimmed.size() && std::isalpha(static_cast<unsigned char>(trimmed[alpha])))
    {
        ++alpha;
    }
    if (alpha == 0 || alpha > 2 || alpha == trimmed.size())
    {
        return false;
    }
    for (std::size_t i = alpha; i < trimmed.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(trimmed[i])))
        {
            return false;
        }
    }
    return true;
}

bool ContainsBgaPackageHint(std::string_view text)
{
    return ContainsAsciiICase(text, "bga") || ContainsAsciiICase(text, "wlcsp") ||
           ContainsAsciiICase(text, "ubga") || ContainsAsciiICase(text, "tfbga") ||
           ContainsAsciiICase(text, "lfbga") || ContainsAsciiICase(text, "vfbga") ||
           ContainsAsciiICase(text, "fbga");
}

bool ContainsNonBgaLeadedOrQfnPkg(std::string_view text)
{
    return ContainsAsciiICase(text, "qfn") || ContainsAsciiICase(text, "dfn") ||
           ContainsAsciiICase(text, "wson") || ContainsAsciiICase(text, "vson") ||
           ContainsAsciiICase(text, "soic") || ContainsAsciiICase(text, "sop") ||
           ContainsAsciiICase(text, "tssop") || ContainsAsciiICase(text, "lqfp") ||
           ContainsAsciiICase(text, "tqfp") || ContainsAsciiICase(text, "dip");
}

json BuildSheetLoadSummaryJson(const DesignEvidenceSnapshot& snap)
{
    struct SheetAgg
    {
        std::string sheet_human_path;
        int         symbol_count = 0;
        int         pin_count    = 0;
    };
    std::map<std::string, SheetAgg> by_sheet;
    for (const auto& sym : snap.sch_symbols)
    {
        if (sym.is_power || sym.ref_des.empty() || sym.ref_des[0] == '#')
        {
            continue;
        }
        const std::string key = sym.sheet_path.empty() ? std::string("/root") : sym.sheet_path;
        auto& agg             = by_sheet[key];
        if (agg.sheet_human_path.empty())
        {
            agg.sheet_human_path = sym.sheet_human_path.empty() ? key : sym.sheet_human_path;
        }
        ++agg.symbol_count;
        agg.pin_count += static_cast<int>(sym.pins.size());
    }
    json arr = json::array();
    for (const auto& [path, agg] : by_sheet)
    {
        arr.push_back({
            {"sheet_path", path},
            {"sheet_human_path", agg.sheet_human_path},
            {"symbol_count", agg.symbol_count},
            {"pin_count", agg.pin_count},
            {"overloaded_single_sheet_hint", agg.symbol_count >= 35 || agg.pin_count >= 240},
        });
    }
    return arr;
}

bool ExtractDiffPairStem(std::string_view net_name, std::string& out_stem, int& out_pol)
{
    // out_pol: +1 for positive (_P / _DP / D+ / +), -1 for negative (_N / _DM / D- / -)
    const std::string low = ToLowerAscii(lixteen::util::TrimAscii(net_name));
    if (low.size() < 2)
    {
        return false;
    }
    struct SuffixRule
    {
        std::string_view suffix;
        int              pol;
    };
    static constexpr SuffixRule kRules[] = {
        {"_dp", 1}, {"_dm", -1}, {"dp", 1}, {"dm", -1},
        {"_txp", 1}, {"_txn", -1}, {"_rxp", 1}, {"_rxn", -1},
        {"_pos", 1}, {"_neg", -1},
        {"_p", 1}, {"_n", -1},
        {"+", 1}, {"-", -1},
    };
    for (const auto& rule : kRules)
    {
        if (low.size() > rule.suffix.size() &&
            low.compare(low.size() - rule.suffix.size(), rule.suffix.size(), rule.suffix) == 0)
        {
            // Avoid generic single-char matches like "PIN_P" unless separated or multi-char
            const std::size_t stem_len = low.size() - rule.suffix.size();
            if ((rule.suffix == "dp" || rule.suffix == "dm") &&
                (ContainsAsciiICase(low, "usb") || stem_len >= 2))
            {
                out_stem = low.substr(0, stem_len);
                out_pol  = rule.pol;
                return !out_stem.empty();
            }
            if (rule.suffix.size() >= 2 || rule.suffix == "+" || rule.suffix == "-")
            {
                out_stem = low.substr(0, stem_len);
                out_pol  = rule.pol;
                return !out_stem.empty();
            }
        }
    }
    return false;
}

json DiagnosticsSummaryArray(const std::vector<lixteen::workbench::DiagnosticEntry>& entries,
                             std::size_t max_items)
{
    json arr = json::array();
    const std::size_t count = std::min(entries.size(), max_items);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& e = entries[i];
        arr.push_back({
            {"severity", std::string(lixteen::workbench::DiagnosticSeverityLabel(e.severity))},
            {"code", e.code},
            {"title", e.title},
            {"detail", e.detail},
            {"location", e.location},
            {"item_uuid", e.target.item_uuid},
        });
    }
    return arr;
}

json ParseArgsObject(std::string_view args_json)
{
    if (args_json.empty())
    {
        return json::object();
    }
    json parsed = json::parse(args_json.begin(), args_json.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        return json::object();
    }
    return parsed;
}

struct PaginationParams
{
    std::size_t offset = 0;
    std::size_t limit  = 25;
};

PaginationParams ParsePaginationRequest(
    const json& args, std::size_t default_limit, std::size_t max_limit)
{
    PaginationParams p;
    p.limit = default_limit;
    if (args.contains("offset") && args["offset"].is_number())
    {
        const double raw = args["offset"].get<double>();
        if (std::isfinite(raw) && raw > 0.0)
        {
            p.offset = static_cast<std::size_t>(raw);
        }
    }
    if (args.contains("limit") && args["limit"].is_number())
    {
        const double raw = args["limit"].get<double>();
        if (std::isfinite(raw) && raw >= 1.0)
        {
            p.limit = (std::min)(max_limit, static_cast<std::size_t>(raw));
        }
    }
    return p;
}

std::size_t ParseClampedPositiveInt(
    const json& args, const char* key, std::size_t default_val, std::size_t min_val, std::size_t max_val)
{
    if (args.contains(key) && args[key].is_number())
    {
        const double raw = args[key].get<double>();
        if (std::isfinite(raw) && raw >= static_cast<double>(min_val))
        {
            return (std::min)(max_val, static_cast<std::size_t>(raw));
        }
        return min_val;
    }
    return default_val;
}

json BuildPaginationJson(
    std::size_t offset, std::size_t limit, std::size_t returned, std::size_t total_matched)
{
    return json{
        {"offset", offset},
        {"limit", limit},
        {"returned", returned},
        {"total_matched", total_matched},
        {"has_more", (offset + returned) < total_matched},
    };
}

json SliceJsonArray(const json& items, std::size_t offset, std::size_t limit)
{
    json out = json::array();
    if (!items.is_array() || offset >= items.size() || limit == 0)
    {
        return out;
    }
    const std::size_t end = (std::min)(items.size(), offset + limit);
    for (std::size_t i = offset; i < end; ++i)
    {
        out.push_back(items[i]);
    }
    return out;
}

std::string HandleGetDesignOverview(const DesignEvidenceSnapshot& snap)
{
    json root = json::parse(BuildCompactDesignOverviewJson(snap), nullptr, false);
    if (root.is_discarded())
    {
        return BuildCompactDesignOverviewJson(snap);
    }

    int dangling_cnt = 0;
    for (const auto& sym : snap.sch_symbols)
    {
        if (sym.is_power || (!sym.ref_des.empty() && sym.ref_des[0] == '#'))
        {
            continue;
        }
        for (const auto& p : sym.pins)
        {
            if (p.dangling)
            {
                ++dangling_cnt;
            }
        }
    }
    root["dangling_pin_count"]      = dangling_cnt;
    root["sheet_load_summary"]      = BuildSheetLoadSummaryJson(snap);
    root["pcb_zone_count"]          = snap.pcb_zone_count;
    root["pcb_unfilled_zone_count"] = snap.pcb_unfilled_zone_count;
    if (snap.board_width_mm > 0.0 && snap.board_height_mm > 0.0)
    {
        root["board_outline_mm"] = {
            {"width_mm", Round3(snap.board_width_mm)},
            {"height_mm", Round3(snap.board_height_mm)},
        };
    }

    if (!snap.erc_entries.empty())
    {
        root["erc_sample"] = DiagnosticsSummaryArray(snap.erc_entries, 12);
    }
    if (!snap.drc_entries.empty())
    {
        root["drc_sample"] = DiagnosticsSummaryArray(snap.drc_entries, 12);
    }
    if (!snap.import_entries.empty())
    {
        root["import_diag_sample"] = DiagnosticsSummaryArray(snap.import_entries, 12);
    }
    return root.dump();
}

std::string HandleQuerySimilarNetsAndParity(const DesignEvidenceSnapshot& snap, const json& args)
{
    const PaginationParams page = ParsePaginationRequest(args, 50, 200);
    json similar_pairs = json::array();
    for (std::size_t i = 0; i < snap.sch_nets.size(); ++i)
    {
        for (std::size_t j = i + 1; j < snap.sch_nets.size(); ++j)
        {
            const auto& na = snap.sch_nets[i];
            const auto& nb = snap.sch_nets[j];
            if (ShouldExcludeNetPair(na.net_name, nb.net_name))
            {
                continue;
            }
            if (IsCharConfusionMatch(na.net_name, nb.net_name))
            {
                similar_pairs.push_back({
                    {"net_a", na.net_name},
                    {"net_a_code", na.net_code},
                    {"net_a_pin_count", na.pin_count},
                    {"net_a_is_power", na.is_power_rail},
                    {"net_b", nb.net_name},
                    {"net_b_code", nb.net_code},
                    {"net_b_pin_count", nb.pin_count},
                    {"net_b_is_power", nb.is_power_rail},
                    {"reason", "normalized_or_confusion_match_different_net_id"},
                });
            }
        }
    }

    json single_node_nets = json::array();
    json powerSourceReview = json::array();
    json signalDriverReview = json::array();
    json i2c_candidates   = json::array();
    for (const auto& net : snap.sch_nets)
    {
        if (net.net_name.empty())
        {
            continue;
        }
        // Preserve the compiled identity. Name heuristics only select candidates
        // for review; no virtual net joins or inferred external supply/drive.
        const bool powerCandidate = net.is_power_rail || LooksLikePowerNetName(net.net_name);
        if (net.driver_count == 0 && (powerCandidate || net.pin_count > 1))
        {
            json refs = json::array();
            for (const auto& node : net.nodes)
                refs.push_back({{"ref", node.ref_des}, {"pin", node.pin_number},
                                {"sheet", node.sheet_path}, {"type", node.electrical_type}});
            auto& entries = powerCandidate ? powerSourceReview : signalDriverReview;
            entries.push_back({{"net_name", net.net_name}, {"net_code", net.net_code},
                               {"pins", refs}, {"pin_count", net.pin_count}, {"driver_count", net.driver_count},
                               {"status", "needs_review"}});
        }
        if (net.pin_count == 1 && !net.nodes.empty())
        {
            const auto& n0 = net.nodes.front();
            single_node_nets.push_back({
                {"net_name", net.net_name},
                {"net_code", net.net_code},
                {"ref_des", n0.ref_des},
                {"pin_number", n0.pin_number},
                {"pin_name", n0.pin_name},
                {"symbol_uuid", n0.symbol_uuid},
                {"sheet_path", n0.sheet_path},
                {"x_mm", Round3(n0.x_mm)},
                {"y_mm", Round3(n0.y_mm)},
            });
        }
        if (ContainsAsciiICase(net.net_name, "sda") || ContainsAsciiICase(net.net_name, "scl") ||
            ContainsAsciiICase(net.net_name, "i2c"))
        {
            bool has_resistor = false;
            json connected_refs = json::array();
            for (const auto& node : net.nodes)
            {
                if (IsResistorRef(node.ref_des))
                {
                    has_resistor = true;
                }
                connected_refs.push_back(node.ref_des + "." + node.pin_number);
            }
            i2c_candidates.push_back({
                {"net_name", net.net_name},
                {"has_resistor_pullup_candidate", has_resistor},
                {"connected_pins", connected_refs},
            });
        }
    }

    // Schematic vs PCB parity
    std::unordered_map<std::string, const SchSymbolEvidence*> sch_by_ref;
    for (const auto& sym : snap.sch_symbols)
    {
        if (sym.is_power || sym.is_dnp || sym.ref_des.empty())
        {
            continue;
        }
        if (!sym.ref_des.empty() && sym.ref_des[0] == '#')
        {
            continue;
        }
        sch_by_ref[sym.ref_des] = &sym;
    }

    std::unordered_map<std::string, const PcbFootprintEvidence*> pcb_by_ref;
    for (const auto& fp : snap.pcb_footprints)
    {
        if (fp.is_dnp || fp.ref_des.empty())
        {
            continue;
        }
        pcb_by_ref[fp.ref_des] = &fp;
    }

    json missing_on_pcb      = json::array();
    json extra_on_pcb        = json::array();
    json pin_net_mismatches  = json::array();
    json dangling_pins       = json::array();
    json footprint_anomalies = json::array();

    for (const auto& [ref, sym] : sch_by_ref)
    {
        int bga_ball_pins = 0;
        std::set<std::string> unique_sch_pins;
        for (const auto& pin : sym->pins)
        {
            if (!pin.pin_number.empty())
            {
                unique_sch_pins.insert(pin.pin_number);
                if (LooksLikeBgaBallNumber(pin.pin_number))
                {
                    ++bga_ball_pins;
                }
            }
            if (pin.dangling)
            {
                dangling_pins.push_back({
                    {"ref_des", ref},
                    {"pin_number", pin.pin_number},
                    {"pin_name", pin.pin_name},
                    {"electrical_type", pin.electrical_type},
                    {"net_name", pin.net_name},
                    {"symbol_uuid", sym->uuid},
                    {"sheet_path", sym->sheet_path},
                    {"x_mm", Round3(pin.x_mm)},
                    {"y_mm", Round3(pin.y_mm)},
                });
            }
        }

        if (sym->footprint.empty() && !sym->is_dnp && !sym->is_power)
        {
            footprint_anomalies.push_back({
                {"ref_des", ref},
                {"anomaly_type", "missing_footprint_field"},
                {"value", sym->value},
                {"detail", "原理图器件缺少 Footprint 封装关联字段"},
                {"symbol_uuid", sym->uuid},
            });
        }

        const bool schSuggestsBga =
            (bga_ball_pins >= 4) ||
            ContainsBgaPackageHint(sym->value) ||
            ContainsBgaPackageHint(sym->mpn) ||
            ContainsBgaPackageHint(sym->lib_id);
        if (schSuggestsBga && ContainsNonBgaLeadedOrQfnPkg(sym->footprint))
        {
            footprint_anomalies.push_back({
                {"ref_des", ref},
                {"anomaly_type", "bga_mapped_as_qfn_or_leaded"},
                {"value", sym->value},
                {"mpn", sym->mpn},
                {"sch_footprint", sym->footprint},
                {"bga_ball_pin_count", bga_ball_pins},
                {"detail", "器件参数或 BGA 球号 (A1/B2...) 指示为 BGA/WLCSP 封装，但原理图关联封装却为 QFN/DFN/SOP/QFP"},
                {"symbol_uuid", sym->uuid},
            });
        }

        const auto it = pcb_by_ref.find(ref);
        if (it != pcb_by_ref.end())
        {
            const PcbFootprintEvidence* fp = it->second;
            if (schSuggestsBga && ContainsNonBgaLeadedOrQfnPkg(fp->fpid))
            {
                footprint_anomalies.push_back({
                    {"ref_des", ref},
                    {"anomaly_type", "bga_mapped_as_qfn_or_leaded_on_pcb"},
                    {"value", sym->value},
                    {"pcb_fpid", fp->fpid},
                    {"bga_ball_pin_count", bga_ball_pins},
                    {"detail", "器件实为 BGA/WLCSP，但 PCB 上放置了 QFN/DFN/SOP/QFP 类封装，极易导致焊盘完全错误与面积暴涨"},
                    {"footprint_uuid", fp->uuid},
                });
            }
            if (unique_sch_pins.size() >= 8 && !fp->pads.empty())
            {
                std::set<std::string> unique_pcb_pads;
                for (const auto& pad : fp->pads)
                {
                    if (!pad.pad_number.empty())
                    {
                        unique_pcb_pads.insert(pad.pad_number);
                    }
                }
                const int schCnt = static_cast<int>(unique_sch_pins.size());
                const int pcbCnt = static_cast<int>(unique_pcb_pads.size());
                if (schCnt >= pcbCnt + 4 || pcbCnt >= schCnt + 8)
                {
                    footprint_anomalies.push_back({
                        {"ref_des", ref},
                        {"anomaly_type", "pin_pad_count_mismatch"},
                        {"sch_pin_count", schCnt},
                        {"pcb_pad_count", pcbCnt},
                        {"pcb_fpid", fp->fpid},
                        {"detail", "原理图引脚数量与 PCB 焊盘数量差异显著，疑似封装选型错误或引脚映射遗漏"},
                        {"footprint_uuid", fp->uuid},
                    });
                }
            }
        }
    }

    if (snap.schematic_present && snap.pcb_present)
    {
        for (const auto& [ref, sym] : sch_by_ref)
        {
            const auto it = pcb_by_ref.find(ref);
            if (it == pcb_by_ref.end())
            {
                missing_on_pcb.push_back({
                    {"ref_des", ref},
                    {"value", sym->value},
                    {"footprint", sym->footprint},
                    {"symbol_uuid", sym->uuid},
                    {"x_mm", Round3(sym->x_mm)},
                    {"y_mm", Round3(sym->y_mm)},
                });
                continue;
            }

            const PcbFootprintEvidence* fp = it->second;
            std::unordered_map<std::string, const PcbPadEvidence*> pads_by_num;
            for (const auto& pad : fp->pads)
            {
                if (!pad.pad_number.empty())
                {
                    pads_by_num[pad.pad_number] = &pad;
                }
            }
            for (const auto& pin : sym->pins)
            {
                const auto pit = pads_by_num.find(pin.pin_number);
                if (pit == pads_by_num.end())
                {
                    continue;
                }
                const PcbPadEvidence* pad = pit->second;
                if (pin.net_name != pad->net_name && !(pin.net_name.empty() && pad->net_name.empty()))
                {
                    pin_net_mismatches.push_back({
                        {"ref_des", ref},
                        {"pin_number", pin.pin_number},
                        {"sch_net", pin.net_name},
                        {"pcb_net", pad->net_name},
                        {"symbol_uuid", sym->uuid},
                        {"footprint_uuid", fp->uuid},
                        {"pcb_pad_uuid", pad->uuid},
                    });
                }
            }
        }

        for (const auto& [ref, fp] : pcb_by_ref)
        {
            if (sch_by_ref.find(ref) == sch_by_ref.end())
            {
                extra_on_pcb.push_back({
                    {"ref_des", ref},
                    {"value", fp->value},
                    {"fpid", fp->fpid},
                    {"footprint_uuid", fp->uuid},
                    {"x_mm", Round3(fp->x_mm)},
                    {"y_mm", Round3(fp->y_mm)},
                });
            }
        }
    }

    const json paged_similar   = SliceJsonArray(similar_pairs, page.offset, page.limit);
    const json paged_single    = SliceJsonArray(single_node_nets, page.offset, page.limit);
    const auto pagedPower  = SliceJsonArray(powerSourceReview, page.offset, page.limit);
    const auto pagedSignal = SliceJsonArray(signalDriverReview, page.offset, page.limit);
    const json paged_i2c       = SliceJsonArray(i2c_candidates, page.offset, page.limit);
    const json paged_missing   = SliceJsonArray(missing_on_pcb, page.offset, page.limit);
    const json paged_extra     = SliceJsonArray(extra_on_pcb, page.offset, page.limit);
    const json paged_mismatch  = SliceJsonArray(pin_net_mismatches, page.offset, page.limit);
    const json paged_dangling  = SliceJsonArray(dangling_pins, page.offset, page.limit);
    const json paged_anomalies = SliceJsonArray(footprint_anomalies, page.offset, page.limit);

    const bool has_more =
        (page.offset + paged_similar.size() < similar_pairs.size()) ||
        (page.offset + paged_single.size() < single_node_nets.size()) ||
        (page.offset + pagedPower.size() < powerSourceReview.size()) ||
        (page.offset + pagedSignal.size() < signalDriverReview.size()) ||
        (page.offset + paged_i2c.size() < i2c_candidates.size()) ||
        (page.offset + paged_missing.size() < missing_on_pcb.size()) ||
        (page.offset + paged_extra.size() < extra_on_pcb.size()) ||
        (page.offset + paged_mismatch.size() < pin_net_mismatches.size()) ||
        (page.offset + paged_dangling.size() < dangling_pins.size()) ||
        (page.offset + paged_anomalies.size() < footprint_anomalies.size());

    json result = {
        {"similar_split_net_candidates", paged_similar},
        {"single_node_nets", paged_single},
        {"power_source_review", pagedPower},
        {"signal_driver_review", pagedSignal},
        {"connectivity_scope", {{"net_count", snap.sch_nets.size()}, {"schematic_present", snap.schematic_present},
            {"limitations", "仅按当前网表筛查候选。需核对实装、使能、接插件、开漏、双向、偏置和合法 NC。未验证铜连接或实测。"}}},
        {"dangling_pins", paged_dangling},
        {"i2c_pullup_candidates", paged_i2c},
        {"footprint_anomalies", paged_anomalies},
        {"schematic_sheet_loads", BuildSheetLoadSummaryJson(snap)},
        {"sch_pcb_parity", {
            {"schematic_present", snap.schematic_present},
            {"pcb_present", snap.pcb_present},
            {"missing_on_pcb", paged_missing},
            {"extra_on_pcb", paged_extra},
            {"pin_net_mismatches", paged_mismatch},
        }},
        {"pagination", {
            {"offset", page.offset},
            {"limit", page.limit},
            {"has_more", has_more},
            {"totals", {
                {"similar_split_net_candidates", similar_pairs.size()},
                {"single_node_nets", single_node_nets.size()},
                {"power_source_review", powerSourceReview.size()},
                {"signal_driver_review", signalDriverReview.size()},
                {"dangling_pins", dangling_pins.size()},
                {"i2c_pullup_candidates", i2c_candidates.size()},
                {"footprint_anomalies", footprint_anomalies.size()},
                {"missing_on_pcb", missing_on_pcb.size()},
                {"extra_on_pcb", extra_on_pcb.size()},
                {"pin_net_mismatches", pin_net_mismatches.size()},
            }},
        }},
    };
    return result.dump();
}

std::string HandleQueryNetTopology(const DesignEvidenceSnapshot& snap, const json& args)
{
    const PaginationParams page = ParsePaginationRequest(args, 25, 100);
    std::set<std::string> requested_exact;
    if (args.contains("net_names") && args["net_names"].is_array())
    {
        for (const auto& item : args["net_names"])
        {
            if (item.is_string())
            {
                requested_exact.insert(ToLowerAscii(item.get<std::string>()));
            }
        }
    }
    const std::string substr =
        (args.contains("substring") && args["substring"].is_string())
            ? args["substring"].get<std::string>()
            : std::string();

    auto matchesFilter = [&](std::string_view name)
    {
        if (!requested_exact.empty())
        {
            return requested_exact.count(ToLowerAscii(name)) > 0;
        }
        if (!substr.empty())
        {
            return ContainsAsciiICase(name, substr);
        }
        return true;
    };

    std::vector<const SchNetEvidence*> matched_sch;
    std::set<std::string>              non_empty_sch_nets;
    for (const auto& net : snap.sch_nets)
    {
        if (net.pin_count > 0)
        {
            non_empty_sch_nets.insert(ToLowerAscii(net.net_name));
        }
    }
    std::set<std::string> seen_sch_nets;
    for (const auto& net : snap.sch_nets)
    {
        if (!matchesFilter(net.net_name))
        {
            continue;
        }
        const std::string low_name = ToLowerAscii(net.net_name);
        // Drop duplicate 0-pin ghost schematic net entries when a real connected net of the same name exists.
        if (net.pin_count == 0 && non_empty_sch_nets.count(low_name) > 0)
        {
            continue;
        }
        if (net.pin_count == 0 && !seen_sch_nets.insert(low_name).second)
        {
            continue;
        }
        matched_sch.push_back(&net);
    }

    json sch_out = json::array();
    if (page.offset < matched_sch.size())
    {
        const std::size_t end = (std::min)(matched_sch.size(), page.offset + page.limit);
        for (std::size_t i = page.offset; i < end; ++i)
        {
            const SchNetEvidence& net = *matched_sch[i];
            json nodes_json = json::array();
            for (const auto& n : net.nodes)
            {
                nodes_json.push_back({
                    {"ref_des", n.ref_des},
                    {"pin_number", n.pin_number},
                    {"pin_name", n.pin_name},
                    {"electrical_type", n.electrical_type},
                    {"symbol_uuid", n.symbol_uuid},
                    {"sheet_path", n.sheet_path},
                    {"x_mm", Round3(n.x_mm)},
                    {"y_mm", Round3(n.y_mm)},
                });
            }
            sch_out.push_back({
                {"net_name", net.net_name},
                {"net_code", net.net_code},
                {"is_power_rail", net.is_power_rail},
                {"power_name_candidate", LooksLikePowerNetName(net.net_name)},
                {"pin_count", net.pin_count},
                {"driver_count", net.driver_count},
                {"sheets", net.sheets},
                {"nodes", nodes_json},
            });
        }
    }

    std::vector<const PcbNetGeometryEvidence*> matched_pcb;
    for (const auto& pnet : snap.pcb_nets)
    {
        if (matchesFilter(pnet.net_name))
        {
            matched_pcb.push_back(&pnet);
        }
    }

    json pcb_out = json::array();
    if (page.offset < matched_pcb.size())
    {
        const std::size_t end = (std::min)(matched_pcb.size(), page.offset + page.limit);
        for (std::size_t i = page.offset; i < end; ++i)
        {
            const PcbNetGeometryEvidence& pnet = *matched_pcb[i];
            pcb_out.push_back({
                {"net_name", pnet.net_name},
                {"net_code", pnet.net_code},
                {"pad_count", pnet.pad_count},
                {"track_segment_count", pnet.track_segment_count},
                {"via_count", pnet.via_count},
                {"zone_count", pnet.zone_count},
                {"total_track_length_mm", Round3(pnet.total_track_length_mm)},
                {"min_track_width_mm", Round3(pnet.min_track_width_mm)},
                {"max_track_width_mm", Round3(pnet.max_track_width_mm)},
                {"min_via_drill_mm", Round3(pnet.min_via_drill_mm)},
                {"layers", pnet.layers},
                {"sample_item_uuid", pnet.sample_item_uuid},
                {"sample_layer_id", pnet.sample_layer_id},
                {"sample_x_mm", Round3(pnet.sample_x_mm)},
                {"sample_y_mm", Round3(pnet.sample_y_mm)},
            });
        }
    }

    return json({
        {"schematic_nets", sch_out},
        {"pcb_nets", pcb_out},
        {"schematic_nets_pagination", BuildPaginationJson(page.offset, page.limit, sch_out.size(), matched_sch.size())},
        {"pcb_nets_pagination", BuildPaginationJson(page.offset, page.limit, pcb_out.size(), matched_pcb.size())},
    }).dump();
}

std::string HandleQueryComponentDetails(const DesignEvidenceSnapshot& snap, const json& args)
{
    const PaginationParams page = ParsePaginationRequest(args, 20, 100);
    const std::size_t max_pins = ParseClampedPositiveInt(args, "max_pins_per_component", 128, 8, 1024);

    std::set<std::string> requested_refs;
    if (args.contains("ref_des_list") && args["ref_des_list"].is_array())
    {
        for (const auto& item : args["ref_des_list"])
        {
            if (item.is_string())
            {
                requested_refs.insert(ToLowerAscii(item.get<std::string>()));
            }
        }
    }
    const std::string substr =
        (args.contains("substring") && args["substring"].is_string())
            ? args["substring"].get<std::string>()
            : std::string();

    auto matchesRef = [&](const SchSymbolEvidence& sym)
    {
        if (!requested_refs.empty())
        {
            return requested_refs.count(ToLowerAscii(sym.ref_des)) > 0;
        }
        if (!substr.empty())
        {
            return ContainsAsciiICase(sym.ref_des, substr) ||
                   ContainsAsciiICase(sym.value, substr);
        }
        return !sym.is_power;
    };

    std::unordered_map<std::string, const PcbFootprintEvidence*> pcb_by_ref;
    for (const auto& fp : snap.pcb_footprints)
    {
        pcb_by_ref[fp.ref_des] = &fp;
    }

    std::vector<const SchSymbolEvidence*> matched_syms;
    for (const auto& sym : snap.sch_symbols)
    {
        if (matchesRef(sym))
        {
            matched_syms.push_back(&sym);
        }
    }

    json items = json::array();
    const std::size_t start = page.offset;
    const std::size_t end   = (start < matched_syms.size())
                                  ? (std::min)(matched_syms.size(), start + page.limit)
                                  : start;
    for (std::size_t i = start; i < end; ++i)
    {
        const SchSymbolEvidence& sym = *matched_syms[i];

        json pins_json = json::array();
        const std::size_t total_pins = sym.pins.size();
        const std::size_t pin_cap    = (std::min)(total_pins, max_pins);
        for (std::size_t pi = 0; pi < pin_cap; ++pi)
        {
            const auto& p = sym.pins[pi];
            pins_json.push_back({
                {"pin_number", p.pin_number},
                {"pin_name", p.pin_name},
                {"electrical_type", p.electrical_type},
                {"net_name", p.net_name},
                {"dangling", p.dangling},
            });
        }

        json obj = {
            {"ref_des", sym.ref_des},
            {"value", sym.value},
            {"lib_id", sym.lib_id},
            {"footprint", sym.footprint},
            {"mpn", sym.mpn},
            {"datasheet", sym.datasheet},
            {"is_dnp", sym.is_dnp},
            {"is_power", sym.is_power},
            {"symbol_uuid", sym.uuid},
            {"sheet_path", sym.sheet_path},
            {"sheet_human_path", sym.sheet_human_path},
            {"x_mm", Round3(sym.x_mm)},
            {"y_mm", Round3(sym.y_mm)},
            {"total_pin_count", total_pins},
            {"pins_truncated", pin_cap < total_pins},
            {"pins", pins_json},
        };

        if (const auto fp_it = pcb_by_ref.find(sym.ref_des); fp_it != pcb_by_ref.end())
        {
            const PcbFootprintEvidence* fp = fp_it->second;
            json pads_json = json::array();
            std::set<std::string> power_nets;
            for (const auto& pad : fp->pads)
            {
                pads_json.push_back({
                    {"pad_number", pad.pad_number},
                    {"net_name", pad.net_name},
                    {"uuid", pad.uuid},
                    {"x_mm", Round3(pad.x_mm)},
                    {"y_mm", Round3(pad.y_mm)},
                });
                if (!pad.net_name.empty() && !LooksLikeGroundNetName(pad.net_name) &&
                    LooksLikePowerNetName(pad.net_name))
                {
                    power_nets.insert(pad.net_name);
                }
            }

            json cap_distances = json::array();
            for (const std::string& pnet : power_nets)
            {
                std::vector<const PcbPadEvidence*> ic_pwr_pads;
                for (const auto& pad : fp->pads)
                {
                    if (pad.net_name == pnet)
                    {
                        ic_pwr_pads.push_back(&pad);
                    }
                }

                double      best_dist          = -1.0;
                double      best_center_dist   = -1.0;
                bool        best_reversed      = false;
                std::string best_ic_pin;
                std::string best_cap;
                std::string best_cap_val;
                std::string best_cap_uuid;

                for (const auto& cand_fp : snap.pcb_footprints)
                {
                    if (cand_fp.ref_des == fp->ref_des ||
                        !IsCapacitorRefOrValue(cand_fp.ref_des, cand_fp.value))
                    {
                        continue;
                    }
                    std::vector<const PcbPadEvidence*> cap_pwr_pads;
                    std::vector<const PcbPadEvidence*> cap_gnd_pads;
                    for (const auto& cpad : cand_fp.pads)
                    {
                        if (cpad.net_name == pnet)
                        {
                            cap_pwr_pads.push_back(&cpad);
                        }
                        else if (!cpad.net_name.empty() && LooksLikeGroundNetName(cpad.net_name))
                        {
                            cap_gnd_pads.push_back(&cpad);
                        }
                    }
                    if (cap_pwr_pads.empty())
                    {
                        continue;
                    }

                    const double center_dist =
                        std::hypot(cand_fp.x_mm - fp->x_mm, cand_fp.y_mm - fp->y_mm);
                    double      eff_dist      = center_dist;
                    std::string near_ic_pin;
                    bool        is_reversed   = false;

                    if (!ic_pwr_pads.empty())
                    {
                        double min_p2p = 1e9;
                        for (const auto* ip : ic_pwr_pads)
                        {
                            for (const auto* cp : cap_pwr_pads)
                            {
                                const double d = std::hypot(cp->x_mm - ip->x_mm, cp->y_mm - ip->y_mm);
                                if (d < min_p2p)
                                {
                                    min_p2p     = d;
                                    near_ic_pin = ip->pad_number;
                                }
                            }
                        }
                        if (min_p2p < 1e8)
                        {
                            eff_dist = min_p2p;
                            if (!cap_gnd_pads.empty())
                            {
                                double min_g2p = 1e9;
                                for (const auto* ip : ic_pwr_pads)
                                {
                                    for (const auto* gp : cap_gnd_pads)
                                    {
                                        const double dg = std::hypot(gp->x_mm - ip->x_mm, gp->y_mm - ip->y_mm);
                                        if (dg < min_g2p)
                                        {
                                            min_g2p = dg;
                                        }
                                    }
                                }
                                if (min_g2p + 0.15 < min_p2p)
                                {
                                    is_reversed = true;
                                }
                            }
                        }
                    }

                    if (best_dist < 0.0 || eff_dist < best_dist)
                    {
                        best_dist        = eff_dist;
                        best_center_dist = center_dist;
                        best_reversed    = is_reversed;
                        best_ic_pin      = near_ic_pin;
                        best_cap         = cand_fp.ref_des;
                        best_cap_val     = cand_fp.value;
                        best_cap_uuid    = cand_fp.uuid;
                    }
                }
                if (best_dist >= 0.0)
                {
                    cap_distances.push_back({
                        {"power_net", pnet},
                        {"ic_pin", best_ic_pin},
                        {"nearest_cap_ref", best_cap},
                        {"nearest_cap_value", best_cap_val},
                        {"nearest_cap_uuid", best_cap_uuid},
                        {"distance_mm", Round3(best_dist)},
                        {"pad_to_pad_mm", Round3(best_dist)},
                        {"center_distance_mm", Round3(best_center_dist)},
                        {"reversed_polarity", best_reversed},
                    });
                }
            }

            obj["pcb_footprint"] = {
                {"uuid", fp->uuid},
                {"fpid", fp->fpid},
                {"layer", fp->layer_name},
                {"x_mm", Round3(fp->x_mm)},
                {"y_mm", Round3(fp->y_mm)},
                {"angle_deg", Round3(fp->angle_deg)},
                {"bbox_width_mm", Round3(fp->bbox_width_mm)},
                {"bbox_height_mm", Round3(fp->bbox_height_mm)},
                {"pads", pads_json},
                {"nearest_decoupling_caps", cap_distances},
            };
        }

        items.push_back(std::move(obj));
    }

    return json({
        {"components", items},
        {"pagination", BuildPaginationJson(page.offset, page.limit, items.size(), matched_syms.size())},
    }).dump();
}

std::string HandleQueryPcbLayoutAndDfm(const DesignEvidenceSnapshot& snap, const json& args)
{
    const PaginationParams page = ParsePaginationRequest(args, 50, 200);
    json narrow_power_nets        = json::array();
    json power_rail_summary       = json::array();
    json unrouted_nets            = json::array();
    json diff_pair_candidates     = json::array();
    json footprint_overlaps_oob   = json::array();

    struct DiffPairSide
    {
        const PcbNetGeometryEvidence* pos = nullptr;
        const PcbNetGeometryEvidence* neg = nullptr;
    };
    std::map<std::string, DiffPairSide> diff_stems;

    for (const auto& pnet : snap.pcb_nets)
    {
        if (pnet.net_name.empty())
        {
            continue;
        }
        if (LooksLikePowerNetName(pnet.net_name))
        {
            const bool is_gnd = LooksLikeGroundNetName(pnet.net_name);
            const bool single_via_bottleneck =
                !is_gnd && pnet.via_count == 1 && pnet.total_track_length_mm > 3.0;
            power_rail_summary.push_back({
                {"net_name", pnet.net_name},
                {"is_ground", is_gnd},
                {"pad_count", pnet.pad_count},
                {"track_segment_count", pnet.track_segment_count},
                {"via_count", pnet.via_count},
                {"zone_count", pnet.zone_count},
                {"min_track_width_mm", Round3(pnet.min_track_width_mm)},
                {"max_track_width_mm", Round3(pnet.max_track_width_mm)},
                {"total_track_length_mm", Round3(pnet.total_track_length_mm)},
                {"layers", pnet.layers},
                {"single_via_bottleneck", single_via_bottleneck},
                {"sample_item_uuid", pnet.sample_item_uuid},
                {"sample_x_mm", Round3(pnet.sample_x_mm)},
                {"sample_y_mm", Round3(pnet.sample_y_mm)},
            });
        }
        if (LooksLikePowerNetName(pnet.net_name) &&
            pnet.track_segment_count > 0 &&
            pnet.zone_count == 0 &&
            pnet.min_track_width_mm > 0.0 &&
            pnet.min_track_width_mm < 0.25)
        {
            narrow_power_nets.push_back({
                {"net_name", pnet.net_name},
                {"min_track_width_mm", Round3(pnet.min_track_width_mm)},
                {"total_track_length_mm", Round3(pnet.total_track_length_mm)},
                {"via_count", pnet.via_count},
                {"zone_count", pnet.zone_count},
                {"sample_item_uuid", pnet.sample_item_uuid},
                {"sample_x_mm", Round3(pnet.sample_x_mm)},
                {"sample_y_mm", Round3(pnet.sample_y_mm)},
            });
        }
        if (pnet.pad_count >= 2 && pnet.track_segment_count == 0 && pnet.zone_count == 0)
        {
            unrouted_nets.push_back({
                {"net_name", pnet.net_name},
                {"pad_count", pnet.pad_count},
                {"sample_item_uuid", pnet.sample_item_uuid},
                {"sample_x_mm", Round3(pnet.sample_x_mm)},
                {"sample_y_mm", Round3(pnet.sample_y_mm)},
            });
        }

        std::string dp_stem;
        int         dp_pol = 0;
        if (!LooksLikePowerNetName(pnet.net_name) && ExtractDiffPairStem(pnet.net_name, dp_stem, dp_pol))
        {
            auto& entry = diff_stems[dp_stem];
            if (dp_pol > 0 && entry.pos == nullptr)
            {
                entry.pos = &pnet;
            }
            else if (dp_pol < 0 && entry.neg == nullptr)
            {
                entry.neg = &pnet;
            }
        }
    }

    for (const auto& [stem, side] : diff_stems)
    {
        if (!side.pos || !side.neg)
        {
            continue;
        }
        const double len_a = side.pos->total_track_length_mm;
        const double len_b = side.neg->total_track_length_mm;
        diff_pair_candidates.push_back({
            {"stem", stem},
            {"net_p", side.pos->net_name},
            {"net_n", side.neg->net_name},
            {"length_p_mm", Round3(len_a)},
            {"length_n_mm", Round3(len_b)},
            {"length_delta_mm", Round3(std::abs(len_a - len_b))},
            {"vias_p", side.pos->via_count},
            {"vias_n", side.neg->via_count},
            {"layers_p", side.pos->layers},
            {"layers_n", side.neg->layers},
        });
    }

    enum class FootprintBoardSide
    {
        Unknown = 0,
        Top     = 1,
        Bottom  = 2
    };

    auto resolveFootprintSide = [](const PcbFootprintEvidence& f) -> FootprintBoardSide
    {
        if (!f.layer_name.empty())
        {
            std::string low;
            low.reserve(f.layer_name.size());
            for (char c : f.layer_name)
                low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));

            if (low == "f.cu" || low.rfind("f.", 0) == 0 || low == "top" || low.rfind("top", 0) == 0 ||
                low.rfind("front", 0) == 0)
            {
                return FootprintBoardSide::Top;
            }
            if (low == "b.cu" || low.rfind("b.", 0) == 0 || low == "bottom" || low.rfind("bot", 0) == 0 ||
                low.rfind("back", 0) == 0)
            {
                return FootprintBoardSide::Bottom;
            }
        }
        // Fallback to KiCad PCB_LAYER_ID (`F_Cu == 0`, `B_Cu == 2`, legacy `B_Cu == 31`)
        if (f.layer_id == 0)
            return FootprintBoardSide::Top;
        if (f.layer_id == 2 || f.layer_id == 31)
            return FootprintBoardSide::Bottom;
        return FootprintBoardSide::Unknown;
    };

    auto isExcludedNonCollidingFootprint = [](const PcbFootprintEvidence& f) -> bool
    {
        auto startsWithAlphaPrefix = [](std::string_view ref, std::string_view pfx) -> bool
        {
            if (ref.size() < pfx.size())
                return false;
            for (std::size_t k = 0; k < pfx.size(); ++k)
            {
                if (std::toupper(static_cast<unsigned char>(ref[k])) !=
                    std::toupper(static_cast<unsigned char>(pfx[k])))
                {
                    return false;
                }
            }
            return ref.size() == pfx.size() ||
                   std::isdigit(static_cast<unsigned char>(ref[pfx.size()])) ||
                   ref[pfx.size()] == '_' || ref[pfx.size()] == '*';
        };

        if (startsWithAlphaPrefix(f.ref_des, "TP") || startsWithAlphaPrefix(f.ref_des, "FID") ||
            startsWithAlphaPrefix(f.ref_des, "JP") || startsWithAlphaPrefix(f.ref_des, "SJ") ||
            startsWithAlphaPrefix(f.ref_des, "NT") || startsWithAlphaPrefix(f.ref_des, "LOGO") ||
            startsWithAlphaPrefix(f.ref_des, "G"))
        {
            return true;
        }
        if (ContainsAsciiICase(f.fpid, "testpoint") || ContainsAsciiICase(f.fpid, "test_point") ||
            ContainsAsciiICase(f.fpid, "fiducial") || ContainsAsciiICase(f.fpid, "solderjumper") ||
            ContainsAsciiICase(f.fpid, "solder_jumper") || ContainsAsciiICase(f.fpid, "nettie") ||
            ContainsAsciiICase(f.fpid, "net-tie") || ContainsAsciiICase(f.fpid, "net_tie") ||
            ContainsAsciiICase(f.fpid, "logo") || ContainsAsciiICase(f.fpid, "graphic") ||
            ContainsAsciiICase(f.fpid, "mousebite") ||
            ContainsAsciiICase(f.value, "fiducial") || ContainsAsciiICase(f.value, "testpoint") ||
            ContainsAsciiICase(f.value, "logo"))
        {
            return true;
        }
        return false;
    };

    struct FootprintCheckBox
    {
        double min_x         = 0.0;
        double min_y         = 0.0;
        double max_x         = 0.0;
        double max_y         = 0.0;
        bool   has_pad_crtyd = false;
    };

    auto computeFootprintCheckBox = [](const PcbFootprintEvidence& f) -> FootprintCheckBox
    {
        const double halfW = 0.5 * f.bbox_width_mm;
        const double halfH = 0.5 * f.bbox_height_mm;
        FootprintCheckBox box{f.x_mm - halfW, f.y_mm - halfH, f.x_mm + halfW, f.y_mm + halfH, false};

        // When pad coordinates/sizes are available, build a Courtyard-style copper envelope (IPC +0.15 mm)
        // clamped inside the outer bbox so wide silkscreen Ref/Value labels don't trigger false collisions!
        if (!f.pads.empty())
        {
            double pMinX = 1e9, pMinY = 1e9, pMaxX = -1e9, pMaxY = -1e9;
            int    validPads = 0;
            for (const auto& pd : f.pads)
            {
                const double sx = (pd.size_x_mm > 0.02) ? (0.5 * pd.size_x_mm) : 0.20;
                const double sy = (pd.size_y_mm > 0.02) ? (0.5 * pd.size_y_mm) : 0.20;
                pMinX = (std::min)(pMinX, pd.x_mm - sx);
                pMaxX = (std::max)(pMaxX, pd.x_mm + sx);
                pMinY = (std::min)(pMinY, pd.y_mm - sy);
                pMaxY = (std::max)(pMaxY, pd.y_mm + sy);
                ++validPads;
            }
            if (validPads > 0 && pMaxX >= pMinX && pMaxY >= pMinY)
            {
                constexpr double kCrtydMarginMm = 0.15;
                box.min_x         = (std::max)(box.min_x, pMinX - kCrtydMarginMm);
                box.max_x         = (std::min)(box.max_x, pMaxX + kCrtydMarginMm);
                box.min_y         = (std::max)(box.min_y, pMinY - kCrtydMarginMm);
                box.max_y         = (std::min)(box.max_y, pMaxY + kCrtydMarginMm);
                box.has_pad_crtyd = (box.max_x > box.min_x && box.max_y > box.min_y);
            }
        }
        return box;
    };

    const bool has_board_box = (snap.board_width_mm > 0.5 && snap.board_height_mm > 0.5);
    for (std::size_t i = 0; i < snap.pcb_footprints.size(); ++i)
    {
        const auto& fp = snap.pcb_footprints[i];
        if (fp.bbox_width_mm <= 0.0 || fp.bbox_height_mm <= 0.0)
        {
            continue;
        }
        const FootprintCheckBox box_i   = computeFootprintCheckBox(fp);
        const double            half_wi = 0.5 * fp.bbox_width_mm;
        const double            half_hi = 0.5 * fp.bbox_height_mm;
        if (has_board_box)
        {
            constexpr double kOobTolMm = 0.35;
            const double chkMinX = box_i.has_pad_crtyd ? box_i.min_x : (fp.x_mm - half_wi);
            const double chkMaxX = box_i.has_pad_crtyd ? box_i.max_x : (fp.x_mm + half_wi);
            const double chkMinY = box_i.has_pad_crtyd ? box_i.min_y : (fp.y_mm - half_hi);
            const double chkMaxY = box_i.has_pad_crtyd ? box_i.max_y : (fp.y_mm + half_hi);
            if (chkMinX < (snap.board_min_x_mm - kOobTolMm) ||
                chkMaxX > (snap.board_max_x_mm + kOobTolMm) ||
                chkMinY < (snap.board_min_y_mm - kOobTolMm) ||
                chkMaxY > (snap.board_max_y_mm + kOobTolMm))
            {
                footprint_overlaps_oob.push_back({
                    {"kind", "out_of_board_bounds"},
                    {"ref_a", fp.ref_des},
                    {"layer", fp.layer_name},
                    {"x_mm", Round3(fp.x_mm)},
                    {"y_mm", Round3(fp.y_mm)},
                    {"width_mm", Round3(fp.bbox_width_mm)},
                    {"height_mm", Round3(fp.bbox_height_mm)},
                    {"footprint_uuid", fp.uuid},
                });
            }
        }

        if (isExcludedNonCollidingFootprint(fp))
            continue;

        const FootprintBoardSide side_i = resolveFootprintSide(fp);
        if (side_i == FootprintBoardSide::Unknown)
            continue;

        for (std::size_t j = i + 1; j < snap.pcb_footprints.size(); ++j)
        {
            const auto& fq = snap.pcb_footprints[j];
            if (fq.bbox_width_mm <= 0.0 || fq.bbox_height_mm <= 0.0)
            {
                continue;
            }
            if (isExcludedNonCollidingFootprint(fq))
                continue;

            // Strict same-side board filter: NEVER report overlap between opposite sides (`F.Cu` vs `B.Cu`)!
            const FootprintBoardSide side_j = resolveFootprintSide(fq);
            if (side_j == FootprintBoardSide::Unknown || side_i != side_j)
            {
                continue;
            }

            const FootprintCheckBox box_j = computeFootprintCheckBox(fq);
            const bool              bothCrtyd = (box_i.has_pad_crtyd && box_j.has_pad_crtyd);
            const double minXi = bothCrtyd ? box_i.min_x : (fp.x_mm - half_wi);
            const double maxXi = bothCrtyd ? box_i.max_x : (fp.x_mm + half_wi);
            const double minYi = bothCrtyd ? box_i.min_y : (fp.y_mm - half_hi);
            const double maxYi = bothCrtyd ? box_i.max_y : (fp.y_mm + half_hi);

            const double half_wj = 0.5 * fq.bbox_width_mm;
            const double half_hj = 0.5 * fq.bbox_height_mm;
            const double minXj   = bothCrtyd ? box_j.min_x : (fq.x_mm - half_wj);
            const double maxXj   = bothCrtyd ? box_j.max_x : (fq.x_mm + half_wj);
            const double minYj   = bothCrtyd ? box_j.min_y : (fq.y_mm - half_hj);
            const double maxYj   = bothCrtyd ? box_j.max_y : (fq.y_mm + half_hj);

            const double ox = (std::min)(maxXi, maxXj) - (std::max)(minXi, minXj);
            const double oy = (std::min)(maxYi, maxYj) - (std::max)(minYi, minYj);
            const double minTol = bothCrtyd ? 0.10 : 0.35;
            if (ox > minTol && oy > minTol)
            {
                const std::string resolvedLayer =
                    !fp.layer_name.empty() ? fp.layer_name
                                           : (side_i == FootprintBoardSide::Top ? "F.Cu" : "B.Cu");
                footprint_overlaps_oob.push_back({
                    {"kind", bothCrtyd ? "footprint_courtyard_overlap" : "footprint_bbox_overlap"},
                    {"check_basis", bothCrtyd ? "courtyard_pad_envelope" : "heuristic_bbox"},
                    {"confidence", bothCrtyd ? "high" : "low"},
                    {"ref_a", fp.ref_des},
                    {"ref_b", fq.ref_des},
                    {"layer", resolvedLayer},
                    {"overlap_x_mm", Round3(ox)},
                    {"overlap_y_mm", Round3(oy)},
                    {"footprint_uuid", fp.uuid},
                });
            }
        }
    }

    json connector_esd_distances = json::array();
    for (const auto& fp : snap.pcb_footprints)
    {
        if (!IsConnectorRef(fp.ref_des))
        {
            continue;
        }
        double best_dist = -1.0;
        std::string best_ref;
        for (const auto& prot : snap.pcb_footprints)
        {
            if (prot.ref_des == fp.ref_des || !IsProtectionRefOrVal(prot.ref_des, prot.value))
            {
                continue;
            }
            const double dist = std::hypot(prot.x_mm - fp.x_mm, prot.y_mm - fp.y_mm);
            if (best_dist < 0.0 || dist < best_dist)
            {
                best_dist = dist;
                best_ref  = prot.ref_des;
            }
        }
        connector_esd_distances.push_back({
            {"connector_ref", fp.ref_des},
            {"connector_uuid", fp.uuid},
            {"angle_deg", Round3(fp.angle_deg)},
            {"nearest_protection_ref", best_ref},
            {"distance_mm", best_dist >= 0.0 ? json(Round3(best_dist)) : json(nullptr)},
        });
    }

    const json paged_narrow   = SliceJsonArray(narrow_power_nets, page.offset, page.limit);
    const json paged_rails    = SliceJsonArray(power_rail_summary, page.offset, page.limit);
    const json paged_unrouted = SliceJsonArray(unrouted_nets, page.offset, page.limit);
    const json paged_esd      = SliceJsonArray(connector_esd_distances, page.offset, page.limit);
    const json paged_diff     = SliceJsonArray(diff_pair_candidates, page.offset, page.limit);
    const json paged_oob      = SliceJsonArray(footprint_overlaps_oob, page.offset, page.limit);

    const bool has_more =
        (page.offset + paged_narrow.size() < narrow_power_nets.size()) ||
        (page.offset + paged_rails.size() < power_rail_summary.size()) ||
        (page.offset + paged_unrouted.size() < unrouted_nets.size()) ||
        (page.offset + paged_esd.size() < connector_esd_distances.size()) ||
        (page.offset + paged_diff.size() < diff_pair_candidates.size()) ||
        (page.offset + paged_oob.size() < footprint_overlaps_oob.size());

    json board_outline_obj = json::object();
    if (has_board_box)
    {
        board_outline_obj = {
            {"width_mm", Round3(snap.board_width_mm)},
            {"height_mm", Round3(snap.board_height_mm)},
            {"min_x_mm", Round3(snap.board_min_x_mm)},
            {"min_y_mm", Round3(snap.board_min_y_mm)},
            {"max_x_mm", Round3(snap.board_max_x_mm)},
            {"max_y_mm", Round3(snap.board_max_y_mm)},
        };
    }

    return json({
        {"pcb_present", snap.pcb_present},
        {"copper_layer_count", snap.copper_layer_count},
        {"board_outline_mm", board_outline_obj},
        {"zone_summary", {
            {"total_zones", snap.pcb_zone_count},
            {"unfilled_zones", snap.pcb_unfilled_zone_count},
        }},
        {"board_design_rules", {
            {"min_track_width_mm", Round3(snap.board_min_track_width_mm)},
            {"min_clearance_mm", Round3(snap.board_min_clearance_mm)},
            {"min_via_dia_mm", Round3(snap.board_min_via_dia_mm)},
            {"min_through_drill_mm", Round3(snap.board_min_through_drill_mm)},
        }},
        {"narrow_power_nets", paged_narrow},
        {"power_rail_summary", paged_rails},
        {"unrouted_nets", paged_unrouted},
        {"diff_pair_candidates", paged_diff},
        {"footprint_overlaps_or_oob", paged_oob},
        {"connector_esd_proximity", paged_esd},
        {"pagination", {
            {"offset", page.offset},
            {"limit", page.limit},
            {"has_more", has_more},
            {"totals", {
                {"narrow_power_nets", narrow_power_nets.size()},
                {"power_rail_summary", power_rail_summary.size()},
                {"unrouted_nets", unrouted_nets.size()},
                {"diff_pair_candidates", diff_pair_candidates.size()},
                {"footprint_overlaps_or_oob", footprint_overlaps_oob.size()},
                {"connector_esd_proximity", connector_esd_distances.size()},
            }},
        }},
    }).dump();
}

std::string HandleComputeHardwareFormula(const json& args)
{
    const std::string formula =
        args.contains("formula") && args["formula"].is_string()
            ? args["formula"].get<std::string>()
            : std::string();

    auto getFiniteOpt = [&](const char* key, double fallback) -> double
    {
        if (args.contains(key) && args[key].is_number())
        {
            const double v = args[key].get<double>();
            return std::isfinite(v) ? v : fallback;
        }
        return fallback;
    };

    if (formula == "feedback_divider")
    {
        if (!args.contains("vref_v") || !args["vref_v"].is_number() ||
            !args.contains("r_top_ohm") || !args["r_top_ohm"].is_number() ||
            !args.contains("r_bottom_ohm") || !args["r_bottom_ohm"].is_number())
        {
            return json({{"ok", false}, {"error", "feedback_divider requires vref_v, r_top_ohm, r_bottom_ohm"}}).dump();
        }
        const double vref    = args["vref_v"].get<double>();
        const double rtop    = args["r_top_ohm"].get<double>();
        const double rbot    = args["r_bottom_ohm"].get<double>();
        const double tol_pct = getFiniteOpt("tol_pct", 0.0);
        const double ifb_ua  = getFiniteOpt("ifb_ua", 0.0);
        if (!std::isfinite(vref) || !std::isfinite(rtop) || !std::isfinite(rbot) ||
            vref <= 0.0 || rtop < 0.0 || rbot <= 0.0 || tol_pct < 0.0 || tol_pct >= 50.0)
        {
            return json({{"ok", false}, {"error", "invalid non-finite or out-of-range divider parameter"}}).dump();
        }
        const double vnom = vref * (1.0 + rtop / rbot) + (ifb_ua * 1e-6) * rtop;
        const double frac = tol_pct / 100.0;
        const double vmin = vref * (1.0 + (rtop * (1.0 - frac)) / (rbot * (1.0 + frac))) +
                            (ifb_ua * 1e-6) * (rtop * (1.0 - frac));
        const double vmax = vref * (1.0 + (rtop * (1.0 + frac)) / (rbot * (1.0 - frac))) +
                            (ifb_ua * 1e-6) * (rtop * (1.0 + frac));
        return json({
            {"ok", true},
            {"formula", "feedback_divider"},
            {"vout_nominal_v", Round3(vnom)},
            {"vout_min_v", Round3(vmin)},
            {"vout_max_v", Round3(vmax)},
            {"divider_current_ua", Round3((vref / rbot) * 1e6)},
        }).dump();
    }

    if (formula == "ldo_thermal")
    {
        if (!args.contains("vin_v") || !args["vin_v"].is_number() ||
            !args.contains("vout_v") || !args["vout_v"].is_number() ||
            !args.contains("iout_a") || !args["iout_a"].is_number())
        {
            return json({{"ok", false}, {"error", "ldo_thermal requires vin_v, vout_v, iout_a"}}).dump();
        }
        const double vin    = args["vin_v"].get<double>();
        const double vout   = args["vout_v"].get<double>();
        const double iout   = args["iout_a"].get<double>();
        const double iq_ma  = getFiniteOpt("iq_ma", 0.0);
        const double rth_ja = getFiniteOpt("rth_ja_c_per_w", 0.0);
        const double ta_c   = getFiniteOpt("ta_c", 25.0);
        if (!std::isfinite(vin) || !std::isfinite(vout) || !std::isfinite(iout) ||
            vin <= 0.0 || vout < 0.0 || vin < vout || iout < 0.0 || iq_ma < 0.0)
        {
            return json({{"ok", false}, {"error", "invalid LDO thermal inputs"}}).dump();
        }
        const double pd_w = (vin - vout) * iout + vin * (iq_ma * 1e-3);
        json out = {
            {"ok", true},
            {"formula", "ldo_thermal"},
            {"dropout_v", Round3(vin - vout)},
            {"power_dissipation_w", Round3(pd_w)},
            {"note", "初筛功耗估算；实际结温依赖 PCB 铜箔与环境气流条件"},
        };
        if (rth_ja > 0.0)
        {
            out["tj_estimated_c"] = Round3(ta_c + pd_w * rth_ja);
        }
        return out.dump();
    }

    if (formula == "i2c_pullup")
    {
        if (!args.contains("vpullup_v") || !args["vpullup_v"].is_number() ||
            !args.contains("cb_pf") || !args["cb_pf"].is_number())
        {
            return json({{"ok", false}, {"error", "i2c_pullup requires vpullup_v and cb_pf"}}).dump();
        }
        const double vpu      = args["vpullup_v"].get<double>();
        const double cb_pf    = args["cb_pf"].get<double>();
        const double vol_max  = getFiniteOpt("vol_max_v", 0.4);
        const double iol_ma   = getFiniteOpt("iol_ma", 3.0);
        const double rp_act   = getFiniteOpt("rp_actual_ohm", 0.0);
        const std::string mode =
            args.contains("mode") && args["mode"].is_string()
                ? ToLowerAscii(args["mode"].get<std::string>())
                : "fast";
        if (!std::isfinite(vpu) || !std::isfinite(cb_pf) || vpu <= vol_max || cb_pf <= 0.0 || iol_ma <= 0.0)
        {
            return json({{"ok", false}, {"error", "invalid I2C pull-up parameters"}}).dump();
        }
        double tr_max_ns = 300.0;
        if (mode == "standard" || mode == "100k")
        {
            tr_max_ns = 1000.0;
        }
        else if (mode == "fast_plus" || mode == "1m")
        {
            tr_max_ns = 120.0;
        }
        const double rp_min = (vpu - vol_max) / (iol_ma * 1e-3);
        const double rp_max = (tr_max_ns * 1e-9) / (0.8473 * (cb_pf * 1e-12));
        json out = {
            {"ok", true},
            {"formula", "i2c_pullup"},
            {"mode", mode},
            {"tr_max_ns", tr_max_ns},
            {"rp_min_ohm", Round3(rp_min)},
            {"rp_max_ohm", Round3(rp_max)},
            {"feasible_window", rp_min <= rp_max},
        };
        if (rp_act > 0.0)
        {
            out["actual_in_window"] = (rp_act >= rp_min && rp_act <= rp_max);
            out["estimated_tr_ns"]  = Round3(0.8473 * rp_act * cb_pf * 1e-3);
        }
        return out.dump();
    }

    if (formula == "crystal_load")
    {
        if (!args.contains("c1_pf") || !args["c1_pf"].is_number() ||
            !args.contains("c2_pf") || !args["c2_pf"].is_number())
        {
            return json({{"ok", false}, {"error", "crystal_load requires c1_pf and c2_pf"}}).dump();
        }
        const double c1     = args["c1_pf"].get<double>();
        const double c2     = args["c2_pf"].get<double>();
        const double cstray = getFiniteOpt("cstray_pf", 3.0);
        if (!std::isfinite(c1) || !std::isfinite(c2) || !std::isfinite(cstray) ||
            c1 <= 0.0 || c2 <= 0.0 || cstray < 0.0)
        {
            return json({{"ok", false}, {"error", "invalid crystal capacitor values"}}).dump();
        }
        const double cl_eff = (c1 * c2) / (c1 + c2) + cstray;
        return json({
            {"ok", true},
            {"formula", "crystal_load"},
            {"cl_effective_pf", Round3(cl_eff)},
        }).dump();
    }

    return json({{"ok", false}, {"error", "unknown formula: " + formula}}).dump();
}

}  // namespace

const std::vector<HardwareReviewRuleSpec>& Canonical22ReviewRules()
{
    static const std::vector<HardwareReviewRuleSpec> kRules = {
        {"NET-01", "网络与连接", "网络命名、错拼与悬空分网", "排查相似网名/字符混淆意外分网、悬空标签(dangling_pins)、单节点孤网与跨页端口名称一致性，排除合理差分/配对后缀"},
        {"NET-02", "网络与连接", "网络用途与端到端信号路径", "沿连接器/限流/电平转换至主控核对方向与连接完整性，排查多输出驱动争用及无源电源入口缺PWR_FLAG"},
        {"NET-03", "网络与连接", "电平匹配、上下拉偏置与未用/极性引脚", "核对VOH/VOL与VIH/VIL兼容、boot/reset/strap默认上下拉、未用输入脚接法、热焊盘EPAD归属及MOS/二极管/三极管极性方向"},
        {"PWR-01", "电源与应力", "供电范围、降额与器件热/电应力", "核对绝对最大耐压、MLCC直流偏置降容与耐压降额、电阻功率、MOSFET Vds/Vgs裕量及LDO压差功耗结温"},
        {"PWR-02", "电源与应力", "EN/PG/复位极性与门限迟滞", "核对EN使能非悬空与UVLO阈值、开漏PG/INT上拉电源域、NRST滤波与复位防干扰门限"},
        {"PWR-03", "电源与应力", "反馈分压比与环路稳定性", "必须调compute_hardware_formula实算Rtop/Rbottom输出电压排查上下电阻反接，核对前馈Cff、COMP补偿及FB采样防干扰位置"},
        {"PWR-04", "电源与应力", "电感、功率管与输入/输出电容", "核对电感Isat/RMS、BST自举电容(跨BST-SW)耐压与连接、异步肖特基方向与耐压、输入/输出电容容值及电容ESR稳定性"},
        {"PWR-05", "电源与应力", "芯片局部去耦与参考电源滤波", "核对芯片每组VDD/VDDA/VREF+局部去耦电容配置，及PCB同网焊盘近距摆放、极性防反接与模拟滤波隔离"},
        {"PWR-06", "电源与应力", "上电/掉电/复位时序与防回灌", "检查多电源上电先后约束、EN依赖链、外设先上电经IO钳位向未上电芯片倒灌风险及ORing隔离"},
        {"IF-01", "接口与时钟", "I2C/SMBus开漏总线与上拉计算", "检查SDA/SCL上拉电源域一致性、多设备重复并联阻值过小与Rp_min/Rp_max计算区间"},
        {"IF-02", "接口与时钟", "UART/SPI/CAN/RS485/SWD控制接口", "核对UART TX/RX交叉(不强求上拉)、SPI片选上拉、CAN 120R/RS485偏置与SWD/JTAG调试引出完整性"},
        {"CLK-01", "接口与时钟", "晶体负载电容、振荡器与高速边沿", "调crystal_load验算C1/C2/Cstray匹配CL、核对PCB晶振靠脚距离、禁止下穿信号及源端阻尼匹配"},
        {"IF-03", "接口与时钟", "USB/以太网/DDR/ADC专用接口", "核对USB-C CC1/CC2各自独立5.1k下拉、VBUS耐压分压、差分长度差与耦合、ETH AC耦合/MDIO及ADC防超压驱动"},
        {"PCB-01", "PCB 与制造", "原理图—PCB一致性与封装形态校验", "核对缺漏/多余封装与网表映射，重点拦截BGA/WLCSP错建为QFN等封装灾难、越界碰撞及连接器插口朝向错误"},
        {"PCB-02", "PCB 与制造", "电源热环路、回流连续与布线承载", "检查Buck热环路、SW铜皮、2层整地割裂与4层回流过孔、电源细线瓶颈、单过孔大电流热点及敏感模拟隔离"},
        {"DFM-01", "PCB 与制造", "裸板线宽间距、孔径与未灌铜检查", "核对最小线宽间距/孔径是否触及板厂极限，拦截unfilled_zones未重新灌铜、unrouted_nets未布通及原生DRC根因"},
        {"DFM-02", "PCB 与制造", "贴装间距、焊接热均衡、丝印与立碑", "检查盘中孔(Via-in-Pad)、0402/0603热均衡防立碑(Thermal Relief)、丝印压焊盘、Pin1/极性缺漏及安装孔/板边应力区"},
        {"BOM-01", "物料与测试", "量产器件选型、MPN完整性与替代评估", "核对MPN/封装/耐压/精度字段完整性，拦截占位符物料(TBD/?)及缺乏可采购依据的选型"},
        {"TEST-01", "物料与测试", "测试点可达性与图纸可读性规范", "检查电源轨/SW/FB/NRST/调试口TP与GND点预留，以及复杂工程单页拥挤溢出时的分页与三页概览缺失建议"},
        {"EMC-01", "EMC/ESD", "噪声源—耦合路径—受扰体控制", "识别高di/dt开关节点与晶振时钟耦合路径、屏蔽接地、跨分割及高速回流连续性"},
        {"EMC-02", "EMC/ESD", "源端串阻与可调滤波预留及代价", "评估源端阻尼匹配电阻、滤波磁珠/RC占位及高低压隔离爬电距离净空"},
        {"ESD-01", "EMC/ESD", "端口TVS防护协同与泄放回流路径", "核对外露连接器TVS钳位电压Vc<后级耐压、PCB先经TVS后入主芯片流向及短路径接地回流"},
    };
    return kRules;
}

bool IsCanonicalRuleId(std::string_view rule_id) noexcept
{
    for (const auto& rule : Canonical22ReviewRules())
    {
        if (rule.id == rule_id)
        {
            return true;
        }
    }
    return false;
}

std::string SerializeSchematicEvidenceJson(const DesignEvidenceSnapshot& snap)
{
    json syms = json::array();
    for (const auto& s : snap.sch_symbols)
    {
        json pins = json::array();
        for (const auto& p : s.pins)
        {
            pins.push_back({
                {"pin_number", p.pin_number},
                {"pin_name", p.pin_name},
                {"electrical_type", p.electrical_type},
                {"net_name", p.net_name},
                {"dangling", p.dangling},
                {"pos_x_iu", p.pos_x_iu},
                {"pos_y_iu", p.pos_y_iu},
                {"x_mm", Round3(p.x_mm)},
                {"y_mm", Round3(p.y_mm)},
            });
        }
        syms.push_back({
            {"uuid", s.uuid},
            {"ref_des", s.ref_des},
            {"value", s.value},
            {"lib_id", s.lib_id},
            {"footprint", s.footprint},
            {"datasheet", s.datasheet},
            {"mpn", s.mpn},
            {"sheet_path", s.sheet_path},
            {"sheet_human_path", s.sheet_human_path},
            {"is_power", s.is_power},
            {"is_dnp", s.is_dnp},
            {"pos_x_iu", s.pos_x_iu},
            {"pos_y_iu", s.pos_y_iu},
            {"x_mm", Round3(s.x_mm)},
            {"y_mm", Round3(s.y_mm)},
            {"pins", pins},
        });
    }

    json nets = json::array();
    for (const auto& n : snap.sch_nets)
    {
        json nodes = json::array();
        for (const auto& node : n.nodes)
        {
            nodes.push_back({
                {"ref_des", node.ref_des},
                {"pin_number", node.pin_number},
                {"pin_name", node.pin_name},
                {"electrical_type", node.electrical_type},
                {"symbol_uuid", node.symbol_uuid},
                {"sheet_path", node.sheet_path},
                {"pos_x_iu", node.pos_x_iu},
                {"pos_y_iu", node.pos_y_iu},
                {"x_mm", Round3(node.x_mm)},
                {"y_mm", Round3(node.y_mm)},
            });
        }
        nets.push_back({
            {"net_name", n.net_name},
            {"net_code", n.net_code},
            {"is_power_rail", n.is_power_rail},
            {"pin_count", n.pin_count},
            {"driver_count", n.driver_count},
            {"sheets", n.sheets},
            {"nodes", nodes},
        });
    }

    return json({
        {"schematic_present", snap.schematic_present},
        {"sch_file_path", snap.sch_file_path},
        {"sheet_count", snap.sheet_count},
        {"sch_symbols", syms},
        {"sch_nets", nets},
    }).dump();
}

bool MergeSchematicEvidenceJson(std::string_view json_str, DesignEvidenceSnapshot& out_snap)
{
    json parsed = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        return false;
    }

    out_snap.schematic_present = parsed.value("schematic_present", false);
    if (parsed.contains("sch_file_path") && parsed["sch_file_path"].is_string())
    {
        out_snap.sch_file_path = parsed["sch_file_path"].get<std::string>();
    }
    out_snap.sheet_count = parsed.value("sheet_count", 0);
    out_snap.sch_symbols.clear();
    out_snap.sch_nets.clear();

    if (parsed.contains("sch_symbols") && parsed["sch_symbols"].is_array())
    {
        for (const auto& item : parsed["sch_symbols"])
        {
            if (!item.is_object())
            {
                continue;
            }
            SchSymbolEvidence s;
            s.uuid             = item.value("uuid", "");
            s.ref_des          = item.value("ref_des", "");
            s.value            = item.value("value", "");
            s.lib_id           = item.value("lib_id", "");
            s.footprint        = item.value("footprint", "");
            s.datasheet        = item.value("datasheet", "");
            s.mpn              = item.value("mpn", "");
            s.sheet_path       = item.value("sheet_path", "");
            s.sheet_human_path = item.value("sheet_human_path", "");
            s.is_power         = item.value("is_power", false);
            s.is_dnp           = item.value("is_dnp", false);
            s.pos_x_iu         = item.value("pos_x_iu", std::int64_t{0});
            s.pos_y_iu         = item.value("pos_y_iu", std::int64_t{0});
            s.x_mm             = item.value("x_mm", 0.0);
            s.y_mm             = item.value("y_mm", 0.0);
            if (item.contains("pins") && item["pins"].is_array())
            {
                for (const auto& p : item["pins"])
                {
                    if (!p.is_object())
                    {
                        continue;
                    }
                    SchPinEvidence pin;
                    pin.pin_number      = p.value("pin_number", "");
                    pin.pin_name        = p.value("pin_name", "");
                    pin.electrical_type = p.value("electrical_type", "");
                    pin.net_name        = p.value("net_name", "");
                    pin.dangling        = p.value("dangling", false);
                    pin.pos_x_iu        = p.value("pos_x_iu", std::int64_t{0});
                    pin.pos_y_iu        = p.value("pos_y_iu", std::int64_t{0});
                    pin.x_mm            = p.value("x_mm", 0.0);
                    pin.y_mm            = p.value("y_mm", 0.0);
                    s.pins.push_back(std::move(pin));
                }
            }
            out_snap.sch_symbols.push_back(std::move(s));
        }
    }

    if (parsed.contains("sch_nets") && parsed["sch_nets"].is_array())
    {
        for (const auto& item : parsed["sch_nets"])
        {
            if (!item.is_object())
            {
                continue;
            }
            SchNetEvidence n;
            n.net_name      = item.value("net_name", "");
            n.net_code      = item.value("net_code", 0);
            n.is_power_rail = item.value("is_power_rail", false);
            n.pin_count     = item.value("pin_count", 0);
            n.driver_count  = item.value("driver_count", 0);
            if (item.contains("sheets") && item["sheets"].is_array())
            {
                for (const auto& sh : item["sheets"])
                {
                    if (sh.is_string())
                    {
                        n.sheets.push_back(sh.get<std::string>());
                    }
                }
            }
            if (item.contains("nodes") && item["nodes"].is_array())
            {
                for (const auto& node : item["nodes"])
                {
                    if (!node.is_object())
                    {
                        continue;
                    }
                    SchNetNode sn;
                    sn.ref_des         = node.value("ref_des", "");
                    sn.pin_number      = node.value("pin_number", "");
                    sn.pin_name        = node.value("pin_name", "");
                    sn.electrical_type = node.value("electrical_type", "");
                    sn.symbol_uuid     = node.value("symbol_uuid", "");
                    sn.sheet_path      = node.value("sheet_path", "");
                    sn.pos_x_iu        = node.value("pos_x_iu", std::int64_t{0});
                    sn.pos_y_iu        = node.value("pos_y_iu", std::int64_t{0});
                    sn.x_mm            = node.value("x_mm", 0.0);
                    sn.y_mm            = node.value("y_mm", 0.0);
                    n.nodes.push_back(std::move(sn));
                }
            }
            out_snap.sch_nets.push_back(std::move(n));
        }
    }

    return true;
}

std::string SerializePcbEvidenceJson(const DesignEvidenceSnapshot& snap)
{
    json fps = json::array();
    for (const auto& fp : snap.pcb_footprints)
    {
        json pads = json::array();
        for (const auto& p : fp.pads)
        {
            pads.push_back({
                {"uuid", p.uuid},
                {"pad_number", p.pad_number},
                {"net_name", p.net_name},
                {"is_thru_hole", p.is_thru_hole},
                {"drill_mm", Round3(p.drill_mm)},
                {"size_x_mm", Round3(p.size_x_mm)},
                {"size_y_mm", Round3(p.size_y_mm)},
                {"pos_x_iu", p.pos_x_iu},
                {"pos_y_iu", p.pos_y_iu},
                {"x_mm", Round3(p.x_mm)},
                {"y_mm", Round3(p.y_mm)},
            });
        }
        fps.push_back({
            {"uuid", fp.uuid},
            {"ref_des", fp.ref_des},
            {"value", fp.value},
            {"fpid", fp.fpid},
            {"layer_name", fp.layer_name},
            {"layer_id", fp.layer_id},
            {"is_dnp", fp.is_dnp},
            {"pos_x_iu", fp.pos_x_iu},
            {"pos_y_iu", fp.pos_y_iu},
            {"x_mm", Round3(fp.x_mm)},
            {"y_mm", Round3(fp.y_mm)},
            {"angle_deg", Round3(fp.angle_deg)},
            {"bbox_width_mm", Round3(fp.bbox_width_mm)},
            {"bbox_height_mm", Round3(fp.bbox_height_mm)},
            {"pads", pads},
        });
    }

    json pnets = json::array();
    for (const auto& n : snap.pcb_nets)
    {
        pnets.push_back({
            {"net_name", n.net_name},
            {"net_code", n.net_code},
            {"pad_count", n.pad_count},
            {"track_segment_count", n.track_segment_count},
            {"via_count", n.via_count},
            {"zone_count", n.zone_count},
            {"total_track_length_mm", Round3(n.total_track_length_mm)},
            {"min_track_width_mm", Round3(n.min_track_width_mm)},
            {"max_track_width_mm", Round3(n.max_track_width_mm)},
            {"min_via_drill_mm", Round3(n.min_via_drill_mm)},
            {"sample_item_uuid", n.sample_item_uuid},
            {"sample_layer_id", n.sample_layer_id},
            {"sample_pos_x_iu", n.sample_pos_x_iu},
            {"sample_pos_y_iu", n.sample_pos_y_iu},
            {"sample_x_mm", Round3(n.sample_x_mm)},
            {"sample_y_mm", Round3(n.sample_y_mm)},
            {"layers", n.layers},
        });
    }

    return json({
        {"pcb_present", snap.pcb_present},
        {"pcb_file_path", snap.pcb_file_path},
        {"copper_layer_count", snap.copper_layer_count},
        {"board_min_track_width_mm", Round3(snap.board_min_track_width_mm)},
        {"board_min_clearance_mm", Round3(snap.board_min_clearance_mm)},
        {"board_min_via_dia_mm", Round3(snap.board_min_via_dia_mm)},
        {"board_min_through_drill_mm", Round3(snap.board_min_through_drill_mm)},
        {"board_width_mm", Round3(snap.board_width_mm)},
        {"board_height_mm", Round3(snap.board_height_mm)},
        {"board_min_x_mm", Round3(snap.board_min_x_mm)},
        {"board_min_y_mm", Round3(snap.board_min_y_mm)},
        {"board_max_x_mm", Round3(snap.board_max_x_mm)},
        {"board_max_y_mm", Round3(snap.board_max_y_mm)},
        {"pcb_zone_count", snap.pcb_zone_count},
        {"pcb_unfilled_zone_count", snap.pcb_unfilled_zone_count},
        {"pcb_footprints", fps},
        {"pcb_nets", pnets},
    }).dump();
}

bool MergePcbEvidenceJson(std::string_view json_str, DesignEvidenceSnapshot& out_snap)
{
    json parsed = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        return false;
    }

    out_snap.pcb_present = parsed.value("pcb_present", false);
    if (parsed.contains("pcb_file_path") && parsed["pcb_file_path"].is_string())
    {
        out_snap.pcb_file_path = parsed["pcb_file_path"].get<std::string>();
    }
    out_snap.copper_layer_count         = parsed.value("copper_layer_count", 0);
    out_snap.board_min_track_width_mm   = parsed.value("board_min_track_width_mm", 0.0);
    out_snap.board_min_clearance_mm     = parsed.value("board_min_clearance_mm", 0.0);
    out_snap.board_min_via_dia_mm       = parsed.value("board_min_via_dia_mm", 0.0);
    out_snap.board_min_through_drill_mm = parsed.value("board_min_through_drill_mm", 0.0);
    out_snap.board_width_mm             = parsed.value("board_width_mm", 0.0);
    out_snap.board_height_mm            = parsed.value("board_height_mm", 0.0);
    out_snap.board_min_x_mm             = parsed.value("board_min_x_mm", 0.0);
    out_snap.board_min_y_mm             = parsed.value("board_min_y_mm", 0.0);
    out_snap.board_max_x_mm             = parsed.value("board_max_x_mm", 0.0);
    out_snap.board_max_y_mm             = parsed.value("board_max_y_mm", 0.0);
    out_snap.pcb_zone_count             = parsed.value("pcb_zone_count", 0);
    out_snap.pcb_unfilled_zone_count    = parsed.value("pcb_unfilled_zone_count", 0);
    out_snap.pcb_footprints.clear();
    out_snap.pcb_nets.clear();

    if (parsed.contains("pcb_footprints") && parsed["pcb_footprints"].is_array())
    {
        for (const auto& item : parsed["pcb_footprints"])
        {
            if (!item.is_object())
            {
                continue;
            }
            PcbFootprintEvidence fp;
            fp.uuid       = item.value("uuid", "");
            fp.ref_des    = item.value("ref_des", "");
            fp.value      = item.value("value", "");
            fp.fpid       = item.value("fpid", "");
            fp.layer_name = item.value("layer_name", "");
            fp.layer_id   = item.value("layer_id", -1);
            fp.is_dnp     = item.value("is_dnp", false);
            fp.pos_x_iu   = item.value("pos_x_iu", std::int64_t{0});
            fp.pos_y_iu   = item.value("pos_y_iu", std::int64_t{0});
            fp.x_mm           = item.value("x_mm", 0.0);
            fp.y_mm           = item.value("y_mm", 0.0);
            fp.angle_deg      = item.value("angle_deg", 0.0);
            fp.bbox_width_mm  = item.value("bbox_width_mm", 0.0);
            fp.bbox_height_mm = item.value("bbox_height_mm", 0.0);
            if (item.contains("pads") && item["pads"].is_array())
            {
                for (const auto& p : item["pads"])
                {
                    if (!p.is_object())
                    {
                        continue;
                    }
                    PcbPadEvidence pad;
                    pad.uuid         = p.value("uuid", "");
                    pad.pad_number   = p.value("pad_number", "");
                    pad.net_name     = p.value("net_name", "");
                    pad.is_thru_hole = p.value("is_thru_hole", false);
                    pad.drill_mm     = p.value("drill_mm", 0.0);
                    pad.size_x_mm    = p.value("size_x_mm", 0.0);
                    pad.size_y_mm    = p.value("size_y_mm", 0.0);
                    pad.pos_x_iu     = p.value("pos_x_iu", std::int64_t{0});
                    pad.pos_y_iu     = p.value("pos_y_iu", std::int64_t{0});
                    pad.x_mm         = p.value("x_mm", 0.0);
                    pad.y_mm         = p.value("y_mm", 0.0);
                    fp.pads.push_back(std::move(pad));
                }
            }
            out_snap.pcb_footprints.push_back(std::move(fp));
        }
    }

    if (parsed.contains("pcb_nets") && parsed["pcb_nets"].is_array())
    {
        for (const auto& item : parsed["pcb_nets"])
        {
            if (!item.is_object())
            {
                continue;
            }
            PcbNetGeometryEvidence n;
            n.net_name              = item.value("net_name", "");
            n.net_code              = item.value("net_code", 0);
            n.pad_count             = item.value("pad_count", 0);
            n.track_segment_count   = item.value("track_segment_count", 0);
            n.via_count             = item.value("via_count", 0);
            n.zone_count            = item.value("zone_count", 0);
            n.total_track_length_mm = item.value("total_track_length_mm", 0.0);
            n.min_track_width_mm    = item.value("min_track_width_mm", 0.0);
            n.max_track_width_mm    = item.value("max_track_width_mm", 0.0);
            n.min_via_drill_mm      = item.value("min_via_drill_mm", 0.0);
            n.sample_item_uuid      = item.value("sample_item_uuid", "");
            n.sample_layer_id       = item.value("sample_layer_id", -1);
            n.sample_pos_x_iu       = item.value("sample_pos_x_iu", std::int64_t{0});
            n.sample_pos_y_iu       = item.value("sample_pos_y_iu", std::int64_t{0});
            n.sample_x_mm           = item.value("sample_x_mm", 0.0);
            n.sample_y_mm           = item.value("sample_y_mm", 0.0);
            if (item.contains("layers") && item["layers"].is_array())
            {
                for (const auto& lyr : item["layers"])
                {
                    if (lyr.is_string())
                    {
                        n.layers.push_back(lyr.get<std::string>());
                    }
                }
            }
            out_snap.pcb_nets.push_back(std::move(n));
        }
    }

    return true;
}

std::string BuildCompactDesignOverviewJson(const DesignEvidenceSnapshot& snap)
{
    json power_rails = json::array();
    std::size_t reviewPower = 0, reviewSignals = 0;
    for (const auto& net : snap.sch_nets)
    {
        if (net.net_name.empty()) continue;
        if (net.is_power_rail || LooksLikePowerNetName(net.net_name))
        {
            if (net.driver_count == 0) ++reviewPower;
            if (power_rails.size() < 24)
                power_rails.push_back({{"net_name", net.net_name}, {"net_code", net.net_code},
                                       {"pin_count", net.pin_count}, {"driver_count", net.driver_count}});
        }
        else if (net.pin_count > 1 && net.driver_count == 0)
            ++reviewSignals;
    }

    json key_components = json::array();
    for (const auto& sym : snap.sch_symbols)
    {
        if (sym.is_power || sym.ref_des.empty())
        {
            continue;
        }
        if (IsIcOrActiveRef(sym.ref_des) || key_components.size() < 24)
        {
            key_components.push_back({
                {"ref_des", sym.ref_des},
                {"value", sym.value},
                {"footprint", sym.footprint},
                {"mpn", sym.mpn},
                {"pin_count", static_cast<int>(sym.pins.size())},
                {"is_dnp", sym.is_dnp},
            });
            if (key_components.size() >= 32)
            {
                break;
            }
        }
    }

    json component_datasheets = json::array();
    {
        std::set<std::string> seen_ds;
        for (const auto& sym : snap.sch_symbols)
        {
            if (sym.is_power || sym.ref_des.empty())
            {
                continue;
            }
            const std::string ds = lixteen::util::TrimAscii(sym.datasheet);
            if (ds.empty() || ds == "~")
            {
                continue;
            }
            const std::string ds_key = ToLowerAscii(sym.value + "|" + ds);
            if (!seen_ds.insert(ds_key).second)
            {
                continue;
            }
            component_datasheets.push_back({
                {"ref_des", sym.ref_des},
                {"value", sym.value},
                {"mpn", sym.mpn},
                {"datasheet", ds},
            });
            if (component_datasheets.size() >= 16)
            {
                break;
            }
        }
    }

    json project_ref_subdirs = json::array();
    {
        static constexpr const char* kRefSubdirNames[] = {
            "docs", "doc", "ref", "refs", "reference", "references",
            "datasheet", "datasheets", "manuals", "vendor", "evb", "schematic_ref", "bom",
        };
        std::set<std::string> seen_dirs;
        auto scanProjectRoot = [&](const std::string& file_path_str) {
            if (file_path_str.empty()) return;
            std::error_code ec;
            const std::filesystem::path fpath = lixteen::util::PathFromUtf8(file_path_str);
            const std::filesystem::path pdir  = fpath.parent_path();
            if (pdir.empty() || !std::filesystem::is_directory(pdir, ec)) return;
            for (const char* sub : kRefSubdirNames)
            {
                const std::filesystem::path cand = pdir / sub;
                if (std::filesystem::is_directory(cand, ec) && !ec)
                {
                    std::string u8 = lixteen::util::PathToUtf8(cand);
                    if (seen_dirs.insert(ToLowerAscii(u8)).second)
                    {
                        project_ref_subdirs.push_back(u8);
                    }
                }
            }
        };
        scanProjectRoot(snap.sch_file_path);
        scanProjectRoot(snap.pcb_file_path);
    }

    std::size_t non_power_sch_count = 0;
    for (const auto& s : snap.sch_symbols)
    {
        if (!s.is_power)
        {
            ++non_power_sch_count;
        }
    }

    json summary = {
        {"spec_id", std::string(kReviewSpecId)},
        {"spec_version", std::string(kReviewSpecVersion)},
        {"project_name", snap.project_name},
        {"schematic_present", snap.schematic_present},
        {"pcb_present", snap.pcb_present},
        {"sheet_count", snap.sheet_count},
        {"non_power_symbol_count", non_power_sch_count},
        {"sch_net_count", static_cast<int>(snap.sch_nets.size())},
        {"pcb_copper_layer_count", snap.copper_layer_count},
        {"pcb_footprint_count", static_cast<int>(snap.pcb_footprints.size())},
        {"pcb_net_count", static_cast<int>(snap.pcb_nets.size())},
        {"erc_diagnostic_count", static_cast<int>(snap.erc_entries.size())},
        {"drc_diagnostic_count", static_cast<int>(snap.drc_entries.size())},
        {"import_diagnostic_count", static_cast<int>(snap.import_entries.size())},
        {"power_rail_candidates", power_rails},
        {"power_source_review_count", reviewPower},
        {"signal_driver_review_count", reviewSignals},
        {"key_components_sample", key_components},
        {"component_datasheets", component_datasheets},
        {"project_reference_subdirs", project_ref_subdirs},
        {"board_min_rules_mm", {
            {"track_width_mm", Round3(snap.board_min_track_width_mm)},
            {"clearance_mm", Round3(snap.board_min_clearance_mm)},
            {"via_dia_mm", Round3(snap.board_min_via_dia_mm)},
            {"through_drill_mm", Round3(snap.board_min_through_drill_mm)},
        }},
    };

    return summary.dump();
}

std::string BuildToolDeclarationsJson(
    bool anthropic_dialect,
    bool include_web_search,
    bool include_pcb_tools)
{
    struct ToolDef
    {
        const char* name;
        const char* description;
        json schema;
    };

    std::vector<ToolDef> tools = {
        {
            "get_design_overview",
            "读取当前内存工程概览、供电网络样本、各原理图页器件规模(sheet_load_summary)、悬空引脚数、板框与铜皮统计及原生 ERC/DRC 摘要。",
            {{"type", "object"}, {"properties", json::object()}},
        },
        {
            "query_similar_nets_and_parity",
            "检出相似拼写分网、单节点网络、悬空引脚(dangling_pins)、I2C上拉候选、BGA/QFN/缺封装等封装异常(footprint_anomalies)、各页器件负载及原理图-PCB映射差异。支持 offset/limit 分页。",
            {
                {"type", "object"},
                {"properties", {
                    {"offset", {{"type", "integer"}, {"description", "分页起始偏移，默认0"}}},
                    {"limit", {{"type", "integer"}, {"description", "单次返回条数上限(默认50，最大200)"}}},
                }},
            },
        },
        {
            "query_net_topology",
            "按精确网络名数组或子串检索原理图引脚连接清单及对应PCB铜箔线宽、走线总长、过孔与铺铜几何信息。支持 offset/limit 分页遍历大工程网络。",
            {
                {"type", "object"},
                {"properties", {
                    {"net_names", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                    {"substring", {{"type", "string"}}},
                    {"offset", {{"type", "integer"}, {"description", "分页起始偏移，默认0"}}},
                    {"limit", {{"type", "integer"}, {"description", "单页返回网络数量(默认25，最大100)"}}},
                }},
            },
        },
        {
            "query_component_details",
            "按位号或子串查询器件参数、完整引脚、PCB封装尺寸/角度/焊盘、最近去耦电容焊盘到IC电源脚真实距离(pad_to_pad_mm)与反接标志(reversed_polarity)。支持分页与引脚上限。",
            {
                {"type", "object"},
                {"properties", {
                    {"ref_des_list", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                    {"substring", {{"type", "string"}}},
                    {"offset", {{"type", "integer"}, {"description", "分页起始偏移，默认0"}}},
                    {"limit", {{"type", "integer"}, {"description", "单页返回器件数(默认20，最大100)"}}},
                    {"max_pins_per_component", {{"type", "integer"}, {"description", "单器件最大返回引脚数(默认128，范围8~1024)"}}},
                }},
            },
        },
        {
            "compute_hardware_formula",
            "由应用侧C++精确计算反馈分压(feedback_divider)、LDO散热初筛(ldo_thermal)、I2C上拉区间(i2c_pullup)或晶体负载电容(crystal_load)。",
            {
                {"type", "object"},
                {"required", json::array({"formula"})},
                {"properties", {
                    {"formula", {{"type", "string"}, {"enum", json::array({"feedback_divider", "ldo_thermal", "i2c_pullup", "crystal_load"})}}},
                    {"vref_v", {{"type", "number"}}},
                    {"r_top_ohm", {{"type", "number"}}},
                    {"r_bottom_ohm", {{"type", "number"}}},
                    {"tol_pct", {{"type", "number"}}},
                    {"ifb_ua", {{"type", "number"}}},
                    {"vin_v", {{"type", "number"}}},
                    {"vout_v", {{"type", "number"}}},
                    {"iout_a", {{"type", "number"}}},
                    {"iq_ma", {{"type", "number"}}},
                    {"rth_ja_c_per_w", {{"type", "number"}}},
                    {"ta_c", {{"type", "number"}}},
                    {"vpullup_v", {{"type", "number"}}},
                    {"cb_pf", {{"type", "number"}}},
                    {"vol_max_v", {{"type", "number"}}},
                    {"iol_ma", {{"type", "number"}}},
                    {"rp_actual_ohm", {{"type", "number"}}},
                    {"mode", {{"type", "string"}}},
                    {"c1_pf", {{"type", "number"}}},
                    {"c2_pf", {{"type", "number"}}},
                    {"cstray_pf", {{"type", "number"}}},
                }},
            },
        },
        {
            "read_reference_material",
            "递归列出本地参考文件夹内全部规范/参考原理图(.kicad_sch)/原厂手册(.pdf/.md/.csv等)，或提取文件/公开HTTP(S)数据手册正文；传入 keyword 可直接检索匹配文件名与命中章节片段(含 page_offset)。",
            {
                {"type", "object"},
                {"required", json::array({"source"})},
                {"properties", {
                    {"source", {{"type", "string"}, {"description", "本地参考文件夹、参考文件路径或公开 HTTP(S) URL"}}},
                    {"keyword", {{"type", "string"}, {"description", "可选关键词(如 TPS5430、VREF、Pin Description、Layout)；目录时按文件名与内容过滤，文件/PDF时定位关键段落"}}},
                    {"recursive", {{"type", "boolean"}, {"description", "目录时是否递归扫描子目录，默认 true（深度上限 4）"}}},
                    {"max_chars", {{"type", "integer"}, {"description", "单次返回最大字符数，默认 14000"}}},
                    {"page_offset", {{"type", "integer"}, {"description", "分段起始字符偏移，默认 0"}}},
                }},
            },
        },
    };

    if (include_pcb_tools)
    {
        tools.push_back({
            "query_pcb_layout_and_dfm",
            "查询PCB层数、板框尺寸、铺铜/未灌铜统计、设计规则、全电源轨线宽/过孔载流摘要(power_rail_summary)、差分对等长与换层(diff_pair_candidates)、越界/重叠封装(footprint_overlaps_or_oob)、未布通网及连接器ESD距离。支持分页。",
            {
                {"type", "object"},
                {"properties", {
                    {"offset", {{"type", "integer"}, {"description", "分页起始偏移，默认0"}}},
                    {"limit", {{"type", "integer"}, {"description", "单页返回条数上限(默认50，最大200)"}}},
                }},
            },
        });
    }

    if (include_web_search)
    {
        tools.push_back({
            "web_search_datasheet",
            "联网检索芯片/元器件官方 Datasheet、应用笔记与参考电路（返回标题、URL 与摘要，用于核对引脚定义、电气参数与典型外围电路）。",
            {
                {"type", "object"},
                {"required", json::array({"query"})},
                {"properties", {
                    {"query", {{"type", "string"}, {"description", "芯片型号与关键词，例如 AMS1117-3.3 datasheet pinout"}}},
                    {"max_results", {{"type", "integer"}, {"description", "返回条数上限(默认6，最大10)"}}},
                }},
            },
        });
        tools.push_back({
            "fetch_webpage_text",
            "抓取并提取公开 HTTP(S) 技术网页或在线 PDF 数据手册正文文本，用于核对芯片引脚、极限参数与典型应用电路。",
            {
                {"type", "object"},
                {"required", json::array({"url"})},
                {"properties", {
                    {"url", {{"type", "string"}, {"description", "公开 HTTP(S) URL"}}},
                    {"max_chars", {{"type", "integer"}, {"description", "最大返回字符数，默认 14000"}}},
                }},
            },
        });
    }

    json arr = json::array();
    for (const auto& t : tools)
    {
        if (anthropic_dialect)
        {
            arr.push_back({
                {"name", t.name},
                {"description", t.description},
                {"input_schema", t.schema},
            });
        }
        else
        {
            arr.push_back({
                {"type", "function"},
                {"function", {
                    {"name", t.name},
                    {"description", t.description},
                    {"parameters", t.schema},
                }},
            });
        }
    }
    return arr.dump();
}

std::string ExecuteDesignQueryTool(
    const DesignEvidenceSnapshot& snap,
    std::string_view tool_name,
    std::string_view args_json)
{
    const json args = ParseArgsObject(args_json);

    if (tool_name == "get_design_overview")
    {
        return HandleGetDesignOverview(snap);
    }
    if (tool_name == "query_similar_nets_and_parity")
    {
        return HandleQuerySimilarNetsAndParity(snap, args);
    }
    if (tool_name == "query_net_topology")
    {
        return HandleQueryNetTopology(snap, args);
    }
    if (tool_name == "query_component_details")
    {
        return HandleQueryComponentDetails(snap, args);
    }
    if (tool_name == "query_pcb_layout_and_dfm")
    {
        return HandleQueryPcbLayoutAndDfm(snap, args);
    }
    if (tool_name == "compute_hardware_formula")
    {
        return HandleComputeHardwareFormula(args);
    }

    return json({{"ok", false}, {"error", "unknown tool: " + std::string(tool_name)}}).dump();
}

}  // namespace lixteen::ai
