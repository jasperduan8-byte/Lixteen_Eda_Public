#include "library/parts_database_internal.h"
#include "lixteen/library/stock_envelopes.h"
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
#include <future>
#include <iomanip>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace lixteen::library
{
using namespace lixteen::library::db_detail;

namespace
{
std::vector<std::string> TokenizeFlatAtoms(std::string_view s)
{
    std::vector<std::string> out;
    std::size_t              i = 0;
    while (i < s.size())
    {
        while (i < s.size() && (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == '(' || s[i] == ')'))
        {
            ++i;
        }
        if (i >= s.size())
        {
            break;
        }
        if (s[i] == '"')
        {
            ++i;
            std::string tok;
            while (i < s.size() && s[i] != '"')
            {
                if (s[i] == '\\' && i + 1 < s.size())
                {
                    ++i;
                }
                tok.push_back(s[i++]);
            }
            if (i < s.size() && s[i] == '"')
            {
                ++i;
            }
            out.push_back(std::move(tok));
        }
        else
        {
            std::string tok;
            while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])) && s[i] != '(' && s[i] != ')')
            {
                tok.push_back(s[i++]);
            }
            out.push_back(std::move(tok));
        }
    }
    return out;
}

bool TryFindSubClauseNums(std::string_view block, std::string_view clauseName, std::vector<double>& outNums)
{
    outNums.clear();
    const std::string needle = "(" + std::string(clauseName);
    std::size_t       pos    = 0;
    while ((pos = block.find(needle, pos)) != std::string_view::npos)
    {
        const std::size_t after = pos + needle.size();
        if (after < block.size() && (std::isspace(static_cast<unsigned char>(block[after])) || block[after] == '('))
        {
            std::string_view sub;
            std::size_t      endPos = 0;
            if (TryExtractSubExpr(block, pos, sub, endPos))
            {
                const auto atoms = TokenizeFlatAtoms(sub);
                for (std::size_t k = 1; k < atoms.size(); ++k)
                {
                    char*        endPtr = nullptr;
                    const double v      = std::strtod(atoms[k].c_str(), &endPtr);
                    if (endPtr && endPtr != atoms[k].c_str() && *endPtr == '\0')
                    {
                        outNums.push_back(v);
                    }
                }
                return !outNums.empty();
            }
        }
        pos += 1;
    }
    return false;
}

nlohmann::json FootprintToJson(const FootprintRecord& f)
{
    return {
        {"footprint_id", f.footprint_id},
        {"standard_code", f.standard_code},
        {"display_name", f.display_name},
        {"package_family", f.package_family},
        {"mount_type", f.mount_type},
        {"pin_count", f.pin_count},
        {"pitch_mm", f.pitch_mm},
        {"body_w_mm", f.body_w_mm},
        {"body_h_mm", f.body_h_mm},
        {"ipc_density", f.ipc_density},
        {"keywords", f.keywords},
        {"description", f.description},
        {"kicad_fpid", f.kicad_fpid},
        {"source_kind", f.source_kind},
        {"model_3d_path", PathToUtf8String(f.model_3d_path)},
        {"revision", f.revision},
        {"updated_at_epoch", f.updated_at_epoch},
        {"density_tier", f.density_tier},
        {"base_footprint_id", f.base_footprint_id},
        {"body_z_mm", f.body_z_mm},
        {"silk_width_mm", f.silk_width_mm},
        {"geom_fingerprint", f.geom_fingerprint},
        {"aliases_json", f.aliases_json},
        {"verify_status", f.verify_status},
        {"verified_note", f.verified_note},
    };
}

nlohmann::json PartToJson(const PartRecord& p)
{
    return {
        {"part_id", p.part_id},
        {"category", p.category},
        {"title", p.title},
        {"symbol_lib_id", p.symbol_lib_id},
        {"value", p.value},
        {"footprint_id", p.footprint_id},
        {"package_code", p.package_code},
        {"mpn", p.mpn},
        {"manufacturer", p.manufacturer},
        {"lcsc_part", p.lcsc_part},
        {"jlcpcb_class", p.jlcpcb_class},
        {"specs", p.specs},
        {"datasheet_url", p.datasheet_url},
        {"keywords", p.keywords},
        {"is_favorite", p.is_favorite},
        {"is_user_custom", p.is_user_custom},
        {"revision", p.revision},
        {"updated_at_epoch", p.updated_at_epoch},
        {"sync_source", p.sync_source},
        {"params_json", p.params_json},
        {"lcsc_stock", p.lcsc_stock},
        {"lcsc_price_cny", p.lcsc_price_cny},
        {"price_tiers_json", p.price_tiers_json},
        {"market_updated_at", p.market_updated_at},
        {"datasheet_local_path", p.datasheet_local_path},
        {"image_url", p.image_url},
        {"image_local_path", p.image_local_path},
        {"purchase_url", p.purchase_url},
        {"purchase_links_json", p.purchase_links_json},
        {"voltage_rating_v", p.voltage_rating_v},
        {"current_rating_a", p.current_rating_a},
        {"power_rating_w", p.power_rating_w},
        {"tolerance_pct", p.tolerance_pct},
        {"dcr_or_rds_mohm", p.dcr_or_rds_mohm},
        {"efficiency_pct", p.efficiency_pct},
        {"temp_max_c", p.temp_max_c},
        {"spec_tag", p.spec_tag},
        {"height_mm", p.height_mm},
        {"verify_status", p.verify_status},
        {"verified_note", p.verified_note},
        {"vin_range", p.vin_range},
        {"vout_range", p.vout_range},
        {"ripple_mv", p.ripple_mv},
        {"subcategory", p.subcategory},
        {"extra_specs_json", p.extra_specs_json},
    };
}

std::string EscapeCsv(std::string_view cell)
{
    return lixteen::util::EscapeCsvCell(cell);
}

std::string DefaultPageLayoutWksContent()
{
    return R"WKS(( page_layout
    ( setup (textsize 1.5 1.5) (linewidth 0.15) (textlinewidth 0.15)
      (left_margin 10) (right_margin 10) (top_margin 10) (bottom_margin 10) )
    ( rect (comment "rect around the title block") (linewidth 0.15) (start 110 34) (end 2 2) )
    ( rect (start 0 0 ltcorner) (end 0 0 rbcorner) (repeat 2) (incrx 2) (incry 2) )
    ( line (start 50 2 ltcorner) (end 50 0 ltcorner) (repeat 30) (incrx 50) )
    ( tbtext "1" (pos 25 1 ltcorner) (font (size 1.3 1.3))(repeat 100) (incrx 50) )
    ( line (start 50 2 lbcorner) (end 50 0 lbcorner) (repeat 30) (incrx 50) )
    ( tbtext "1" (pos 25 1 lbcorner) (font (size 1.3 1.3)) (repeat 100) (incrx 50) )
    ( line (start 0 50 ltcorner) (end 2 50 ltcorner) (repeat 30) (incry 50) )
    ( tbtext "A" (pos 1 25 ltcorner) (font (size 1.3 1.3))
        (justify center)(repeat 100) (incry 50) )
    ( line (start 0 50 rtcorner) (end 2 50 rtcorner) (repeat 30) (incry 50) )
    ( tbtext "A" (pos 1 25 rtcorner) (font (size 1.3 1.3))
        (justify center) (repeat 100) (incry 50) )
    ( tbtext "Date: %D" (pos 87 6.9) )
    ( line (start 110 5.5) (end 2 5.5) )
    ( tbtext "%K" (pos 109 4.1) (comment "Lixteen EDA version") )
    ( line (start 110 8.5) (end 2 8.5) )
    ( tbtext "Rev: %R" (pos 24 6.9)(font bold)(justify left) )
    ( tbtext "Size: %Z" (comment "Paper format name")(pos 109 6.9) )
    ( tbtext "Id: %S/%N" (comment "Sheet id")(pos 24 4.1) )
    ( line (start 110 12.5) (end 2 12.5) )
    ( tbtext "Title: %T" (pos 109 10.7)(font bold italic (size 2 2)) )
    ( tbtext "File: %F" (pos 109 14.3) )
    ( line (start 110 18.5) (end 2 18.5) )
    ( tbtext "Sheet: %P" (pos 109 17) )
    ( tbtext "%Y" (comment "Company name") (pos 109 20)(font bold) )
    ( tbtext "%C0" (comment "Comment 0") (pos 109 23) )
    ( tbtext "%C1" (comment "Comment 1") (pos 109 26) )
    ( tbtext "%C2" (comment "Comment 2") (pos 109 29) )
    ( tbtext "%C3" (comment "Comment 3") (pos 109 32) )
    ( line (start 90 8.5) (end 90 5.5) )
    ( line (start 26 8.5) (end 26 2) )
)
)WKS";
}

std::string SanitizeSymbolItemName(std::string raw)
{
    for (char& ch : raw)
    {
        if (ch == '/' || ch == '\\' || ch == ':')
        {
            ch = '_';
        }
    }
    return raw;
}

}  // namespace

namespace db_detail
{
bool TryExtractSubExpr(std::string_view src, std::size_t openParenPos, std::string_view& outSlice, std::size_t& outEndPos)
{
    if (openParenPos >= src.size() || src[openParenPos] != '(')
    {
        return false;
    }
    int  depth    = 0;
    bool inQuote  = false;
    bool escaped  = false;
    for (std::size_t i = openParenPos; i < src.size(); ++i)
    {
        const char ch = src[i];
        if (inQuote)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (ch == '\\')
            {
                escaped = true;
            }
            else if (ch == '"')
            {
                inQuote = false;
            }
            continue;
        }
        if (ch == '"')
        {
            inQuote = true;
        }
        else if (ch == '(')
        {
            ++depth;
        }
        else if (ch == ')')
        {
            --depth;
            if (depth == 0)
            {
                outSlice  = src.substr(openParenPos, i - openParenPos + 1);
                outEndPos = i + 1;
                return true;
            }
        }
    }
    return false;
}

bool ParseKicadModFilePreview(const std::filesystem::path& modPath,
                              FootprintPreviewGeometry&    outGeom,
                              bool&                        outHasSmd,
                              bool&                        outHasTht)
{
    std::ifstream ifs(modPath, std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (content.empty())
    {
        return false;
    }

    outGeom      = FootprintPreviewGeometry{};
    outHasSmd    = false;
    outHasTht    = false;
    double minX  = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
    double fabW  = 0.0, fabH = 0.0;

    std::size_t pos = 0;
    while ((pos = content.find("(pad ", pos)) != std::string::npos)
    {
        std::string_view padBlock;
        std::size_t      endPos = 0;
        if (!TryExtractSubExpr(content, pos, padBlock, endPos))
        {
            pos += 5;
            continue;
        }
        pos = endPos;

        // First 4 tokens after "(pad": num, type, shape
        std::size_t innerStart = 1;
        while (innerStart < padBlock.size() && !std::isspace(static_cast<unsigned char>(padBlock[innerStart])))
        {
            ++innerStart;
        }
        const std::size_t firstSub = padBlock.find('(', innerStart);
        const std::string_view head =
            (firstSub == std::string_view::npos) ? padBlock.substr(innerStart)
                                                 : padBlock.substr(innerStart, firstSub - innerStart);
        const auto headAtoms = TokenizeFlatAtoms(head);
        if (headAtoms.size() < 3)
        {
            continue;
        }

        FootprintPadPreview pad;
        pad.number       = headAtoms[0];
        pad.is_thru_hole = (headAtoms[1] == "thru_hole" || headAtoms[1] == "np_thru_hole");
        pad.is_circle    = (headAtoms[2] == "circle");

        std::vector<double> nums;
        if (TryFindSubClauseNums(padBlock, "at", nums) && nums.size() >= 2)
        {
            pad.x_mm = nums[0];
            pad.y_mm = nums[1];
            if (nums.size() >= 3) pad.rot_deg = nums[2];
        }
        if (TryFindSubClauseNums(padBlock, "size", nums) && !nums.empty())
        {
            pad.w_mm = nums[0];
            pad.h_mm = (nums.size() >= 2) ? nums[1] : nums[0];
        }
        else
        {
            pad.w_mm = 0.8;
            pad.h_mm = 0.8;
        }
        if (TryFindSubClauseNums(padBlock, "drill", nums) && !nums.empty())
        {
            pad.drill_mm = nums[0];
        }
        if (pad.is_thru_hole)
        {
            ++outGeom.tht_pad_count;
            outHasTht = true;
        }
        else
        {
            ++outGeom.smd_pad_count;
            outHasSmd = true;
        }

        const double rad  = pad.rot_deg * 3.14159265358979323846 / 180.0;
        const double ca   = std::abs(std::cos(rad));
        const double sa   = std::abs(std::sin(rad));
        const double effW = pad.w_mm * ca + pad.h_mm * sa;
        const double effH = pad.w_mm * sa + pad.h_mm * ca;
        minX = (std::min)(minX, pad.x_mm - effW * 0.5);
        maxX = (std::max)(maxX, pad.x_mm + effW * 0.5);
        minY = (std::min)(minY, pad.y_mm - effH * 0.5);
        maxY = (std::max)(maxY, pad.y_mm + effH * 0.5);
        outGeom.pads.push_back(std::move(pad));
    }

    // Also inspect fp_rect & fp_line on F.Fab / F.SilkS / F.CrtYd for exact body & silkscreen preview
    double fabMinX = 1e9, fabMaxX = -1e9, fabMinY = 1e9, fabMaxY = -1e9;
    double crtMinX = 1e9, crtMaxX = -1e9, crtMinY = 1e9, crtMaxY = -1e9;
    pos = 0;
    while ((pos = content.find("(fp_rect", pos)) != std::string::npos)
    {
        std::string_view rectBlock;
        std::size_t      endPos = 0;
        if (!TryExtractSubExpr(content, pos, rectBlock, endPos))
        {
            pos += 8;
            continue;
        }
        pos = endPos;
        std::vector<double> st, en;
        if (TryFindSubClauseNums(rectBlock, "start", st) && st.size() >= 2 &&
            TryFindSubClauseNums(rectBlock, "end", en) && en.size() >= 2)
        {
            const double w = std::abs(en[0] - st[0]);
            const double h = std::abs(en[1] - st[1]);
            if (rectBlock.find("F.Fab") != std::string_view::npos)
            {
                fabW = (std::max)(fabW, w);
                fabH = (std::max)(fabH, h);
            }
            else if (rectBlock.find("F.CrtYd") != std::string_view::npos)
            {
                outGeom.crtyd_w_mm = (std::max)(outGeom.crtyd_w_mm, w);
                outGeom.crtyd_h_mm = (std::max)(outGeom.crtyd_h_mm, h);
            }
            else if (rectBlock.find("F.SilkS") != std::string_view::npos && outGeom.silk_lines.size() < 1024)
            {
                outGeom.silk_lines.push_back({st[0], st[1], en[0], st[1]});
                outGeom.silk_lines.push_back({en[0], st[1], en[0], en[1]});
                outGeom.silk_lines.push_back({en[0], en[1], st[0], en[1]});
                outGeom.silk_lines.push_back({st[0], en[1], st[0], st[1]});
            }
        }
    }
    pos = 0;
    while ((pos = content.find("(fp_line", pos)) != std::string::npos)
    {
        std::string_view lineBlock;
        std::size_t      endPos = 0;
        if (!TryExtractSubExpr(content, pos, lineBlock, endPos))
        {
            pos += 8;
            continue;
        }
        pos = endPos;
        std::vector<double> st, en;
        if (TryFindSubClauseNums(lineBlock, "start", st) && st.size() >= 2 &&
            TryFindSubClauseNums(lineBlock, "end", en) && en.size() >= 2)
        {
            if (lineBlock.find("F.SilkS") != std::string_view::npos && outGeom.silk_lines.size() < 1024)
            {
                outGeom.silk_lines.push_back({st[0], st[1], en[0], en[1]});
            }
            else if (lineBlock.find("F.Fab") != std::string_view::npos)
            {
                fabMinX = (std::min)({fabMinX, st[0], en[0]});
                fabMaxX = (std::max)({fabMaxX, st[0], en[0]});
                fabMinY = (std::min)({fabMinY, st[1], en[1]});
                fabMaxY = (std::max)({fabMaxY, st[1], en[1]});
            }
            else if (lineBlock.find("F.CrtYd") != std::string_view::npos)
            {
                crtMinX = (std::min)({crtMinX, st[0], en[0]});
                crtMaxX = (std::max)({crtMaxX, st[0], en[0]});
                crtMinY = (std::min)({crtMinY, st[1], en[1]});
                crtMaxY = (std::max)({crtMaxY, st[1], en[1]});
            }
        }
    }
    if (fabMaxX > fabMinX && fabMaxY > fabMinY)
    {
        fabW = (std::max)(fabW, fabMaxX - fabMinX);
        fabH = (std::max)(fabH, fabMaxY - fabMinY);
    }
    if (crtMaxX > crtMinX && crtMaxY > crtMinY)
    {
        outGeom.crtyd_w_mm = (std::max)(outGeom.crtyd_w_mm, crtMaxX - crtMinX);
        outGeom.crtyd_h_mm = (std::max)(outGeom.crtyd_h_mm, crtMaxY - crtMinY);
    }

    if (outGeom.pads.empty())
    {
        return false;
    }
    outGeom.from_real_disk_file = true;
    const double padSpanW = (maxX > minX) ? (maxX - minX) : 2.0;
    const double padSpanH = (maxY > minY) ? (maxY - minY) : 1.5;
    outGeom.body_w_mm     = (fabW > 0.1) ? fabW : (padSpanW * 0.85);
    outGeom.body_h_mm     = (fabH > 0.1) ? fabH : (padSpanH * 0.85);
    if (outGeom.crtyd_w_mm <= 3.1)
    {
        outGeom.crtyd_w_mm = (std::max)(padSpanW, outGeom.body_w_mm) + 0.6;
        outGeom.crtyd_h_mm = (std::max)(padSpanH, outGeom.body_h_mm) + 0.6;
    }

    // Estimate pitch from nearest neighbor pads (supports up to 2048-pad BGAs via sorted spatial window in <1 ms)
    double minDist = 1e9;
    const std::size_t nCheck = (std::min<std::size_t>)(outGeom.pads.size(), 2048);
    if (nCheck <= 256)
    {
        for (std::size_t i = 0; i < nCheck; ++i)
        {
            for (std::size_t j = i + 1; j < nCheck; ++j)
            {
                const double dx = outGeom.pads[i].x_mm - outGeom.pads[j].x_mm;
                const double dy = outGeom.pads[i].y_mm - outGeom.pads[j].y_mm;
                const double d  = std::hypot(dx, dy);
                if (d > 0.15 && d < minDist) minDist = d;
            }
        }
    }
    else
    {
        std::vector<std::size_t> ord(nCheck);
        for (std::size_t i = 0; i < nCheck; ++i) ord[i] = i;
        std::sort(ord.begin(), ord.end(), [&](std::size_t a, std::size_t b) {
            if (std::abs(outGeom.pads[a].x_mm - outGeom.pads[b].x_mm) > 1e-4)
                return outGeom.pads[a].x_mm < outGeom.pads[b].x_mm;
            return outGeom.pads[a].y_mm < outGeom.pads[b].y_mm;
        });
        for (std::size_t i = 0; i < nCheck; ++i)
        {
            const auto& pa = outGeom.pads[ord[i]];
            const std::size_t winEnd = (std::min<std::size_t>)(nCheck, i + 64);
            for (std::size_t j = i + 1; j < winEnd; ++j)
            {
                const auto& pb = outGeom.pads[ord[j]];
                const double dx = pb.x_mm - pa.x_mm;
                if (dx > minDist) break;
                const double dy = pb.y_mm - pa.y_mm;
                const double d  = std::hypot(dx, dy);
                if (d > 0.15 && d < minDist) minDist = d;
            }
        }
    }
    outGeom.pitch_mm = (minDist < 100.0) ? std::round(minDist * 100.0) / 100.0 : 0.0;
    return true;
}

}  // namespace db_detail

namespace
{
bool RewriteModFileModelClause(const std::filesystem::path& modPath,
                               std::string_view             modelUri,
                               std::array<double, 3>        offsetMm,
                               std::array<double, 3>        rotDeg,
                               bool                         removeOnly,
                               std::string*                 outErr)
{
    std::ifstream ifs(modPath, std::ios::binary);
    if (!ifs.is_open())
    {
        if (outErr) *outErr = "无法读取封装文件: " + PathToUtf8String(modPath);
        return false;
    }
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();
    if (content.empty())
    {
        if (outErr) *outErr = "封装文件内容为空";
        return false;
    }

    // Remove existing (model ...) clause(s)
    std::size_t pos = 0;
    while ((pos = content.find("(model ", pos)) != std::string::npos)
    {
        std::string_view slice;
        std::size_t endPos = 0;
        if (!TryExtractSubExpr(content, pos, slice, endPos)) break;
        std::size_t lineStart = pos;
        while (lineStart > 0 && (content[lineStart - 1] == ' ' || content[lineStart - 1] == '\t')) --lineStart;
        if (endPos < content.size() && content[endPos] == '\r') ++endPos;
        if (endPos < content.size() && content[endPos] == '\n') ++endPos;
        content.erase(lineStart, endPos - lineStart);
        pos = lineStart;
    }

    if (!removeOnly && !modelUri.empty())
    {
        std::ostringstream modClause;
        modClause << std::fixed << "\t(model \"" << EscapeSexprString(modelUri) << "\"\n"
                  << "\t\t(offset (xyz " << std::setprecision(4) << offsetMm[0] << ' ' << offsetMm[1] << ' ' << offsetMm[2] << "))\n"
                  << "\t\t(scale (xyz 1 1 1))\n"
                  << "\t\t(rotate (xyz " << std::setprecision(2) << rotDeg[0] << ' ' << rotDeg[1] << ' ' << rotDeg[2] << "))\n"
                  << "\t)\n";
        const std::size_t lastParen = content.rfind(')');
        if (lastParen != std::string::npos)
        {
            content.insert(lastParen, modClause.str());
        }
    }
    return WriteTextFileBinary(modPath, content, outErr);
}
}  // namespace

bool PartsDatabase::BindLocal3dModelToFootprint(std::string_view             footprint_id_or_fpid,
                                                const std::filesystem::path& source_3d_file,
                                                const std::filesystem::path& lib_root,
                                                std::array<double, 3>        offset_mm,
                                                std::array<double, 3>        rot_deg,
                                                std::string*                 out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(source_3d_file, ec))
    {
        if (out_err) *out_err = "3D 模型文件不存在";
        return false;
    }
    const std::string ext = ToLowerAscii(PathToUtf8String(source_3d_file.extension()));
    if (ext != ".step" && ext != ".stp" && ext != ".wrl")
    {
        if (out_err) *out_err = "仅支持 .step / .stp / .wrl 格式 3D 模型";
        return false;
    }

    const FootprintRecord* found = findFootprintLocked(footprint_id_or_fpid);
    if (!found)
    {
        if (out_err) *out_err = "未找到目标封装";
        return false;
    }
    FootprintRecord fpCopy = *found;

    std::string libNick = kLxFpUser;
    std::string fpStem  = StripLibPrefix(fpCopy.kicad_fpid.empty() ? fpCopy.footprint_id : fpCopy.kicad_fpid);
    if (const std::size_t col = fpCopy.kicad_fpid.find(':'); col != std::string::npos)
    {
        libNick = lixteen::util::SanitizeSafeFileStem(fpCopy.kicad_fpid.substr(0, col), kLxFpUser);
    }
    const std::string           shapesDirName = lixteen::util::SanitizeSafeFileStem(Model3dShapesDirForFpLib(libNick), "LX_3D_User.3dshapes");
    const std::filesystem::path m3dRoot       = lib_root / "3dmodels";
    const std::filesystem::path dstDir        = m3dRoot / lixteen::util::PathFromUtf8(shapesDirName);
    const std::string           baseStem      = lixteen::util::SanitizeSafeFileStem(StripFootprintDensitySuffix(fpStem), "footprint_3d");
    const std::filesystem::path dstModel      = dstDir / lixteen::util::PathFromUtf8(baseStem + ext);
    if (!lixteen::util::IsPathWithinDir(dstModel, m3dRoot))
    {
        if (out_err) *out_err = "3D 模型目标路径越界";
        return false;
    }
    std::filesystem::create_directories(dstDir, ec);
    const bool sameFile = std::filesystem::exists(dstModel, ec) && std::filesystem::equivalent(source_3d_file, dstModel, ec);
    ec.clear();
    if (!sameFile)
    {
        std::filesystem::copy_file(source_3d_file, dstModel, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
        {
            if (out_err) *out_err = "复制 3D 模型失败: " + ec.message();
            return false;
        }
    }

    const std::string uri = "${KICAD10_3DMODEL_DIR}/" + shapesDirName + "/" + baseStem + ext;
    if (!fpCopy.disk_mod_path.empty() && std::filesystem::is_regular_file(fpCopy.disk_mod_path, ec))
    {
        if (!RewriteModFileModelClause(fpCopy.disk_mod_path, uri, offset_mm, rot_deg, false, out_err))
        {
            return false;
        }
    }

    const auto bounds = Measure3dModelBoundsMm(dstModel);
    if (bounds.valid && bounds.size_z_mm > 0.05)
    {
        fpCopy.body_z_mm = std::round(bounds.size_z_mm * 100.0) / 100.0;
    }
    fpCopy.model_3d_path    = dstModel;
    fpCopy.updated_at_epoch = NowUnixSeconds();

    for (auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == ToLowerAscii(fpCopy.footprint_id))
        {
            f = fpCopy;
            break;
        }
    }
    if (!persistFootprintRow(fpCopy, out_err)) return false;

    // Sync extracted height_mm onto all parts referencing this footprint
    if (fpCopy.body_z_mm > 0.05)
    {
        const std::string fpBase = ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(fpCopy.footprint_id)));
        for (auto& p : m_parts)
        {
            if (ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(p.footprint_id))) == fpBase)
            {
                p.height_mm = fpCopy.body_z_mm;
                (void)persistPartRow(p, nullptr);
            }
        }
    }
    return true;
}

bool PartsDatabase::GenerateParametricStepForFootprint(std::string_view             footprint_id_or_fpid,
                                                       const std::filesystem::path& lib_root,
                                                       double                       height_mm_override,
                                                       std::string*                 out_err)
{
    FootprintRecord fpSnap;
    {
        std::shared_lock<std::shared_mutex> lk(m_mutex);
        const FootprintRecord* f = findFootprintLocked(footprint_id_or_fpid);
        if (!f)
        {
            if (out_err) *out_err = "未找到目标封装";
            return false;
        }
        fpSnap = *f;
    }

    IpcFootprintParams ip;
    const std::string lowId = ToLowerAscii(fpSnap.footprint_id);
    if (fpSnap.package_family == "chip" || fpSnap.package_family == "power_ind")
        ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::Chip2Pin);
    else if (fpSnap.package_family == "sot_sod")
        ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::SOT_SOD);
    else if (lowId.find("bga") != std::string::npos || lowId.find("wlcsp") != std::string::npos)
    {
        ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::BGA);
        if (fpSnap.pin_count >= 4)
        {
            const int side = std::clamp(static_cast<int>(std::round(std::sqrt(static_cast<double>(fpSnap.pin_count)))), 2, 32);
            ip.bga_rows = side;
            ip.bga_cols = side;
        }
    }
    else if (fpSnap.package_family == "qfn_qfp")
        ip = MakeDefaultIpcFootprintParams(lowId.find("qfp") != std::string::npos ? IpcPackageArchetype::QFP_LQFP : IpcPackageArchetype::QFN_DFN);
    else if (fpSnap.package_family == "connector")
        ip = MakeDefaultIpcFootprintParams(fpSnap.mount_type == "THT" ? IpcPackageArchetype::ConnectorTht : IpcPackageArchetype::ConnectorSmd);
    else
        ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::SOP_SOIC);

    const std::string rawFpStem = StripFootprintDensitySuffix(StripLibPrefix(fpSnap.kicad_fpid.empty() ? fpSnap.footprint_id : fpSnap.kicad_fpid));
    const std::string baseStem = lixteen::util::SanitizeSafeFileStem(rawFpStem, "footprint_3d");
    ip.custom_name = baseStem;
    if (fpSnap.pin_count > 0) ip.pin_count = fpSnap.pin_count;
    if (fpSnap.pitch_mm > 0.05) ip.pitch_mm = fpSnap.pitch_mm;
    if (fpSnap.body_w_mm > 0.1) ip.body_w_mm = fpSnap.body_w_mm;
    if (fpSnap.body_h_mm > 0.1) ip.body_h_mm = fpSnap.body_h_mm;
    ip.body_z_mm = (height_mm_override > 0.05) ? height_mm_override
                   : (fpSnap.body_z_mm > 0.05 ? fpSnap.body_z_mm : 1.0);

    IpcFootprintResult ipRes = ComputeIpc7351Footprint(ip);
    if (!ipRes.ok)
    {
        ipRes.ok            = true;
        ipRes.resolved_name = baseStem;
        ipRes.body_w_mm     = std::max(0.4, fpSnap.body_w_mm);
        ipRes.body_h_mm     = std::max(0.4, fpSnap.body_h_mm);
        ipRes.body_z_mm     = ip.body_z_mm;
    }
    const std::string stepText = SynthesizeIpc7351StepAp214(ip, ipRes);
    if (stepText.empty())
    {
        if (out_err) *out_err = "参数化 STEP 模型生成失败";
        return false;
    }

    std::string libNick = kLxFpUser;
    if (const std::size_t col = fpSnap.kicad_fpid.find(':'); col != std::string::npos)
        libNick = lixteen::util::SanitizeSafeFileStem(fpSnap.kicad_fpid.substr(0, col), kLxFpUser);
    std::error_code ec;
    const std::filesystem::path m3dRoot = lib_root / "3dmodels";
    const std::filesystem::path dstDir  = m3dRoot / lixteen::util::PathFromUtf8(lixteen::util::SanitizeSafeFileStem(Model3dShapesDirForFpLib(libNick), "LX_3D_User.3dshapes"));
    const std::filesystem::path stepPath = dstDir / lixteen::util::PathFromUtf8(baseStem + ".step");
    if (!lixteen::util::IsPathWithinDir(stepPath, m3dRoot))
    {
        if (out_err) *out_err = "参数化 STEP 输出路径越界";
        return false;
    }
    std::filesystem::create_directories(dstDir, ec);
    if (!WriteTextFileBinary(stepPath, stepText, out_err)) return false;

    return BindLocal3dModelToFootprint(footprint_id_or_fpid, stepPath, lib_root, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, out_err);
}

bool PartsDatabase::Unbind3dModelFromFootprint(std::string_view footprint_id_or_fpid,
                                               std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const FootprintRecord* found = findFootprintLocked(footprint_id_or_fpid);
    if (!found)
    {
        if (out_err) *out_err = "未找到目标封装";
        return false;
    }
    FootprintRecord fpCopy = *found;
    std::error_code ec;
    if (!fpCopy.disk_mod_path.empty() && std::filesystem::is_regular_file(fpCopy.disk_mod_path, ec))
    {
        if (!RewriteModFileModelClause(fpCopy.disk_mod_path, {}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, true, out_err))
        {
            return false;
        }
    }
    fpCopy.model_3d_path.clear();
    fpCopy.updated_at_epoch = NowUnixSeconds();
    for (auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == ToLowerAscii(fpCopy.footprint_id))
        {
            f = fpCopy;
            break;
        }
    }
    return persistFootprintRow(fpCopy, out_err);
}

bool PartsDatabase::ExportCatalogJson(const std::filesystem::path& path, bool custom_only) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return exportCatalogJsonLocked(path, custom_only);
}

bool PartsDatabase::exportCatalogJsonLocked(const std::filesystem::path& path, bool custom_only) const
{
    nlohmann::json fps   = nlohmann::json::array();
    nlohmann::json parts = nlohmann::json::array();

    for (const auto& f : m_footprints)
    {
        if (custom_only && f.source_kind != "user")
        {
            continue;
        }
        fps.push_back(FootprintToJson(f));
    }
    for (const auto& p : m_parts)
    {
        if (custom_only && !p.is_user_custom && !p.is_favorite)
        {
            continue;
        }
        parts.push_back(PartToJson(p));
    }

    const nlohmann::json root = {
        {"schema", "lixteen.parts_db.v1"},
        {"footprints", std::move(fps)},
        {"parts", std::move(parts)},
    };
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        return false;
    }
    const std::string dumped = root.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    ofs.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
    return ofs.good();
}

namespace
{

std::string SafeJsonStr(const nlohmann::json& obj, const char* key, std::string def = {})
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::move(def);
}

int SafeJsonInt(const nlohmann::json& obj, const char* key, int def = 0)
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    if (it == obj.end()) return def;
    if (it->is_number_integer())
    {
        const auto v = it->get<std::int64_t>();
        return static_cast<int>(std::clamp<std::int64_t>(v, INT_MIN, INT_MAX));
    }
    if (it->is_number_float())
    {
        const double v = it->get<double>();
        if (std::isfinite(v)) return static_cast<int>(std::clamp(v, static_cast<double>(INT_MIN), static_cast<double>(INT_MAX)));
    }
    return def;
}

std::int64_t SafeJsonInt64(const nlohmann::json& obj, const char* key, std::int64_t def = 0)
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_number_integer()) ? it->get<std::int64_t>() : def;
}

double SafeJsonDouble(const nlohmann::json& obj, const char* key, double def = 0.0)
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_number()) return def;
    const double v = it->get<double>();
    return std::isfinite(v) ? v : def;
}

bool SafeJsonBool(const nlohmann::json& obj, const char* key, bool def = false)
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
}

std::string SanitizeImportedWebUrl(std::string_view url)
{
    const std::string s = TrimAscii(url);
    const std::string low = ToLowerAscii(s);
    if (!(low.rfind("https://", 0) == 0 || low.rfind("http://", 0) == 0)) return {};
    for (unsigned char c : s)
    {
        if (c <= 0x20 || c == 0x7F || c == '"' || c == '\\') return {};
    }
    return s;
}

std::string SanitizeImportedLocalDocPath(std::string_view path_utf8)
{
    const std::string s = TrimAscii(path_utf8);
    if (s.empty()) return {};
    if (s.rfind("\\\\", 0) == 0 || s.rfind("//", 0) == 0) return {};  // block UNC / device paths
    const std::size_t dot = s.rfind('.');
    if (dot == std::string::npos || dot + 1 >= s.size()) return {};
    const std::string ext = ToLowerAscii(s.substr(dot + 1));
    static const char* const kAllowedExt[] = {"pdf", "png", "jpg", "jpeg", "gif", "bmp", "webp",
                                              "svg", "txt", "md", "csv", "htm", "html"};
    for (const char* e : kAllowedExt)
    {
        if (ext == e) return s;
    }
    return {};
}

}  // namespace

bool PartsDatabase::ImportCatalogJson(const std::filesystem::path& path,
                                      int*                         out_imported_count,
                                      std::string*                 out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    return importCatalogJsonLocked(path, out_imported_count, out_err);
}

bool PartsDatabase::importCatalogJsonLocked(const std::filesystem::path& path,
                                            int*                         out_imported_count,
                                            std::string*                 out_err)
{
    if (out_imported_count) *out_imported_count = 0;
    std::error_code szEc;
    const auto fileSz = std::filesystem::file_size(path, szEc);
    if (!szEc && fileSz > 64ULL * 1024ULL * 1024ULL)
    {
        if (out_err) *out_err = "JSON 物料库文件超过 64 MiB 上限";
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open())
    {
        if (out_err) *out_err = "无法打开 JSON 导入文件";
        return false;
    }
    std::string raw;
    raw.resize(static_cast<std::size_t>(std::min<std::uintmax_t>(szEc ? (64ULL * 1024ULL * 1024ULL) : fileSz, 64ULL * 1024ULL * 1024ULL)));
    if (!raw.empty())
    {
        ifs.read(raw.data(), static_cast<std::streamsize>(raw.size()));
        raw.resize(static_cast<std::size_t>(ifs.gcount()));
    }
    const nlohmann::json doc = nlohmann::json::parse(raw, nullptr, false);
    if (!doc.is_object())
    {
        if (out_err) *out_err = "JSON 物料库格式无效";
        return false;
    }

    int count = 0;
    if (const auto fpIt = doc.find("footprints"); fpIt != doc.end() && fpIt->is_array())
    {
        for (const auto& jf : *fpIt)
        {
            if (!jf.is_object()) continue;
            FootprintRecord rec;
            rec.footprint_id      = SafeJsonStr(jf, "footprint_id");
            rec.standard_code     = SafeJsonStr(jf, "standard_code", rec.footprint_id);
            rec.display_name      = SafeJsonStr(jf, "display_name", rec.standard_code);
            rec.package_family    = SafeJsonStr(jf, "package_family", "soic_tssop");
            rec.mount_type        = SafeJsonStr(jf, "mount_type", "SMD");
            rec.pin_count         = SafeJsonInt(jf, "pin_count", 2);
            rec.pitch_mm          = SafeJsonDouble(jf, "pitch_mm", 1.27);
            rec.body_w_mm         = SafeJsonDouble(jf, "body_w_mm", 3.0);
            rec.body_h_mm         = SafeJsonDouble(jf, "body_h_mm", 3.0);
            rec.ipc_density       = SafeJsonStr(jf, "ipc_density", "N");
            rec.keywords          = SafeJsonStr(jf, "keywords");
            rec.description       = SafeJsonStr(jf, "description");
            rec.kicad_fpid        = SafeJsonStr(jf, "kicad_fpid", rec.footprint_id);
            rec.density_tier      = SafeJsonStr(jf, "density_tier", ExtractFootprintDensityTier(rec.footprint_id));
            rec.base_footprint_id = SafeJsonStr(jf, "base_footprint_id", StripFootprintDensitySuffix(rec.footprint_id));
            rec.body_z_mm         = SafeJsonDouble(jf, "body_z_mm", 0.0);
            rec.silk_width_mm     = SafeJsonDouble(jf, "silk_width_mm", 0.10);
            rec.geom_fingerprint  = SafeJsonStr(jf, "geom_fingerprint");
            rec.aliases_json      = SafeJsonStr(jf, "aliases_json");
            rec.verify_status     = SafeJsonStr(jf, "verify_status", "verified");
            rec.verified_note     = SafeJsonStr(jf, "verified_note");
            const std::string sk  = SafeJsonStr(jf, "source_kind", "user");
            if (!rec.footprint_id.empty() && (sk == "user" || sk == "lcsc" || sk == "ai"))
            {
                rec.source_kind = sk;
                if (upsertCustomFootprintLocked(rec, nullptr))
                {
                    ++count;
                }
            }
        }
    }
    if (const auto ptIt = doc.find("parts"); ptIt != doc.end() && ptIt->is_array())
    {
        for (const auto& jp : *ptIt)
        {
            if (!jp.is_object()) continue;
            PartRecord rec;
            rec.part_id              = SafeJsonStr(jp, "part_id");
            rec.category             = SafeJsonStr(jp, "category", "resistor");
            rec.title                = SafeJsonStr(jp, "title");
            rec.symbol_lib_id        = SafeJsonStr(jp, "symbol_lib_id", "R");
            rec.value                = SafeJsonStr(jp, "value");
            rec.footprint_id         = SafeJsonStr(jp, "footprint_id");
            rec.package_code         = SafeJsonStr(jp, "package_code");
            rec.mpn                  = SafeJsonStr(jp, "mpn");
            rec.manufacturer         = SafeJsonStr(jp, "manufacturer");
            rec.lcsc_part            = SafeJsonStr(jp, "lcsc_part");
            rec.jlcpcb_class         = SafeJsonStr(jp, "jlcpcb_class", "Basic");
            rec.specs                = SafeJsonStr(jp, "specs");
            rec.datasheet_url        = SanitizeImportedWebUrl(SafeJsonStr(jp, "datasheet_url"));
            rec.keywords             = SafeJsonStr(jp, "keywords");
            rec.is_favorite          = SafeJsonBool(jp, "is_favorite", false);
            rec.is_user_custom       = SafeJsonBool(jp, "is_user_custom", true);
            rec.params_json          = SafeJsonStr(jp, "params_json");
            rec.lcsc_stock           = SafeJsonInt(jp, "lcsc_stock", -1);
            rec.lcsc_price_cny       = SafeJsonDouble(jp, "lcsc_price_cny", 0.0);
            rec.price_tiers_json     = SafeJsonStr(jp, "price_tiers_json");
            rec.market_updated_at    = SafeJsonInt64(jp, "market_updated_at", 0);
            rec.datasheet_local_path = SanitizeImportedLocalDocPath(SafeJsonStr(jp, "datasheet_local_path"));
            rec.image_url            = SanitizeImportedWebUrl(SafeJsonStr(jp, "image_url"));
            rec.image_local_path     = SanitizeImportedLocalDocPath(SafeJsonStr(jp, "image_local_path"));
            rec.purchase_url         = SanitizeImportedWebUrl(SafeJsonStr(jp, "purchase_url"));
            {
                const std::string rawLinks = SafeJsonStr(jp, "purchase_links_json");
                if (!rawLinks.empty())
                {
                    const auto plDoc = nlohmann::json::parse(rawLinks, nullptr, false);
                    if (plDoc.is_array())
                    {
                        nlohmann::json cleanArr = nlohmann::json::array();
                        for (const auto& item : plDoc)
                        {
                            if (item.is_string())
                            {
                                const std::string safeUrl = SanitizeImportedWebUrl(item.get<std::string>());
                                if (!safeUrl.empty()) cleanArr.push_back(safeUrl);
                            }
                            else if (item.is_object())
                            {
                                nlohmann::json cleanedObj = item;
                                if (item.contains("url") && item["url"].is_string())
                                {
                                    const std::string safeUrl = SanitizeImportedWebUrl(item["url"].get<std::string>());
                                    if (safeUrl.empty()) continue;
                                    cleanedObj["url"] = safeUrl;
                                }
                                cleanArr.push_back(std::move(cleanedObj));
                            }
                        }
                        rec.purchase_links_json = cleanArr.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
                    }
                }
            }
            rec.voltage_rating_v     = SafeJsonDouble(jp, "voltage_rating_v", 0.0);
            rec.current_rating_a     = SafeJsonDouble(jp, "current_rating_a", 0.0);
            rec.power_rating_w       = SafeJsonDouble(jp, "power_rating_w", 0.0);
            rec.tolerance_pct        = SafeJsonDouble(jp, "tolerance_pct", 0.0);
            rec.dcr_or_rds_mohm      = SafeJsonDouble(jp, "dcr_or_rds_mohm", 0.0);
            rec.efficiency_pct       = SafeJsonDouble(jp, "efficiency_pct", 0.0);
            rec.temp_max_c           = SafeJsonInt(jp, "temp_max_c", 0);
            rec.spec_tag             = SafeJsonStr(jp, "spec_tag");
            rec.height_mm            = SafeJsonDouble(jp, "height_mm", 0.0);
            rec.verify_status        = SafeJsonStr(jp, "verify_status", "verified");
            rec.verified_note        = SafeJsonStr(jp, "verified_note");
            rec.vin_range            = SafeJsonStr(jp, "vin_range");
            rec.vout_range           = SafeJsonStr(jp, "vout_range");
            rec.ripple_mv            = SafeJsonDouble(jp, "ripple_mv", 0.0);
            rec.subcategory          = SafeJsonStr(jp, "subcategory");
            rec.extra_specs_json     = SafeJsonStr(jp, "extra_specs_json");
            if (!rec.part_id.empty() && !rec.value.empty() && upsertCustomPartLocked(rec, nullptr))
            {
                ++count;
            }
        }
    }

    if (out_imported_count) *out_imported_count = count;
    return true;
}

bool PartsDatabase::ExportPortableLibraryBundleZip(const std::filesystem::path& zip_path,
                                                   const std::filesystem::path& user_lib_root,
                                                   std::string*                 out_err) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    std::vector<std::pair<std::string, std::string>> entries;

    // 1. Export full custom catalog JSON
    nlohmann::json fps   = nlohmann::json::array();
    nlohmann::json parts = nlohmann::json::array();
    for (const auto& f : m_footprints)
    {
        if (f.source_kind != "builtin") fps.push_back(FootprintToJson(f));
    }
    for (const auto& p : m_parts)
    {
        if (p.is_user_custom || p.is_favorite) parts.push_back(PartToJson(p));
    }
    const nlohmann::json root = {
        {"schema", "lixteen.parts_db.v3"},
        {"footprints", std::move(fps)},
        {"parts", std::move(parts)},
    };
    entries.emplace_back("catalog.json", root.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n");

    // 2. Pack user library files (.kicad_sym, .kicad_mod, .step, .wrl, photos, datasheets)
    std::error_code ec;
    if (!user_lib_root.empty() && std::filesystem::exists(user_lib_root, ec))
    {
        auto it = std::filesystem::recursive_directory_iterator(
            user_lib_root, std::filesystem::directory_options::skip_permission_denied, ec);
        auto end = std::filesystem::recursive_directory_iterator();
        for (; !ec && it != end; it.increment(ec))
        {
            std::error_code sec;
            if (it->is_symlink(sec) || sec) continue;
            if (!it->is_regular_file(sec) || sec) continue;
            const auto sz = it->file_size(sec);
            if (sec || sz > 32ULL * 1024ULL * 1024ULL) continue;
            std::ifstream ifs(it->path(), std::ios::binary);
            if (!ifs.is_open()) continue;
            std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            auto rel = std::filesystem::relative(it->path(), user_lib_root, sec);
            if (sec) continue;
            std::string relStr = PathToUtf8String(rel);
            std::replace(relStr.begin(), relStr.end(), '\\', '/');
            if (relStr.empty() || relStr.front() == '/' ||
                relStr.find("..") != std::string::npos || relStr.find(':') != std::string::npos)
            {
                continue;
            }
            entries.emplace_back("library/" + relStr, std::move(bytes));
        }
    }

    return lixteen::fab::WriteZipArchive(zip_path, entries, out_err);
}

bool PartsDatabase::ExportPartsCsvUtf8Bom(const std::filesystem::path& path) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    std::ostringstream oss;
    oss << "\xEF\xBB\xBF"
        << "PartID,Category,Title,Value,Footprint,Package,LCSC Part #,JLCPCB Class,MPN,Manufacturer,Specs\n";
    for (const auto& p : m_parts)
    {
        oss << EscapeCsv(p.part_id) << ','
            << EscapeCsv(p.category) << ','
            << EscapeCsv(p.title) << ','
            << EscapeCsv(p.value) << ','
            << EscapeCsv(p.footprint_id) << ','
            << EscapeCsv(p.package_code) << ','
            << EscapeCsv(p.lcsc_part) << ','
            << EscapeCsv(p.jlcpcb_class) << ','
            << EscapeCsv(p.mpn) << ','
            << EscapeCsv(p.manufacturer) << ','
            << EscapeCsv(p.specs) << '\n';
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        return false;
    }
    const std::string s = oss.str();
    ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
    return ofs.good();
}

FootprintPreviewGeometry PartsDatabase::GetFootprintPreview(std::string_view footprint_id_or_fpid) const
{
    const std::string trimmedInput = TrimAscii(footprint_id_or_fpid);
    if (trimmedInput.empty())
    {
        FootprintPreviewGeometry emptyOut;
        emptyOut.missing_disk_mod = true;
        return emptyOut;
    }

    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const FootprintRecord* rec = findFootprintLocked(trimmedInput);
    if (rec && !rec->disk_mod_path.empty())
    {
        struct ModPreviewCacheEntry
        {
            std::uint64_t            sizeBytes = 0;
            std::int64_t             mtimeTicks = 0;
            FootprintPreviewGeometry geom;
        };
        static std::mutex                                            s_modCacheMutex;
        static std::unordered_map<std::wstring, ModPreviewCacheEntry> s_modCache;

        std::error_code   ec;
        const auto&       fpPath     = rec->disk_mod_path;
        const auto        fSize      = std::filesystem::file_size(fpPath, ec);
        const bool        sizeOk     = !ec;
        const auto        fMtime     = std::filesystem::last_write_time(fpPath, ec);
        const auto        mtimeTicks = (!ec) ? static_cast<std::int64_t>(fMtime.time_since_epoch().count()) : 0;
        const std::wstring cacheKey  = fpPath.generic_wstring();

        if (sizeOk)
        {
            std::lock_guard<std::mutex> cacheLk(s_modCacheMutex);
            if (auto it = s_modCache.find(cacheKey);
                it != s_modCache.end() && it->second.sizeBytes == fSize && it->second.mtimeTicks == mtimeTicks)
            {
                FootprintPreviewGeometry cached = it->second.geom;
                if (rec->pitch_mm > 0.05 && cached.pitch_mm <= 0.05) cached.pitch_mm = rec->pitch_mm;
                return cached;
            }
        }

        FootprintPreviewGeometry geom;
        bool                     hasSmd = false, hasTht = false;
        if (ParseKicadModFilePreview(rec->disk_mod_path, geom, hasSmd, hasTht))
        {
            if (sizeOk)
            {
                std::lock_guard<std::mutex> cacheLk(s_modCacheMutex);
                if (s_modCache.size() > 128)
                {
                    s_modCache.clear();
                }
                s_modCache[cacheKey] = {static_cast<std::uint64_t>(fSize), mtimeTicks, geom};
            }
            if (rec->pitch_mm > 0.05 && geom.pitch_mm <= 0.05) geom.pitch_mm = rec->pitch_mm;
            return geom;
        }
    }

    // STRICT MANUFACTURING HONESTY:
    // Never fabricate a fake SOIC-8 preview for a non-builtin (user/project/LCSC/AI) footprint whose .kicad_mod is missing!
    if (rec && rec->source_kind != "builtin")
    {
        FootprintPreviewGeometry emptyOut;
        emptyOut.body_w_mm        = rec->body_w_mm > 0.1 ? rec->body_w_mm : 2.0;
        emptyOut.body_h_mm        = rec->body_h_mm > 0.1 ? rec->body_h_mm : 2.0;
        emptyOut.crtyd_w_mm       = emptyOut.body_w_mm + 0.6;
        emptyOut.crtyd_h_mm       = emptyOut.body_h_mm + 0.6;
        emptyOut.pitch_mm         = rec->pitch_mm;
        emptyOut.missing_disk_mod = true;
        return emptyOut;
    }

    const std::string key = rec ? rec->footprint_id : StripLibPrefix(trimmedInput);
    lixteen::agent::SynthFootprintSpec spec;
    if (!lixteen::agent::TryInferFootprintSpecFromName(key, spec))
    {
        if (!rec)
        {
            // Never fabricate a fake SOIC-8 when footprint is absent from DB and name is unrecognized!
            FootprintPreviewGeometry emptyOut;
            emptyOut.missing_disk_mod = true;
            return emptyOut;
        }
        spec.name = key.empty() ? "CustomFP" : key;
        if (rec->mount_type == "THT") spec.package_type = "pin_header_1xN";
        else if (rec->package_family == "qfn_qfp") spec.package_type = (rec->pin_count >= 32 && rec->pitch_mm >= 0.7) ? "lqfp" : "qfn";
        else if (rec->package_family == "soic_tssop") spec.package_type = (rec->pitch_mm <= 0.7 && rec->pitch_mm > 0.1) ? "tssop" : "soic";
        else spec.package_type = "soic";
        spec.pin_count    = rec->pin_count > 0 ? rec->pin_count : 8;
        spec.pitch_mm     = rec->pitch_mm;
    }
    else if (rec)
    {
        if (rec->pin_count > 0 && spec.pin_count <= 0) spec.pin_count = rec->pin_count;
        if (rec->pitch_mm > 0.05 && spec.pitch_mm <= 0.05) spec.pitch_mm = rec->pitch_mm;
    }

    std::vector<lixteen::agent::SynthFootprintPadInfo> pads;
    double                                            cw = 3.0, ch = 2.0;
    (void)lixteen::agent::SynthesizeKiCadFootprintMod(spec, &pads, &cw, &ch);

    FootprintPreviewGeometry out;
    out.body_w_mm  = (rec && rec->body_w_mm > 0.1) ? rec->body_w_mm : (cw * 0.75);
    out.body_h_mm  = (rec && rec->body_h_mm > 0.1) ? rec->body_h_mm : (ch * 0.75);
    out.crtyd_w_mm = cw;
    out.crtyd_h_mm = ch;
    out.pitch_mm   = rec ? rec->pitch_mm : spec.pitch_mm;

    for (const auto& sp : pads)
    {
        FootprintPadPreview p;
        p.number       = sp.number;
        p.x_mm         = sp.x_mm;
        p.y_mm         = sp.y_mm;
        p.w_mm         = sp.width_mm;
        p.h_mm         = sp.height_mm;
        p.drill_mm     = sp.drill_mm;
        p.is_thru_hole = (sp.pad_type == "thru_hole" || sp.pad_type == "np_thru_hole");
        p.is_circle    = (sp.shape == "circle");
        if (p.is_thru_hole) ++out.tht_pad_count;
        else ++out.smd_pad_count;
        out.pads.push_back(std::move(p));
    }
    return out;
}

std::filesystem::path ResolveActiveLibraryRoot(const std::filesystem::path& user_settings_dir)
{
    const std::filesystem::path defaultRoot = user_settings_dir / "libraries";
    if (user_settings_dir.empty()) return defaultRoot;

    std::error_code ec;
    const std::filesystem::path cfgPath = user_settings_dir / "lixteen_library_config.json";
    if (std::filesystem::exists(cfgPath, ec) && std::filesystem::is_regular_file(cfgPath, ec))
    {
        std::ifstream ifs(cfgPath, std::ios::binary);
        if (ifs.is_open())
        {
            const nlohmann::json j = nlohmann::json::parse(ifs, nullptr, false);
            if (j.is_object())
            {
                const std::string custom = TrimAscii(SafeJsonStr(j, "library_root"));
                if (!custom.empty() && !lixteen::util::IsUncOrDevicePath(custom))
                {
                    const std::filesystem::path p = lixteen::util::PathFromUtf8(custom);
                    if (p.is_absolute() && !lixteen::util::IsUncOrDevicePath(p)) return p;
                }
            }
        }
    }
    return defaultRoot;
}

bool SaveActiveLibraryRootConfig(const std::filesystem::path& user_settings_dir,
                                 const std::filesystem::path& new_lib_root,
                                 bool                         migrate_existing,
                                 std::string*                 out_err)
{
    if (out_err) out_err->clear();
    if (user_settings_dir.empty() || new_lib_root.empty())
    {
        if (out_err) *out_err = "库根目录路径不能为空";
        return false;
    }

    std::error_code ec;
    const std::filesystem::path oldRoot = ResolveActiveLibraryRoot(user_settings_dir);
    std::filesystem::create_directories(user_settings_dir, ec);
    std::filesystem::create_directories(new_lib_root, ec);
    if (ec)
    {
        if (out_err) *out_err = "无法创建目标库根目录: " + ec.message();
        return false;
    }
    for (const char* sub : {"symbols", "footprints", "3dmodels", "datasheets", "photos"})
    {
        std::filesystem::create_directories(new_lib_root / sub, ec);
    }

    if (migrate_existing && !oldRoot.empty() && std::filesystem::exists(oldRoot, ec))
    {
        const bool sameDir = std::filesystem::equivalent(oldRoot, new_lib_root, ec);
        ec.clear();
        if (!sameDir)
        {
            const auto copyOpts =
                std::filesystem::copy_options::recursive | std::filesystem::copy_options::skip_existing;
            for (const char* sub : {"symbols", "footprints", "3dmodels", "datasheets", "photos"})
            {
                const auto src = oldRoot / sub;
                if (std::filesystem::is_directory(src, ec))
                {
                    std::filesystem::copy(src, new_lib_root / sub, copyOpts, ec);
                    ec.clear();
                }
            }
            const auto oldDb = oldRoot / "lixteen_parts_db.sqlite";
            if (std::filesystem::is_regular_file(oldDb, ec))
            {
                std::filesystem::copy_file(oldDb, new_lib_root / "lixteen_parts_db.sqlite",
                                           std::filesystem::copy_options::skip_existing, ec);
                ec.clear();
            }
        }
    }

    nlohmann::json cfg;
    cfg["version"]      = 2;
    cfg["library_root"] = PathToUtf8String(new_lib_root);
    return WriteTextFileBinary(user_settings_dir / "lixteen_library_config.json", cfg.dump(2) + "\n", out_err);
}

bool ExportBuiltinStockLibraries(const std::filesystem::path& share_kicad_root,
                                 std::string*                 out_err,
                                 bool                         overwrite_existing)
{
    if (out_err) out_err->clear();
    if (share_kicad_root.empty())
    {
        if (out_err) *out_err = "目标库根目录为空";
        return false;
    }

    std::error_code ec;
    const std::filesystem::path symbolsDir    = share_kicad_root / "symbols";
    const std::filesystem::path footprintsDir = share_kicad_root / "footprints";
    const std::filesystem::path modelsDir     = share_kicad_root / "3dmodels";
    const std::filesystem::path blocksDir     = share_kicad_root / "blocks";
    const std::filesystem::path templateDir   = share_kicad_root / "template";
    const std::filesystem::path stampPath     = share_kicad_root / ".lixteen_stock_stamp";

    // Build a deterministic fingerprint of catalog counts + user tombstone DB metadata so
    // already-seeded installations skip 300+ file stats & 8 full .kicad_sym scans on cold launch.
    const auto computeStockStamp = [&]() -> std::string
    {
        std::ostringstream ss;
        ss << "lixteen_stock_v1"
           << "|fp=" << BuiltinFootprintCatalog().size()
           << "|parts=" << BuiltinPartsCatalog().size()
           << "|sym_libs=" << AllStandardSymbolLibNicks().size()
           << "|fp_libs=" << AllStandardFootprintLibNicks().size();
        const std::filesystem::path dbFile = share_kicad_root / "lixteen_parts_db.sqlite";
        const std::filesystem::path walFile = share_kicad_root / "lixteen_parts_db.sqlite-wal";
        std::error_code dbEc;
        if (std::filesystem::is_regular_file(dbFile, dbEc))
        {
            const auto sz = std::filesystem::file_size(dbFile, dbEc);
            const auto mt = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::filesystem::last_write_time(dbFile, dbEc).time_since_epoch())
                    .count());
            ss << "|db=" << sz << ":" << mt;
        }
        else
        {
            ss << "|db=none";
        }
        if (std::filesystem::is_regular_file(walFile, dbEc))
        {
            const auto wsz = std::filesystem::file_size(walFile, dbEc);
            const auto wmt = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::filesystem::last_write_time(walFile, dbEc).time_since_epoch())
                    .count());
            ss << "|wal=" << wsz << ":" << wmt;
        }
        return ss.str();
    };

    const std::string expectedStamp = computeStockStamp();

    if (!overwrite_existing && std::filesystem::is_regular_file(stampPath, ec))
    {
        std::ifstream stampIn(stampPath, std::ios::binary);
        std::string   existingStamp;
        if (stampIn)
        {
            std::getline(stampIn, existingStamp);
            while (!existingStamp.empty() && (existingStamp.back() == '\r' || existingStamp.back() == '\n'))
                existingStamp.pop_back();
        }
        if (existingStamp == expectedStamp)
        {
            bool intact = std::filesystem::is_regular_file(templateDir / "sym-lib-table", ec) &&
                          std::filesystem::is_regular_file(templateDir / "fp-lib-table", ec);
            if (intact)
            {
                for (const auto& sNick : AllStandardSymbolLibNicks())
                {
                    if (!std::filesystem::is_regular_file(symbolsDir / (sNick + ".kicad_sym"), ec))
                    {
                        intact = false;
                        break;
                    }
                }
            }
            if (intact)
            {
                for (const auto& libNick : AllStandardFootprintLibNicks())
                {
                    if (!std::filesystem::is_directory(footprintsDir / (libNick + ".pretty"), ec))
                    {
                        intact = false;
                        break;
                    }
                }
            }
            if (intact)
            {
                return true;
            }
        }
    }

    const bool fresh = !overwrite_existing && !std::filesystem::exists(footprintsDir, ec) && !ec
                       && !std::filesystem::exists(modelsDir, ec) && !ec;
    std::filesystem::create_directories(symbolsDir, ec);
    std::filesystem::create_directories(footprintsDir, ec);
    std::filesystem::create_directories(modelsDir, ec);
    std::filesystem::create_directories(blocksDir, ec);
    std::filesystem::create_directories(templateDir, ec);

    // 1. Unified Lixteen Standard Footprints & 1:1 Matched 3D Models across 8 LX_FP_* libraries
    //    Includes BOTH Standard (N) and High-Density (_HD) compact variants with 0.10mm fine silkscreen!
    for (const auto& libNick : AllStandardFootprintLibNicks())
    {
        std::filesystem::create_directories(footprintsDir / (libNick + ".pretty"), ec);
        std::filesystem::create_directories(modelsDir / Model3dShapesDirForFpLib(libNick), ec);
    }

    // When non-destructively seeding an existing <LibRoot>, respect any user-deleted builtin tombstones
    // recorded in `<LibRoot>/lixteen_parts_db.sqlite` so deleted builtin footprints/symbols NEVER resurrect on restart!
    std::set<std::pair<std::string, std::string>> tombstones;
#if defined(LIXTEEN_HAS_SQLITE3)
    if (!overwrite_existing)
    {
        const std::filesystem::path dbFile = share_kicad_root / "lixteen_parts_db.sqlite";
        if (std::filesystem::is_regular_file(dbFile, ec))
        {
            sqlite3* roDb = nullptr;
            const std::string u8 = PathToUtf8String(dbFile);
            if (sqlite3_open_v2(u8.c_str(), &roDb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK && roDb)
            {
                sqlite3_stmt* st = nullptr;
                if (sqlite3_prepare_v2(roDb, "SELECT kind, item_id FROM deleted_builtins;", -1, &st, nullptr) == SQLITE_OK)
                {
                    while (sqlite3_step(st) == SQLITE_ROW)
                    {
                        const unsigned char* k = sqlite3_column_text(st, 0);
                        const unsigned char* v = sqlite3_column_text(st, 1);
                        if (k && v)
                        {
                            tombstones.emplace(ToLowerAscii(reinterpret_cast<const char*>(k)),
                                               ToLowerAscii(reinterpret_cast<const char*>(v)));
                        }
                    }
                    sqlite3_finalize(st);
                }
                sqlite3_close_v2(roDb);
            }
        }
    }
#endif
    auto isTombstoned = [&](const char* kind, std::string_view id) -> bool {
        return !tombstones.empty() && tombstones.count({kind, ToLowerAscii(TrimAscii(id))}) != 0;
    };

    // Only the initial seed can run in parallel. Keep updates, tombstone
    // checks and all SQLite access on the caller. Density variants share a
    // STEP file and must reach the writer in the original catalog order.
    struct SeedItem
    {
        const FootprintRecord* record;
        std::string lib;
        std::string name;
    };
    const unsigned workers = fresh ? std::clamp(std::thread::hardware_concurrency(), 1u, 4u) : 1u;
    std::vector<std::vector<SeedItem>> jobs(workers);
    std::map<std::string, size_t> owners;
    std::set<std::string> emittedFpKeys;
    for (const auto& rec : BuiltinFootprintCatalog())
    {
        std::string libNick = StandardFpLibNickForFamily(rec.package_family);
        std::string fpName  = rec.footprint_id;
        if (const std::size_t col = rec.kicad_fpid.find(':'); col != std::string::npos)
        {
            libNick = rec.kicad_fpid.substr(0, col);
            fpName  = rec.kicad_fpid.substr(col + 1);
        }
        const std::string dedupKey = ToLowerAscii(libNick + ":" + fpName);
        if (!emittedFpKeys.insert(dedupKey).second) continue;
        if (!overwrite_existing &&
            (isTombstoned("footprint", rec.footprint_id) ||
             isTombstoned("footprint", rec.kicad_fpid) ||
             isTombstoned("footprint", fpName)))
        {
            continue;
        }

        const auto key = ToLowerAscii(Model3dShapesDirForFpLib(libNick) + "/" +
                                      StripFootprintDensitySuffix(fpName));
        const size_t owner = owners.try_emplace(key, owners.size() % workers).first->second;
        jobs[owner].push_back({&rec, std::move(libNick), std::move(fpName)});
    }

    auto emitFootprint = [&](const SeedItem& item, std::string* error) -> bool {
        const auto& rec = *item.record;
        const auto& libNick = item.lib;
        const auto& fpName = item.name;
        std::error_code fileEc;
        lixteen::agent::SynthFootprintSpec spec;
        if (!lixteen::agent::TryInferFootprintSpecFromName(fpName, spec))
        {
            if (!lixteen::agent::TryInferFootprintSpecFromName(rec.footprint_id, spec))
            {
                spec.package_type = (rec.mount_type == "THT") ? "pin_header_1xN" : "soic";
            }
        }
        spec.name         = fpName;
        spec.high_density = (ToLowerAscii(rec.density_tier) == "hd");
        if (rec.pin_count > 0 && spec.pin_count <= 0) spec.pin_count = rec.pin_count;
        if (rec.pitch_mm > 0.05 && spec.pitch_mm <= 0.05) spec.pitch_mm = rec.pitch_mm;
        if (rec.body_w_mm > 0.1 && spec.body_width_mm <= 0.1) spec.body_width_mm = rec.body_w_mm;
        if (rec.body_h_mm > 0.1 && spec.body_height_mm <= 0.1) spec.body_height_mm = rec.body_h_mm;

        const std::filesystem::path prettyDir     = footprintsDir / (libNick + ".pretty");
        const std::string           shapesDirName = Model3dShapesDirForFpLib(libNick);
        const std::filesystem::path modelDiskDir  = modelsDir / shapesDirName;
        const std::string           uriPrefix     = "${KICAD10_3DMODEL_DIR}/" + shapesDirName;

        // Non-destructive seeding: NEVER overwrite user-edited `.kicad_mod` on restart or upgrade!
        const std::filesystem::path expectedModPath = prettyDir / (fpName + ".kicad_mod");
        if (overwrite_existing || !std::filesystem::exists(expectedModPath, fileEc))
        {
            if (!lixteen::agent::WriteFootprintModFileWithModelDir(prettyDir, spec, modelDiskDir, uriPrefix, error))
            {
                return false;
            }
        }

        // Also emit a matching watertight ISO-10303-21 AP214 .step 3D CAD model for MCAD/STEP export
        const std::string baseFpStem = StripFootprintDensitySuffix(fpName);
        const std::filesystem::path stepPath = modelDiskDir / (baseFpStem + ".step");
        if (!std::filesystem::exists(stepPath, fileEc))
        {
            const bool usb = baseFpStem == "USB_C_16P_SMD_H";
            if (usb || (baseFpStem.starts_with("HDR_1x") && baseFpStem.ends_with("_P2.54_V")))
            {
                return WriteTextFileBinary(stepPath, stock::ConnectorStep(baseFpStem, usb,
                                           rec.pin_count, rec.pitch_mm), error);
            }
            IpcFootprintParams ip;
            if (rec.package_family == "chip" || rec.package_family == "power_ind")
                ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::Chip2Pin);
            else if (rec.package_family == "sot_sod")
                ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::SOT_SOD);
            else if (rec.package_family == "qfn_qfp")
            {
                const std::string lowStem = ToLowerAscii(baseFpStem);
                const bool isBgaLike = (lowStem.find("bga") != std::string::npos ||
                                        lowStem.find("wlcsp") != std::string::npos ||
                                        lowStem.find("csp-") != std::string::npos ||
                                        lowStem.find("csp_") != std::string::npos);
                ip = MakeDefaultIpcFootprintParams(
                    isBgaLike
                        ? IpcPackageArchetype::BGA
                        : (lowStem.find("qfp") != std::string::npos
                               ? IpcPackageArchetype::QFP_LQFP
                               : IpcPackageArchetype::QFN_DFN));
                if (isBgaLike && rec.pin_count >= 4)
                {
                    const int side = std::clamp(
                        static_cast<int>(std::round(std::sqrt(static_cast<double>(rec.pin_count)))), 2, 32);
                    ip.bga_rows = side;
                    ip.bga_cols = side;
                }
            }
            else if (rec.package_family == "connector")
                ip = MakeDefaultIpcFootprintParams(
                    rec.mount_type == "THT" ? IpcPackageArchetype::ConnectorTht : IpcPackageArchetype::ConnectorSmd);
            else
                ip = MakeDefaultIpcFootprintParams(IpcPackageArchetype::SOP_SOIC);

            ip.custom_name = baseFpStem;
            if (rec.pin_count > 0) ip.pin_count = rec.pin_count;
            if (rec.pitch_mm > 0.05) ip.pitch_mm = rec.pitch_mm;
            if (rec.body_w_mm > 0.1) ip.body_w_mm = rec.body_w_mm;
            if (rec.body_h_mm > 0.1) ip.body_h_mm = rec.body_h_mm;
            if (rec.body_z_mm > 0.05) ip.body_z_mm = rec.body_z_mm;
            IpcFootprintResult ipRes = ComputeIpc7351Footprint(ip);
            if (!ipRes.ok)
            {
                ipRes.ok         = true;
                ipRes.resolved_name = baseFpStem;
                ipRes.body_w_mm  = std::max(0.4, rec.body_w_mm);
                ipRes.body_h_mm  = std::max(0.4, rec.body_h_mm);
                ipRes.body_z_mm  = std::max(0.3, rec.body_z_mm > 0.05 ? rec.body_z_mm : 0.8);
            }
            const std::string stepText = SynthesizeIpc7351StepAp214(ip, ipRes);
            if (!stepText.empty())
            {
                (void)WriteTextFileBinary(stepPath, stepText, nullptr);
            }
        }
        return true;
    };

    std::vector<std::string> errors(workers);
    auto writeGroup = [&](unsigned group) {
        for (const auto& item : jobs[group])
            if (!emitFootprint(item, &errors[group]))
                return false;
        return true;
    };
    std::vector<std::future<bool>> pending;
    for (unsigned i = 1; i < workers; ++i)
        pending.push_back(std::async(std::launch::async | std::launch::deferred, writeGroup, i));
    bool ok = writeGroup(0);
    for (auto& job : pending)
        if (!job.get()) ok = false;
    if (!ok)
    {
        for (const auto& error : errors)
            if (out_err && !error.empty()) { *out_err = error; break; }
        return false;
    }

    // 2. Unified Lixteen Standard Symbol Libraries (8 LX_SYM_* libraries — functional topology & multi-unit MCUs)
    std::map<std::string, std::vector<lixteen::agent::SynthSymbolSpec>> symLibBuckets;
    std::map<std::string, std::set<std::string>>                        symLibSeen;
    for (const auto& sNick : AllStandardSymbolLibNicks())
    {
        symLibBuckets[sNick] = {};
    }

    auto pushSymToLib = [&](const std::string& libNick, lixteen::agent::SynthSymbolSpec sp)
    {
        sp.name = SanitizeSymbolItemName(TrimAscii(StripLibPrefix(sp.name)));
        if (sp.name.empty()) return;
        const std::string low = ToLowerAscii(sp.name);
        if (!overwrite_existing &&
            (isTombstoned("symbol", libNick + ":" + sp.name) || isTombstoned("symbol", sp.name)))
        {
            return;
        }
        if (!symLibSeen[libNick].insert(low).second) return;
        if (!sp.default_footprint.empty() && sp.default_footprint.find(':') == std::string::npos)
        {
            const auto normFp = NormalizeFootprintNameToLixteenStandard(sp.default_footprint);
            sp.default_footprint = normFp.full_fpid;
        }
        symLibBuckets[libNick].push_back(std::move(sp));
    };

    // 2a. LX_SYM_PowerNet
    static constexpr const char* kPowerNames[] = {
        "GND", "AGND", "DGND", "PGND", "SGND", "EARTH",
        "PWR_BAR", "PWR_ARROW", "PWR_WAVE", "PWR_CIRCLE",
        "+1V2", "+1V8", "+2V5", "+3V3", "+5V", "+9V", "+12V", "+24V",
        "-5V", "-12V",
        "VCC", "VDD", "VBUS", "VBAT", "VSYS", "PWR_FLAG",
    };
    for (const char* pName : kPowerNames)
    {
        lixteen::agent::SynthSymbolSpec sp;
        if (lixteen::agent::TryBuildBuiltinSymbolSpec(pName, sp))
        {
            pushSymToLib(kLxSymPowerNet, std::move(sp));
        }
    }

    // 2b. Core built-in templates categorized into their exact LX_SYM_* libraries
    static const std::vector<std::pair<std::string, std::string>> kCategorizedTemplates = {
        {kLxSymPassive, "R"}, {kLxSymPassive, "C"}, {kLxSymPassive, "C_Electrolytic"}, {kLxSymPassive, "C_Tantalum"},
        {kLxSymPassive, "L"}, {kLxSymPassive, "FB"},
        {kLxSymDiscrete, "D"}, {kLxSymDiscrete, "D_Schottky"}, {kLxSymDiscrete, "LED"}, {kLxSymDiscrete, "D_TVS"},
        {kLxSymDiscrete, "Q_NMOS_GSD"}, {kLxSymDiscrete, "Q_PMOS_GSD"}, {kLxSymDiscrete, "Q_NMOS_SOIC8"},
        {kLxSymDiscrete, "Q_NPN_BEC"}, {kLxSymDiscrete, "Q_PNP_BEC"},
        {kLxSymPowerIc, "AMS1117-3.3"}, {kLxSymPowerIc, "ME6211C33"}, {kLxSymPowerIc, "XC6206"},
        {kLxSymPowerIc, "SY8089A"}, {kLxSymPowerIc, "TPS563201"}, {kLxSymPowerIc, "TPS54331"},
        {kLxSymPowerIc, "LM2596S"}, {kLxSymPowerIc, "TP4056"},
        {kLxSymMcuMpu, "MCU_Generic_16"}, {kLxSymMcuMpu, "CH32V003F4U6_QFN20"},
        {kLxSymMcuMpu, "STM32G031K8U6_QFN32"}, {kLxSymMcuMpu, "STM32F103C8T6_LQFP48"},
        {kLxSymMcuMpu, "STM32F407VET6_LQFP100"}, {kLxSymMcuMpu, "ESP32-S3-WROOM-1"}, {kLxSymMcuMpu, "RP2040_QFN56"},
        {kLxSymAnalogLogic, "LM358"}, {kLxSymAnalogLogic, "NE555"}, {kLxSymAnalogLogic, "CH340N"},
        {kLxSymAnalogLogic, "CP2102N_QFN24"}, {kLxSymAnalogLogic, "AT24C02"}, {kLxSymAnalogLogic, "W25Q32"},
        {kLxSymAnalogLogic, "TCA9548A"},
        {kLxSymConnMech, "Crystal"}, {kLxSymConnMech, "Crystal_4Pin"}, {kLxSymConnMech, "USB_C_Power"},
        {kLxSymConnMech, "SW_Push"}, {kLxSymConnMech, "SW_Push_4Pin"}, {kLxSymConnMech, "TestPoint"},
    };
    for (const auto& [libNick, tmpl] : kCategorizedTemplates)
    {
        lixteen::agent::SynthSymbolSpec sp;
        if (lixteen::agent::TryBuildBuiltinSymbolSpec(tmpl, sp))
        {
            pushSymToLib(libNick, std::move(sp));
        }
    }
    for (int n = 2; n <= 16; ++n)
    {
        char buf[32] = {};
        std::snprintf(buf, sizeof(buf), "Conn_01x%02d", n);
        lixteen::agent::SynthSymbolSpec sp;
        if (lixteen::agent::TryBuildBuiltinSymbolSpec(buf, sp))
        {
            pushSymToLib(kLxSymConnMech, std::move(sp));
        }
    }

    for (const auto& [libNick, specs] : symLibBuckets)
    {
        const std::filesystem::path symPath = symbolsDir / (libNick + ".kicad_sym");
        const bool alreadyExists =
            std::filesystem::exists(symPath, ec) && std::filesystem::file_size(symPath, ec) > 32;
        bool forceUpgradePowerNet = false;
        std::string existingSymContent;
        if (alreadyExists && !overwrite_existing && libNick != kLxSymUser)
        {
            std::ifstream ifs(symPath, std::ios::binary);
            if (ifs)
            {
                existingSymContent.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            }
            if (libNick == kLxSymPowerNet &&
                (existingSymContent.find("\"PWR_ARROW\"") == std::string::npos ||
                 existingSymContent.find("\"SGND\"") == std::string::npos ||
                 existingSymContent.find("2.794") != std::string::npos))
            {
                forceUpgradePowerNet = true;
            }
        }
        if (!overwrite_existing && alreadyExists && !forceUpgradePowerNet)
        {
            // Preserve user's in-place edits and all LX_SYM_User symbols across restarts & upgrades,
            // while seamlessly appending newly introduced non-tombstoned standard symbols (e.g. C_Electrolytic, C_Tantalum)!
            if (libNick != kLxSymUser && !specs.empty())
            {
                std::vector<lixteen::agent::SynthSymbolSpec> missingSpecs;
                for (const auto& sp : specs)
                {
                    if (existingSymContent.find("(symbol \"" + sp.name + "\"") == std::string::npos)
                    {
                        missingSpecs.push_back(sp);
                    }
                }
                if (!missingSpecs.empty())
                {
                    (void)lixteen::agent::UpsertSymbolsIntoKiCadSymLib(symPath, missingSpecs, nullptr);
                }
            }
            continue;
        }
        if (overwrite_existing || forceUpgradePowerNet)
        {
            std::filesystem::remove(symPath, ec);
        }
        if (specs.empty())
        {
            const std::string emptyLib =
                "(kicad_symbol_lib\n\t(version 20251024)\n\t(generator \"lixteen_standard_lib\")\n"
                "\t(generator_version \"10.0\")\n)\n";
            if (!WriteTextFileBinary(symPath, emptyLib, out_err)) return false;
        }
        else
        {
            if (!lixteen::agent::UpsertSymbolsIntoKiCadSymLib(symPath, specs, out_err)) return false;
        }
    }

    // 3. Template defaults: design-block-lib-table & pagelayout_default.kicad_wks
    const std::filesystem::path designBlockTbl = templateDir / "design-block-lib-table";
    if (!std::filesystem::exists(designBlockTbl, ec))
    {
        if (!WriteTextFileBinary(designBlockTbl, "(design_block_lib_table\n\t(version 7)\n)\n", out_err))
        {
            return false;
        }
    }

    const std::filesystem::path wksPath = templateDir / "pagelayout_default.kicad_wks";
    if (!std::filesystem::exists(wksPath, ec))
    {
        if (!WriteTextFileBinary(wksPath, DefaultPageLayoutWksContent(), out_err))
        {
            return false;
        }
    }

    // 4. Write clean unified template/{sym-lib-table, fp-lib-table} containing ONLY Lixteen native LX_* libraries
    //    (No 156 legacy bloated KiCad stock libraries — fast, clean, unified naming!)
    auto emitUnifiedLibTable = [&](const std::filesystem::path& tablePath,
                                   bool isSym,
                                   const std::vector<std::pair<std::string, std::string>>& libs) -> bool
    {
        std::ostringstream oss;
        oss << "(" << (isSym ? "sym_lib_table" : "fp_lib_table") << "\n\t(version 7)\n";
        for (const auto& [stem, descr] : libs)
        {
            const std::string uri = isSym
                                        ? ("${KICAD10_SYMBOL_DIR}/" + stem + ".kicad_sym")
                                        : ("${KICAD10_FOOTPRINT_DIR}/" + stem + ".pretty");
            oss << "\t(lib (name \"" << EscapeSexprString(stem) << "\") (type \"KiCad\") (uri \""
                << EscapeSexprString(uri) << "\") (options \"\") (descr \""
                << EscapeSexprString(descr) << "\"))\n";
        }
        oss << ")\n";
        return WriteTextFileBinary(tablePath, oss.str(), out_err);
    };

    if (!emitUnifiedLibTable(
            templateDir / "sym-lib-table",
            true,
            {
                {kLxSymPowerNet,    "Lixteen 标准电源与地网络符号库"},
                {kLxSymPassive,     "Lixteen 标准无源器件符号库 (阻/容/感/磁珠)"},
                {kLxSymDiscrete,    "Lixteen 标准分立半导体符号库 (二极管/LED/TVS/MOS/BJT)"},
                {kLxSymPowerIc,     "Lixteen 标准电源芯片符号库 (功能拓扑排脚)"},
                {kLxSymMcuMpu,      "Lixteen 标准处理器/MCU 符号库 (大芯片多 Unit 分区)"},
                {kLxSymAnalogLogic, "Lixteen 标准模拟与接口符号库"},
                {kLxSymConnMech,    "Lixteen 标准连接器/晶振/按键/测试点符号库"},
                {kLxSymUser,        "Lixteen 用户自建 / 立创导入 / AI 建库符号归档"},
            }))
    {
        return false;
    }

    if (!emitUnifiedLibTable(
            templateDir / "fp-lib-table",
            false,
            {
                {kLxFpChip,      "Lixteen 片式无源封装库 (含标准与高密 _HD · 0.10mm 细丝印 + 3D)"},
                {kLxFpDiscrete,  "Lixteen 分立半导体封装库 (SOT/SOD/SMA/TO/LED + 3D)"},
                {kLxFpIcDual,    "Lixteen 双边 IC 封装库 (SOIC/MSOP/TSSOP/DFN + _HD + 3D)"},
                {kLxFpIcQuad,    "Lixteen 四边与阵列 IC 封装库 (QFN/LQFP/BGA + _HD + 3D)"},
                {kLxFpPowerInd,  "Lixteen 功率屏蔽电感与电源模块封装库 (+ 3D)"},
                {kLxFpConn,      "Lixteen 连接器封装库 (排针/USB-C/FPC/XH/GH + 3D)"},
                {kLxFpCrystalSw, "Lixteen 晶振/按键/测试点/定位孔封装库 (+ 3D)"},
                {kLxFpUser,      "Lixteen 用户自建 / 立创导入 / AI 建库封装归档"},
            }))
    {
        return false;
    }

    (void)WriteTextFileBinary(stampPath, expectedStamp + "\n", nullptr);
    return true;
}

}  // namespace lixteen::library
