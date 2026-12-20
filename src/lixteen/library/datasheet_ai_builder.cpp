#include "lixteen/library/datasheet_ai_builder.h"
#include <lixteen/contracts/library_contract.h>
#include "lixteen/util/fs.h"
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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

namespace lixteen::library
{

namespace
{

using json = nlohmann::json;

inline std::string Trim(std::string_view sv) { return lixteen::util::TrimAscii(sv); }
inline std::string ToLower(std::string_view sv) { return lixteen::util::ToLowerAscii(sv); }
inline std::string ToUpper(std::string_view sv) { return lixteen::util::ToUpperAscii(sv); }

std::string SanitizeFilenameStem(std::string_view raw)
{
    return lixteen::util::SanitizeSafeFileStem(raw, "LX_Part");
}

std::string JsonString(const json& obj, const char* key, std::string_view fallback = {})
{
    if (!obj.is_object() || !obj.contains(key)) return std::string(fallback);
    const auto& v = obj[key];
    if (v.is_string()) return Trim(v.get<std::string>());
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    if (v.is_number_float())
    {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "%.4g", v.get<double>());
        return buf;
    }
    if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
    return std::string(fallback);
}

double ParseFirstDouble(std::string_view sv, double fallback = 0.0)
{
    std::string num;
    bool started = false;
    bool dot = false;
    for (unsigned char c : sv)
    {
        if (!started && (c == '-' || c == '+' || std::isdigit(c)))
        {
            started = true;
            num.push_back(static_cast<char>(c));
        }
        else if (started && std::isdigit(c))
        {
            num.push_back(static_cast<char>(c));
        }
        else if (started && c == '.' && !dot)
        {
            dot = true;
            num.push_back('.');
        }
        else if (started)
        {
            break;
        }
    }
    if (num.empty() || num == "-" || num == "+") return fallback;
    char* end = nullptr;
    const double val = std::strtod(num.c_str(), &end);
    return (end != num.c_str() && std::isfinite(val)) ? val : fallback;
}

double JsonDouble(const json& obj, const char* key, double fallback = 0.0)
{
    if (!obj.is_object() || !obj.contains(key)) return fallback;
    const auto& v = obj[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) return ParseFirstDouble(v.get<std::string>(), fallback);
    return fallback;
}

int JsonInt(const json& obj, const char* key, int fallback = 0)
{
    if (!obj.is_object() || !obj.contains(key)) return fallback;
    const auto& v = obj[key];
    if (v.is_number_integer()) return v.get<int>();
    if (v.is_number_float()) return static_cast<int>(std::llround(v.get<double>()));
    if (v.is_string()) return static_cast<int>(std::llround(ParseFirstDouble(v.get<std::string>(), fallback)));
    return fallback;
}

bool JsonBool(const json& obj, const char* key, bool fallback = false)
{
    if (!obj.is_object() || !obj.contains(key)) return fallback;
    const auto& v = obj[key];
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number_integer()) return v.get<int>() != 0;
    if (v.is_string())
    {
        const std::string low = ToLower(v.get<std::string>());
        return (low == "true" || low == "1" || low == "yes" || low == "y");
    }
    return fallback;
}

IpcPackageArchetype ParseArchetype(std::string_view raw, std::string_view pkg_name_hint)
{
    const std::string s = ToUpper(std::string(raw) + " " + std::string(pkg_name_hint));
    if (s.find("BGA") != std::string::npos || s.find("WLCSP") != std::string::npos ||
        s.find("CSP") != std::string::npos)
    {
        return IpcPackageArchetype::BGA;
    }
    if (s.find("QFN") != std::string::npos || s.find("DFN") != std::string::npos ||
        s.find("WSON") != std::string::npos || s.find("SON") != std::string::npos ||
        s.find("VSON") != std::string::npos || s.find("VQFN") != std::string::npos ||
        s.find("UFQFPN") != std::string::npos)
    {
        return IpcPackageArchetype::QFN_DFN;
    }
    if (s.find("LQFP") != std::string::npos || s.find("TQFP") != std::string::npos ||
        s.find("QFP") != std::string::npos || s.find("PQFP") != std::string::npos)
    {
        return IpcPackageArchetype::QFP_LQFP;
    }
    if (s.find("TSSOP") != std::string::npos || s.find("SSOP") != std::string::npos ||
        s.find("MSOP") != std::string::npos || s.find("VSSOP") != std::string::npos ||
        s.find("QSOP") != std::string::npos)
    {
        return IpcPackageArchetype::TSSOP;
    }
    if (s.find("SOIC") != std::string::npos || s.find("SOP") != std::string::npos ||
        s.find("ESOP") != std::string::npos || s.find("HSOP") != std::string::npos)
    {
        return IpcPackageArchetype::SOP_SOIC;
    }
    if (s.find("SOT") != std::string::npos || s.find("SOD") != std::string::npos ||
        s.find("TO-252") != std::string::npos || s.find("DPAK") != std::string::npos ||
        s.find("SC-70") != std::string::npos)
    {
        return IpcPackageArchetype::SOT_SOD;
    }
    if (s.find("MODULE") != std::string::npos || s.find("CASTELL") != std::string::npos ||
        s.find("WROOM") != std::string::npos || s.find("STAMP") != std::string::npos ||
        s.find("IRREGULAR") != std::string::npos)
    {
        return IpcPackageArchetype::IrregularPad;
    }
    if (s.find("CONN_THT") != std::string::npos || s.find("HEADER") != std::string::npos ||
        s.find("DIP") != std::string::npos || s.find("XH") != std::string::npos ||
        s.find("PH") != std::string::npos || s.find("THT") != std::string::npos)
    {
        return IpcPackageArchetype::ConnectorTht;
    }
    if (s.find("CONN_SMD") != std::string::npos || s.find("FPC") != std::string::npos ||
        s.find("USB") != std::string::npos || s.find("TYPE-C") != std::string::npos ||
        s.find("GH") != std::string::npos || s.find("SH") != std::string::npos)
    {
        return IpcPackageArchetype::ConnectorSmd;
    }
    if (s.find("CHIP") != std::string::npos || s.find("0201") != std::string::npos ||
        s.find("0402") != std::string::npos || s.find("0603") != std::string::npos ||
        s.find("0805") != std::string::npos || s.find("1206") != std::string::npos ||
        s.find("2512") != std::string::npos || s.find("INDUCTOR") != std::string::npos)
    {
        return IpcPackageArchetype::Chip2Pin;
    }
    return IpcPackageArchetype::SOP_SOIC;
}

std::string NormalizeKiCadPinType(std::string_view raw)
{
    const std::string s = ToLower(Trim(raw));
    if (s == "power_in" || s == "pwr_in" || s == "power" || s == "supply" || s == "gnd")
        return "power_in";
    if (s == "power_out" || s == "pwr_out") return "power_out";
    if (s == "input" || s == "in") return "input";
    if (s == "output" || s == "out") return "output";
    if (s == "bidirectional" || s == "bidir" || s == "io" || s == "i/o") return "bidirectional";
    if (s == "tri_state" || s == "tristate") return "tri_state";
    if (s == "open_collector" || s == "od" || s == "open_drain") return "open_collector";
    if (s == "open_emitter") return "open_emitter";
    if (s == "no_connect" || s == "nc" || s == "unconnected") return "no_connect";
    if (s == "passive") return "passive";
    return "bidirectional";
}

std::string NormalizePinSide(std::string_view raw)
{
    const std::string s = ToLower(Trim(raw));
    if (s == "left" || s == "l") return "left";
    if (s == "right" || s == "r") return "right";
    if (s == "top" || s == "t") return "top";
    if (s == "bottom" || s == "b") return "bottom";
    return "auto";
}

std::string DefaultRefPrefixForCategory(std::string_view cat)
{
    if (cat == "resistor") return "R";
    if (cat == "capacitor") return "C";
    if (cat == "inductor") return "L";
    if (cat == "discrete") return "Q";
    if (cat == "connector_mech") return "J";
    return "U";
}

std::string BuildFocusedDatasheetExcerpt(std::string_view raw, std::size_t max_chars)
{
    if (raw.size() <= max_chars) return std::string(raw);

    std::vector<std::string> lines;
    {
        std::size_t pos = 0;
        while (pos < raw.size())
        {
            const std::size_t nl = raw.find('\n', pos);
            const std::size_t end = (nl == std::string_view::npos) ? raw.size() : nl;
            std::string line = Trim(raw.substr(pos, end - pos));
            if (!line.empty()) lines.push_back(std::move(line));
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
        }
    }

    if (lines.empty()) return lixteen::util::TruncateUtf8Safe(raw, max_chars);

    // Score each line by engineering extraction value (Overview / Specs / Pinout / Package Dimensions)
    auto scoreLine = [](const std::string& line) -> int {
        const std::string low = ToLower(line);
        int sc = 0;
        static const char* const kHighKeywords[] = {
            "pin configuration", "pin assignment", "pin function", "pin description", "terminal function",
            "package information", "package outline", "mechanical data", "package dimension", "land pattern",
            "recommended footprint", "recommended pad", "soldering footprint", "exposed pad", "thermal pad",
            "qfn", "lqfp", "soic", "tssop", "msop", "sot-23", "dfn", "bga", "pitch",
            "引脚", "管脚", "封装", "外形尺寸", "推荐焊盘", "机械尺寸",
            "absolute maximum", "recommended operating", "electrical characteristics", "features",
            "vin", "vout", "iout", "efficiency", "switching frequency", "isat", "irms", "dcr"
        };
        for (const char* kw : kHighKeywords)
        {
            if (low.find(kw) != std::string::npos) sc += 3;
        }
        static const char* const kPinTokens[] = {
            "vdd", "vcc", "gnd", "vss", "sw", "fb", "en", "rst", "nrst", "boot", "swdio", "swclk",
            "sda", "scl", "tx", "rx", "mosi", "miso", "sck", "pa0", "pb0", "gpio", "nc"
        };
        for (const char* kw : kPinTokens)
        {
            if (low.find(kw) != std::string::npos) sc += 1;
        }
        if (low.find("mm") != std::string::npos || low.find("millimeter") != std::string::npos) sc += 2;
        return sc;
    };

    std::vector<bool> keep(lines.size(), false);
    // Always keep document head (~first 45 lines for part title, features, overview)
    const std::size_t headLines = std::min<std::size_t>(lines.size(), 45);
    for (std::size_t i = 0; i < headLines; ++i) keep[i] = true;

    // Expand windows around high-scoring pinout and mechanical package sections
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const int sc = scoreLine(lines[i]);
        if (sc >= 3)
        {
            const std::size_t a = (i > 3) ? (i - 3) : 0;
            const std::size_t b = std::min(lines.size(), i + 18);
            for (std::size_t k = a; k < b; ++k) keep[k] = true;
        }
    }

    // Also keep the tail (~40 lines) since JEDEC mechanical drawings are usually at the end of datasheets!
    const std::size_t tailStart = (lines.size() > 40) ? (lines.size() - 40) : 0;
    for (std::size_t i = tailStart; i < lines.size(); ++i) keep[i] = true;

    std::string out;
    out.reserve(max_chars + 256);
    bool skippedGap = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        if (!keep[i])
        {
            skippedGap = true;
            continue;
        }
        if (skippedGap && !out.empty())
        {
            out += "\n...[已省略非关键章节]...\n";
            skippedGap = false;
        }
        if (out.size() + lines[i].size() + 2 > max_chars) break;
        out += lines[i];
        out.push_back('\n');
    }

    if (out.size() < 200)
    {
        return lixteen::util::TruncateUtf8Safe(raw, max_chars);
    }
    return out;
}

using lixteen::util::PathToUtf8;

bool WriteTextFileUtf8(const std::filesystem::path& path, std::string_view content, std::string* out_err)
{
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (out_err) *out_err = "无法写入文件: " + PathToUtf8(path);
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!ofs.good())
    {
        if (out_err) *out_err = "写入文件失败: " + PathToUtf8(path);
        return false;
    }
    return true;
}

std::string ExtractTextFromLlmHttpResponse(ai::AiProviderKind provider, std::string_view body, std::string* out_err)
{
    (void)provider;
    const json root = json::parse(body.begin(), body.end(), nullptr, false);
    if (root.is_discarded())
    {
        if (out_err) *out_err = "AI 接口返回了非 JSON 响应";
        return {};
    }
    if (!root.is_object())
    {
        if (out_err) *out_err = "AI 接口返回了非对象 JSON 响应";
        return {};
    }
    if (const auto errIt = root.find("error"); errIt != root.end() && !errIt->is_null())
    {
        if (errIt->is_object())
        {
            const auto msgIt = errIt->find("message");
            if (msgIt != errIt->end() && msgIt->is_string())
            {
                if (out_err) *out_err = msgIt->get<std::string>();
            }
            else if (out_err)
            {
                *out_err = "AI 接口返回错误";
            }
        }
        else if (errIt->is_string())
        {
            if (out_err) *out_err = errIt->get<std::string>();
        }
        else
        {
            if (out_err) *out_err = "AI 接口返回错误";
        }
        return {};
    }

    // OpenAI / DeepSeek / OpenAI-compatible / Gemini-OpenAI-compat
    if (const auto chIt = root.find("choices"); chIt != root.end() && chIt->is_array() && !chIt->empty())
    {
        const auto& c0 = (*chIt)[0];
        if (c0.is_object())
        {
            const auto msgIt = c0.find("message");
            if (msgIt != c0.end() && msgIt->is_object())
            {
                const auto contentIt = msgIt->find("content");
                if (contentIt != msgIt->end() && contentIt->is_string()) return contentIt->get<std::string>();
            }
            const auto textIt = c0.find("text");
            if (textIt != c0.end() && textIt->is_string()) return textIt->get<std::string>();
        }
    }

    // Anthropic Claude (never index missing "content" on const json — UB/throw when error payload lacks it)
    if (const auto contentIt = root.find("content"); contentIt != root.end() && contentIt->is_array())
    {
        std::string merged;
        for (const auto& blk : *contentIt)
        {
            if (!blk.is_object()) continue;
            const auto typeIt = blk.find("type");
            const auto txtIt  = blk.find("text");
            if (typeIt != blk.end() && typeIt->is_string() && typeIt->get<std::string>() == "text" &&
                txtIt != blk.end() && txtIt->is_string())
            {
                if (!merged.empty()) merged.push_back('\n');
                merged += txtIt->get<std::string>();
            }
        }
        if (!merged.empty()) return merged;
    }

    // Google Gemini native generateContent format
    if (const auto candsIt = root.find("candidates"); candsIt != root.end() && candsIt->is_array() && !candsIt->empty())
    {
        const auto& cand = (*candsIt)[0];
        if (cand.is_object())
        {
            const auto contIt = cand.find("content");
            if (contIt != cand.end() && contIt->is_object())
            {
                const auto partsIt = contIt->find("parts");
                if (partsIt != contIt->end() && partsIt->is_array())
                {
                    std::string merged;
                    for (const auto& part : *partsIt)
                    {
                        if (!part.is_object()) continue;
                        const auto txtIt = part.find("text");
                        if (txtIt != part.end() && txtIt->is_string())
                        {
                            merged += txtIt->get<std::string>();
                        }
                    }
                    if (!merged.empty()) return merged;
                }
            }
        }
    }

    if (out_err) *out_err = "未能从 AI 响应中解析模型输出文本";
    return {};
}

}  // namespace

DatasheetSourceLoadResult LoadDatasheetSourceForAi(
    std::string_view           local_path_or_url,
    int                        max_chars,
    int                        page_offset,
    const ai::AiHttpTransport& transport,
    const std::atomic<bool>*   cancel_flag)
{
    DatasheetSourceLoadResult out;
    out.source_path_or_url = Trim(local_path_or_url);
    if (out.source_path_or_url.empty())
    {
        out.error = "请提供本地规格书 PDF/文本路径或在线规格书链接";
        return out;
    }

    const int rawBudget = std::clamp(max_chars * 3, 24000, 96000);
    const ai::AiReferenceReadResult ref =
        ai::ReadAiReferenceMaterial(out.source_path_or_url, rawBudget, page_offset, transport, cancel_flag);
    if (!ref.ok)
    {
        out.error = !ref.error_message.empty() ? ref.error_message : "读取规格书失败";
        return out;
    }

    out.ok              = true;
    out.source_type     = ref.source_type;
    out.raw_text        = ref.content;
    out.truncated       = ref.truncated;
    out.focused_excerpt = BuildFocusedDatasheetExcerpt(
        ref.content, static_cast<std::size_t>(std::clamp(max_chars, 4000, 48000)));
    if (out.focused_excerpt.size() < 80)
    {
        out.extraction_note = "提取文本较短（可能为纯扫描图片 PDF），建议改用可选中文本的官方规格书 PDF 或补充器件参数提示。";
    }
    return out;
}

std::string BuildDatasheetExtractionSystemPrompt()
{
    return
        "You are an expert senior EDA library engineer for Lixteen EDA.\n"
        "Your job is to read a component datasheet excerpt and output ONE strict JSON object (no markdown commentary outside JSON) containing:\n"
        "1. Standardized component classification & key category parameters.\n"
        "2. Functional-topology schematic pinout (NEVER naive 1/2/3/4 physical order and NEVER 4-sided pins on ICs > 8 pins! Use clean 2-sided LEFT + RIGHT horizontal pins ONLY: for Power/System unit put Power rails at top-left, GND at bottom-left, Clock/Reset/Debug/Outputs on right; for large ICs >= 40 pins split into balanced logical units 1,2,3,4 with unit_names and keep each GPIO port PA/PB/PC intact on Left/Right).\n"
        "3. Exact mechanical package dimensions in millimeters (mm) for deterministic IPC-7351 footprint & 3D STEP/VRML synthesis.\n\n"
        "Allowed category values (pick exactly ONE):\n"
        "  \"resistor\", \"capacitor\", \"inductor\", \"discrete\", \"power_ic\", \"mcu_mpu\", \"analog_logic\", \"connector_mech\"\n\n"
        "Allowed package_mechanical.archetype values (pick exactly ONE):\n"
        "  \"SOIC\", \"TSSOP\", \"QFN\", \"DFN\", \"LQFP\", \"BGA\", \"CHIP\", \"SOT\", \"SOD\", \"CONN_THT\", \"CONN_SMD\", \"MODULE\"\n\n"
        "Allowed pins[].type values:\n"
        "  \"power_in\", \"power_out\", \"input\", \"output\", \"bidirectional\", \"open_collector\", \"passive\", \"no_connect\"\n\n"
        "Required JSON schema:\n"
        "{\n"
        "  \"mpn\": \"string\",\n"
        "  \"manufacturer\": \"string\",\n"
        "  \"value\": \"string\",\n"
        "  \"category\": \"power_ic\",\n"
        "  \"reference_prefix\": \"U\",\n"
        "  \"description\": \"concise Chinese+English engineering summary\",\n"
        "  \"specs_summary\": \"compact one-line specs (e.g. 4.5-28V In, 3A Buck, 500kHz, 95% Eff)\",\n"
        "  \"lcsc_part\": \"optional Cxxxxx or empty\",\n"
        "  \"params\": {\n"
        "    \"topology\": \"Buck\",\n"
        "    \"vin_min_v\": 4.5,\n"
        "    \"vin_max_v\": 28.0,\n"
        "    \"vout_range\": \"0.8-24V\",\n"
        "    \"iout_max_a\": 3.0,\n"
        "    \"efficiency_pct\": 95.0,\n"
        "    \"fsw_khz\": 500,\n"
        "    \"ripple_mv\": 25\n"
        "  },\n"
        "  \"unit_names\": [\"Power & Control\", \"Interfaces / GPIO\"],\n"
        "  \"pins\": [\n"
        "    {\"number\": \"1\", \"name\": \"VIN\", \"type\": \"power_in\", \"side\": \"top\", \"group\": \"Power\", \"unit\": 1, \"description\": \"Input supply\"}\n"
        "  ],\n"
        "  \"package_mechanical\": {\n"
        "    \"package_name\": \"QFN-16_3x3_P0.5_EP1.7x1.7\",\n"
        "    \"archetype\": \"QFN\",\n"
        "    \"pin_count\": 16,\n"
        "    \"pitch_mm\": 0.5,\n"
        "    \"body_w_mm\": 3.0,\n"
        "    \"body_h_mm\": 3.0,\n"
        "    \"body_z_mm\": 0.85,\n"
        "    \"lead_span_nom_mm\": 3.0,\n"
        "    \"lead_len_nom_mm\": 0.4,\n"
        "    \"lead_wid_nom_mm\": 0.25,\n"
        "    \"has_exposed_pad\": true,\n"
        "    \"ep_w_mm\": 1.7,\n"
        "    \"ep_h_mm\": 1.7,\n"
        "    \"bga_rows\": 0,\n"
        "    \"bga_cols\": 0,\n"
        "    \"conn_rows\": 1\n"
        "  },\n"
        "  \"notes\": [\"any uncertainty or datasheet variant note\"]\n"
        "}\n"
        "Return ONLY valid JSON. Never fabricate pins not supported by the datasheet; if a mechanical dimension is omitted, provide standard JEDEC nominal value and note it in notes[].";
}

std::string BuildDatasheetExtractionUserPrompt(
    std::string_view datasheet_excerpt,
    std::string_view user_hint)
{
    std::ostringstream oss;
    oss << "请分析以下器件规格书内容，提取结构化器件参数、按电路拓扑排布的原理图引脚（大芯片请分区），以及用于生成 IPC-7351 封装与 3D 模型的机械尺寸 JSON。\n";
    if (!Trim(user_hint).empty())
    {
        oss << "工程师补充说明（优先采用）: " << Trim(user_hint) << "\n";
    }
    oss << "\n=== DATASHEET EXCERPT START ===\n"
        << datasheet_excerpt
        << "\n=== DATASHEET EXCERPT END ===\n";
    return oss.str();
}

DatasheetAiExtractedSpec ParseDatasheetAiJson(std::string_view raw_ai_text)
{
    DatasheetAiExtractedSpec out;
    const std::string jsonStr = ai::ExtractJsonObjectFromModelText(raw_ai_text);
    if (jsonStr.empty())
    {
        out.error = "未能从 AI 输出中提取到合法的 JSON 结构";
        return out;
    }

    const json root = json::parse(jsonStr, nullptr, false);
    if (root.is_discarded() || !root.is_object())
    {
        out.error = "AI 返回的规格书 JSON 格式无效";
        return out;
    }

    out.raw_ai_json      = root.dump(2);
    out.mpn              = JsonString(root, "mpn");
    if (out.mpn.empty()) out.mpn = JsonString(root, "part_number");
    out.manufacturer     = JsonString(root, "manufacturer");
    out.value            = JsonString(root, "value");
    if (out.value.empty()) out.value = out.mpn;
    out.description      = JsonString(root, "description");
    out.specs_summary    = JsonString(root, "specs_summary");
    if (out.specs_summary.empty()) out.specs_summary = JsonString(root, "specs");
    out.datasheet_url    = JsonString(root, "datasheet_url");
    out.lcsc_part        = JsonString(root, "lcsc_part");
    out.reference_prefix = JsonString(root, "reference_prefix");

    const std::string rawCat = JsonString(root, "category");
    out.category = NormalizePartCategory(rawCat, out.reference_prefix + " " + out.mpn, out.value + " " + out.description);
    if (out.reference_prefix.empty()) out.reference_prefix = DefaultRefPrefixForCategory(out.category);

    if (root.contains("params") && root["params"].is_object())
    {
        out.params_json = root["params"].dump();
    }
    else
    {
        out.params_json = "{}";
    }

    if (root.contains("unit_names") && root["unit_names"].is_array())
    {
        for (const auto& un : root["unit_names"])
        {
            if (un.is_string() && !Trim(un.get<std::string>()).empty())
            {
                out.unit_names.push_back(Trim(un.get<std::string>()));
            }
        }
    }

    if (root.contains("notes") && root["notes"].is_array())
    {
        for (const auto& nt : root["notes"])
        {
            if (nt.is_string() && !Trim(nt.get<std::string>()).empty())
            {
                out.ai_notes.push_back(Trim(nt.get<std::string>()));
            }
        }
    }

    // Parse pins
    if (root.contains("pins") && root["pins"].is_array())
    {
        for (const auto& p : root["pins"])
        {
            if (!p.is_object()) continue;
            TabularPinRow row;
            row.number = JsonString(p, "number");
            if (row.number.empty()) row.number = JsonString(p, "pin");
            row.name = JsonString(p, "name");
            if (row.name.empty()) row.name = "PIN_" + row.number;
            if (row.number.empty()) continue;

            row.electrical_type = NormalizeKiCadPinType(JsonString(p, "type", "bidirectional"));
            row.side            = NormalizePinSide(JsonString(p, "side", "auto"));
            row.group           = JsonString(p, "group");
            row.description     = JsonString(p, "description");
            row.unit            = std::max(1, JsonInt(p, "unit", 1));
            out.pins.push_back(std::move(row));
        }
    }

    // Parse mechanical package dimensions for deterministic IPC-7351 + 3D synthesis
    const json* pkgObj = nullptr;
    if (root.contains("package_mechanical") && root["package_mechanical"].is_object())
        pkgObj = &root["package_mechanical"];
    else if (root.contains("package") && root["package"].is_object())
        pkgObj = &root["package"];

    if (pkgObj)
    {
        out.raw_package_name = JsonString(*pkgObj, "package_name");
        if (out.raw_package_name.empty()) out.raw_package_name = JsonString(*pkgObj, "name");
        const std::string archStr = JsonString(*pkgObj, "archetype");
        const IpcPackageArchetype arch = ParseArchetype(archStr, out.raw_package_name);
        out.ipc_params = MakeDefaultIpcFootprintParams(arch);
        out.ipc_params.custom_name = out.raw_package_name;
        out.ipc_params.description = out.description;

        const int pinCount = JsonInt(*pkgObj, "pin_count", 0);
        if (pinCount > 0) out.ipc_params.pin_count = pinCount;
        else if (!out.pins.empty()) out.ipc_params.pin_count = static_cast<int>(out.pins.size());

        const double pitch = JsonDouble(*pkgObj, "pitch_mm", 0.0);
        if (pitch > 0.05) out.ipc_params.pitch_mm = pitch;
        const double rowPitch = JsonDouble(*pkgObj, "row_pitch_mm", 0.0);
        if (rowPitch > 0.05) out.ipc_params.row_pitch_mm = rowPitch;

        const double bw = JsonDouble(*pkgObj, "body_w_mm", 0.0);
        const double bh = JsonDouble(*pkgObj, "body_h_mm", 0.0);
        const double bz = JsonDouble(*pkgObj, "body_z_mm", 0.0);
        if (bw > 0.1) out.ipc_params.body_w_mm = bw;
        if (bh > 0.1) out.ipc_params.body_h_mm = bh;
        if (bz > 0.05) out.ipc_params.body_z_mm = bz;

        const double lspan = JsonDouble(*pkgObj, "lead_span_nom_mm", 0.0);
        const double llen  = JsonDouble(*pkgObj, "lead_len_nom_mm", 0.0);
        const double lwid  = JsonDouble(*pkgObj, "lead_wid_nom_mm", 0.0);
        if (lspan > 0.1) out.ipc_params.lead_span_nom_mm = lspan;
        else if (bw > 0.1)
        {
            // Sensible span fallback if datasheet only stated body width
            if (arch == IpcPackageArchetype::QFN_DFN || arch == IpcPackageArchetype::BGA ||
                arch == IpcPackageArchetype::Chip2Pin)
                out.ipc_params.lead_span_nom_mm = bw;
            else
                out.ipc_params.lead_span_nom_mm = bw + 2.0;
        }
        if (llen > 0.05) out.ipc_params.lead_len_nom_mm = llen;
        if (lwid > 0.05) out.ipc_params.lead_wid_nom_mm = lwid;

        const bool hasEp = JsonBool(*pkgObj, "has_exposed_pad", false);
        const double epw = JsonDouble(*pkgObj, "ep_w_mm", 0.0);
        const double eph = JsonDouble(*pkgObj, "ep_h_mm", 0.0);
        if (hasEp || (epw > 0.2 && eph > 0.2))
        {
            out.ipc_params.has_exposed_pad = true;
            if (epw > 0.2) out.ipc_params.ep_w_mm = epw;
            if (eph > 0.2) out.ipc_params.ep_h_mm = eph;
        }

        const int bgaRows = JsonInt(*pkgObj, "bga_rows", 0);
        const int bgaCols = JsonInt(*pkgObj, "bga_cols", 0);
        if (bgaRows > 0 && bgaCols > 0)
        {
            out.ipc_params.bga_rows = bgaRows;
            out.ipc_params.bga_cols = bgaCols;
        }
        const int connRows = JsonInt(*pkgObj, "conn_rows", 0);
        if (connRows == 1 || connRows == 2) out.ipc_params.conn_rows = connRows;
    }
    else
    {
        out.raw_package_name = JsonString(root, "package");
        const IpcPackageArchetype arch = ParseArchetype(out.raw_package_name, out.description);
        out.ipc_params = MakeDefaultIpcFootprintParams(arch);
        if (!out.pins.empty()) out.ipc_params.pin_count = static_cast<int>(out.pins.size());
    }

    if (out.mpn.empty() && out.value.empty() && out.pins.empty())
    {
        out.error = "AI 提取结果缺少器件型号与引脚信息";
        return out;
    }
    if (out.mpn.empty()) out.mpn = out.value;
    if (out.value.empty()) out.value = out.mpn;

    out.ok = true;
    return out;
}

DatasheetAiExtractedSpec RunAiDatasheetExtraction(
    const ai::AiEndpointConfig&           cfg,
    std::string_view                      datasheet_excerpt,
    std::string_view                      user_hint,
    std::string_view                      api_key_override,
    const ai::AiHttpTransport&            transport,
    const std::atomic<bool>*              cancel_flag,
    std::function<void(std::string_view)> progress_cb)
{
    DatasheetAiExtractedSpec out;
    if (Trim(datasheet_excerpt).empty())
    {
        out.error = "规格书文本内容为空，请先导入 PDF/文本或粘贴规格书摘录";
        return out;
    }

    const std::string sysPrompt  = BuildDatasheetExtractionSystemPrompt();
    const std::string userPrompt = BuildDatasheetExtractionUserPrompt(datasheet_excerpt, user_hint);
    const std::string combined   = sysPrompt + "\n\n" + userPrompt;

    std::string assistantText;

    if (cfg.provider == ai::AiProviderKind::AntigravityDesktop)
    {
        if (progress_cb) progress_cb("正在调用 Antigravity AI 解析规格书引脚与机械尺寸...");
        const ai::ResolvedAiTaskRoute route = ai::ResolveTaskRoutingForPrompt(cfg, userPrompt, false);
        ai::AntigravityCliRunRequest req;
        req.cli_path_override = cfg.antigravity_cli_exe;
        req.prompt            = combined;
        req.model_tier        = route.effective_model;
        req.reasoning_effort  = route.effective_effort;
        req.timeout_seconds   = std::max(cfg.timeout_seconds, 120);

        const ai::AntigravityCliRunResult r = ai::RunAntigravityCliPrompt(req, cancel_flag);
        if (!r.ok)
        {
            out.error = !r.error_message.empty() ? r.error_message : "Antigravity AI 调用失败";
            return out;
        }
        assistantText = r.assistant_reply;
    }
    else if (cfg.provider == ai::AiProviderKind::CodexCli)
    {
        if (progress_cb) progress_cb("正在调用 Codex CLI 解析规格书引脚与机械尺寸...");
        const ai::ResolvedAiTaskRoute route = ai::ResolveTaskRoutingForPrompt(cfg, userPrompt, false);
        ai::AntigravityCliRunRequest req;
        req.cli_path_override = cfg.codex_cli_exe;
        req.prompt            = combined;
        req.model_tier        = route.effective_model;
        req.reasoning_effort  = route.effective_effort;
        req.timeout_seconds   = std::max(cfg.timeout_seconds, 120);

        const ai::AntigravityCliRunResult r = ai::RunCodexCliPrompt(req, cancel_flag);
        if (!r.ok)
        {
            out.error = !r.error_message.empty() ? r.error_message : "Codex CLI 调用失败";
            return out;
        }
        assistantText = r.assistant_reply;
    }
    else
    {
        if (progress_cb) progress_cb("正在调用 AI 模型解析规格书参数、引脚拓扑与封装尺寸...");
        std::string apiKey = Trim(api_key_override);
        if (apiKey.empty())
        {
            const auto st = ai::GetProviderApiKeyStatus(cfg.provider);
            if (st == ai::ModelApiKeyStatus::Disabled)
            {
                out.error = "当前 AI 服务商 (" + std::string(ai::ProviderName(cfg.provider)) +
                            ") 的 API Key 处于禁用状态，请在「AI 设置 → 密钥库」中启用后再试";
                return out;
            }
            ai::LoadApiKeyForProvider(cfg.provider, apiKey, true);
        }
        if (apiKey.empty())
        {
            out.error = "未找到当前 AI 服务商 (" + std::string(ai::ProviderName(cfg.provider)) +
                        ") 的 API Key，请先在「AI 设置」中配置并启用密钥（或切换至 Antigravity / Codex 订阅模式）";
            return out;
        }
        if (std::any_of(apiKey.begin(), apiKey.end(), [](unsigned char c) {
                return c == '\r' || c == '\n' || c == '\0';
            }))
        {
            out.error = "API Key 包含非法换行或控制字符，请在「AI 设置」中重新保存";
            return out;
        }

        const ai::ResolvedAiTaskRoute route = ai::ResolveTaskRoutingForPrompt(cfg, userPrompt, false);
        const std::string effectiveModel = !route.effective_model.empty() ? route.effective_model : cfg.model;

        ai::AiHttpRequest req;
        req.method          = "POST";
        req.url             = ai::ResolveEndpointUrl(cfg);
        req.timeout_seconds = std::max(cfg.timeout_seconds, 90);
        req.headers.emplace_back("Content-Type", "application/json");

        if (cfg.provider == ai::AiProviderKind::AnthropicClaude)
        {
            req.headers.emplace_back("x-api-key", apiKey);
            req.headers.emplace_back("anthropic-version", "2023-06-01");
            json body;
            body["model"]      = effectiveModel.empty() ? "claude-sonnet-4-20250514" : effectiveModel;
            body["max_tokens"] = 4096;
            body["system"]     = sysPrompt;
            body["messages"]   = json::array({json{{"role", "user"}, {"content", userPrompt}}});
            req.body           = body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        }
        else
        {
            req.headers.emplace_back("Authorization", "Bearer " + apiKey);
            json body;
            body["model"]       = effectiveModel;
            body["temperature"] = 0.1;
            body["messages"]    = json::array({
                json{{"role", "system"}, {"content", sysPrompt}},
                json{{"role", "user"}, {"content", userPrompt}},
            });
            req.body = body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        }

        const ai::AiHttpTransport activeTransport =
            transport ? transport : ai::AiHttpTransport(ai::DefaultWinHttpTransport);
        const ai::AiHttpResponse resp = activeTransport(req, cancel_flag);
        if (resp.cancelled)
        {
            out.error = "AI 规格书识别已取消";
            return out;
        }
        if (!resp.transport_ok || resp.status_code < 200 || resp.status_code >= 300)
        {
            out.error = !resp.error_message.empty()
                            ? resp.error_message
                            : ("AI 接口请求失败 (HTTP " + std::to_string(resp.status_code) + ")");
            return out;
        }

        std::string parseErr;
        assistantText = ExtractTextFromLlmHttpResponse(cfg.provider, resp.body, &parseErr);
        if (assistantText.empty())
        {
            out.error = parseErr;
            return out;
        }
    }

    if (progress_cb) progress_cb("正在校验 AI 提取的规格书 JSON...");
    return ParseDatasheetAiJson(assistantText);
}

DatasheetAiBuildResult BuildLibraryAssetsFromAiDatasheet(
    const DatasheetAiExtractedSpec& extracted,
    const PartsDatabase*            existing_db,
    const DatasheetAiBuildOptions&  opts)
{
    DatasheetAiBuildResult out;
    out.extracted = extracted;
    if (!extracted.ok)
    {
        out.error = !extracted.error.empty() ? extracted.error : "规格书解析数据无效";
        return out;
    }

    // 1. Deterministic IPC-7351 Footprint calculation (Primary Density)
    IpcFootprintParams primaryParams = extracted.ipc_params;
    primaryParams.density = opts.primary_density;
    if (primaryParams.pin_count <= 0 && !extracted.pins.empty())
    {
        primaryParams.pin_count = static_cast<int>(extracted.pins.size());
    }
    if (primaryParams.has_exposed_pad && primaryParams.pin_count > 4)
    {
        // If AI included thermal pad inside pin_count (e.g. 33 for QFN-32+EP), align perimeter count cleanly
        if ((primaryParams.archetype == IpcPackageArchetype::QFN_DFN ||
             primaryParams.archetype == IpcPackageArchetype::SOP_SOIC ||
             primaryParams.archetype == IpcPackageArchetype::TSSOP) &&
            (primaryParams.pin_count % 2 == 1))
        {
            primaryParams.pin_count -= 1;
        }
    }

    out.fp_result = ComputeIpc7351Footprint(primaryParams);
    if (!out.fp_result.ok)
    {
        out.error = "IPC-7351 封装计算失败: " + out.fp_result.error;
        return out;
    }
    for (const auto& w : out.fp_result.warnings) out.warnings.push_back("[IPC] " + w);

    // 2. Canonical Lixteen naming & 3D URI
    const std::string nameSeed = !extracted.raw_package_name.empty()
                                     ? extracted.raw_package_name
                                     : out.fp_result.resolved_name;
    const StandardizedFootprintName stdFp = NormalizeFootprintNameToLixteenStandard(
        nameSeed,
        extracted.category,
        out.fp_result.signal_pad_count,
        primaryParams.pitch_mm,
        out.fp_result.body_w_mm,
        out.fp_result.body_h_mm,
        primaryParams.has_exposed_pad ? primaryParams.ep_w_mm : 0.0,
        primaryParams.has_exposed_pad ? primaryParams.ep_h_mm : 0.0,
        out.fp_result.mount_type);

    out.footprint_lib_nick       = !opts.custom_fp_lib_nick.empty() ? opts.custom_fp_lib_nick : stdFp.lib_nick;
    out.canonical_footprint_name = stdFp.base_fp_name;
    if (opts.primary_density == IpcDensityLevel::Least)
    {
        out.canonical_footprint_name = ApplyFootprintDensitySuffix(stdFp.base_fp_name, "HD");
    }
    else if (opts.primary_density == IpcDensityLevel::Most)
    {
        out.canonical_footprint_name = ApplyFootprintDensitySuffix(stdFp.base_fp_name, "HS");
    }

    const std::string modelDirName = Model3dShapesDirForFpLib(out.footprint_lib_nick);
    const std::string model3dUri =
        "${KICAD10_3DMODEL_DIR}/" + modelDirName + "/" + stdFp.base_fp_name + ".step";

    // 3. Compute geometry fingerprint & check existing library for reusable standard footprint
    FootprintGeometryHint gHint;
    gHint.mount_type = out.fp_result.mount_type;
    gHint.pin_count  = out.fp_result.signal_pad_count;
    gHint.pitch_mm   = primaryParams.pitch_mm;
    gHint.body_w_mm  = out.fp_result.body_w_mm;
    gHint.body_h_mm  = out.fp_result.body_h_mm;
    gHint.has_ep     = primaryParams.has_exposed_pad;
    gHint.ep_w_mm    = primaryParams.ep_w_mm;
    gHint.ep_h_mm    = primaryParams.ep_h_mm;
    out.geometry_fingerprint = ComputeFootprintGeometryFingerprint(gHint);

    if (existing_db)
    {
        if (const auto byId = existing_db->FindFootprintCopy(out.canonical_footprint_name))
        {
            out.matched_existing_footprint = true;
            out.existing_footprint_id      = byId->footprint_id;
            out.existing_footprint_fpid    = byId->kicad_fpid;
        }
        else if (const auto byFp = existing_db->FindFootprintByGeometryFingerprintCopy(out.geometry_fingerprint))
        {
            out.matched_existing_footprint = true;
            out.existing_footprint_id      = byFp->footprint_id;
            out.existing_footprint_fpid    = byFp->kicad_fpid;
        }
        if (const auto byPart = existing_db->FindPartByLcscOrMpnCopy(extracted.lcsc_part, extracted.mpn))
        {
            out.matched_existing_part = true;
            out.existing_part_id      = byPart->part_id;
        }
    }

    // 4. Format primary .kicad_mod + DFM audit & fine 0.10mm silkscreen guard
    IpcFootprintResult namedPrimary = out.fp_result;
    namedPrimary.resolved_name      = out.canonical_footprint_name;
    const std::string rawMod = FormatIpc7351KiCadMod(primaryParams, namedPrimary, model3dUri);

    FootprintDfmSanitizeOptions dfmOpts;
    dfmOpts.target_silk_width_mm = 0.10;
    dfmOpts.courtyard_excess_mm  = (opts.primary_density == IpcDensityLevel::Least) ? 0.10 : 0.25;
    out.dfm_audit = SanitizeKicadModAndAuditDfm(rawMod, out.canonical_footprint_name, model3dUri, dfmOpts);
    out.kicad_mod_content = out.dfm_audit.ok ? out.dfm_audit.sanitized_mod_text : rawMod;

    // 5. Optional High-Density (_HD / IPC-L) companion footprint for compact dense boards
    if (opts.generate_hd_companion && out.fp_result.mount_type == "SMD" &&
        opts.primary_density != IpcDensityLevel::Least)
    {
        IpcFootprintParams hdParams = primaryParams;
        hdParams.density            = IpcDensityLevel::Least;
        out.fp_hd_result            = ComputeIpc7351Footprint(hdParams);
        if (out.fp_hd_result.ok)
        {
            out.canonical_hd_footprint_name = ApplyFootprintDensitySuffix(stdFp.base_fp_name, "HD");
            IpcFootprintResult namedHd      = out.fp_hd_result;
            namedHd.resolved_name           = out.canonical_hd_footprint_name;
            const std::string rawHdMod      = FormatIpc7351KiCadMod(hdParams, namedHd, model3dUri);

            FootprintDfmSanitizeOptions hdDfm = dfmOpts;
            hdDfm.courtyard_excess_mm         = 0.10;
            const auto hdAud = SanitizeKicadModAndAuditDfm(
                rawHdMod, out.canonical_hd_footprint_name, model3dUri, hdDfm);
            out.kicad_mod_hd_content = hdAud.ok ? hdAud.sanitized_mod_text : rawHdMod;
        }
    }

    // 6. Deterministic 3D CAD Model synthesis (STEP AP214 + VRML 2.0) directly from mechanical dims
    out.step_3d_content = SynthesizeIpc7351StepAp214(primaryParams, namedPrimary);
    out.wrl_3d_content  = SynthesizeIpc7351Vrml2(primaryParams, namedPrimary);

    // 7. Deterministic Functional-Topology & Multi-Unit Symbol synthesis
    out.symbol_lib_nick = !opts.custom_symbol_lib_nick.empty()
                              ? opts.custom_symbol_lib_nick
                              : StandardSymLibNickForCategory(extracted.category);
    out.canonical_symbol_name = NormalizeSymbolNameToLixteenStandard(
        extracted.mpn, extracted.category, extracted.mpn, out.canonical_footprint_name);

    const std::string activeFpId = (opts.reuse_existing_footprint_if_match && out.matched_existing_footprint &&
                                    !out.existing_footprint_fpid.empty())
                                       ? out.existing_footprint_fpid
                                       : (out.footprint_lib_nick + ":" + out.canonical_footprint_name);

    out.symbol_table_spec.symbol_name          = out.canonical_symbol_name;
    out.symbol_table_spec.reference_prefix     = extracted.reference_prefix;
    out.symbol_table_spec.default_value        = extracted.value;
    out.symbol_table_spec.footprint_fpid       = activeFpId;
    out.symbol_table_spec.mpn                  = extracted.mpn;
    out.symbol_table_spec.lcsc_part            = extracted.lcsc_part;
    out.symbol_table_spec.manufacturer         = extracted.manufacturer;
    out.symbol_table_spec.datasheet_url        = extracted.datasheet_url;
    out.symbol_table_spec.description          = extracted.description;
    out.symbol_table_spec.specs                = extracted.specs_summary;
    out.symbol_table_spec.category             = extracted.category;
    out.symbol_table_spec.arrangement          = opts.pin_arrangement;
    out.symbol_table_spec.auto_partition_units = opts.auto_partition_units;
    out.symbol_table_spec.unit_names           = extracted.unit_names;
    out.symbol_table_spec.pins                 = extracted.pins;

    // Synthesize fallback pins if datasheet only specified passive/2-pin specs without a pin table
    if (out.symbol_table_spec.pins.empty())
    {
        const int fallbackN = std::clamp(out.fp_result.signal_pad_count, 2, 16);
        for (int i = 1; i <= fallbackN; ++i)
        {
            TabularPinRow p;
            p.number          = std::to_string(i);
            p.name            = "P" + std::to_string(i);
            p.electrical_type = "passive";
            p.side            = (i <= (fallbackN + 1) / 2) ? "left" : "right";
            out.symbol_table_spec.pins.push_back(std::move(p));
        }
        out.warnings.push_back("规格书中未提取到明确引脚表，已按封装焊盘数生成默认占位引脚，请入库前人工核对");
    }

    out.symbol_spec     = BuildSynthSymbolSpecFromTable(out.symbol_table_spec, &out.symbol_preview);
    out.kicad_sym_entry = agent::SynthesizeKiCadSymbolEntry(out.symbol_spec);

    // 8. Cross-check Symbol pins vs Footprint pads
    std::set<std::string> symPinNums;
    for (const auto& p : out.symbol_table_spec.pins)
    {
        if (!p.number.empty()) symPinNums.insert(ToUpper(p.number));
    }
    const int expectedPads = out.fp_result.signal_pad_count + (primaryParams.has_exposed_pad ? 1 : 0);
    if (static_cast<int>(symPinNums.size()) != out.fp_result.signal_pad_count &&
        static_cast<int>(symPinNums.size()) != expectedPads)
    {
        out.warnings.push_back(
            "引脚数核对提醒：原理图提取到 " + std::to_string(symPinNums.size()) +
            " 个唯一引脚，封装生成了 " + std::to_string(out.fp_result.signal_pad_count) +
            " 个信号焊盘" + (primaryParams.has_exposed_pad ? " (+1 散热焊盘)" : "") +
            "，请在保存前核对规格书引脚编号！");
    }

    // 9. Build unified SQLite PartRecord with structured category params
    PartRecord pr;
    pr.part_id       = "AI_" + SanitizeFilenameStem(extracted.mpn);
    pr.category      = extracted.category;
    pr.title         = extracted.value + (extracted.description.empty() ? "" : (" · " + extracted.description));
    pr.mpn           = extracted.mpn;
    pr.manufacturer  = extracted.manufacturer;
    pr.value         = extracted.value;
    pr.specs         = !extracted.specs_summary.empty() ? extracted.specs_summary : extracted.description;
    pr.footprint_id  = (opts.reuse_existing_footprint_if_match && out.matched_existing_footprint &&
                        !out.existing_footprint_id.empty())
                           ? out.existing_footprint_id
                           : out.canonical_footprint_name;
    pr.package_code  = NormalizeBomBasePackage(pr.footprint_id, true);
    pr.symbol_lib_id = out.symbol_lib_nick + ":" + out.canonical_symbol_name;
    pr.lcsc_part     = extracted.lcsc_part;
    pr.jlcpcb_class  = "Custom";
    pr.datasheet_url = extracted.datasheet_url;
    pr.purchase_url  = opts.custom_purchase_url;
    pr.params_json   = extracted.params_json;
    pr.keywords      = ToLower(pr.mpn + " " + pr.value + " " + pr.manufacturer + " " + pr.footprint_id + " " + pr.specs);
    pr.is_user_custom = true;
    pr.sync_source   = "ai_datasheet";
    PopulatePartIndexedParameters(pr);
    out.part_record = std::move(pr);

    out.ok = true;
    return out;
}

DatasheetAiBuildResult BuildLibraryAssetsFromAiDatasheetJson(
    std::string_view               raw_ai_text,
    const PartsDatabase*           existing_db,
    const DatasheetAiBuildOptions& opts)
{
    const DatasheetAiExtractedSpec extracted = ParseDatasheetAiJson(raw_ai_text);
    return BuildLibraryAssetsFromAiDatasheet(extracted, existing_db, opts);
}

DatasheetAiCommitResult CommitDatasheetAiBuildToLibrary(
    const DatasheetAiBuildResult&   build,
    PartsDatabase&                  db,
    const std::filesystem::path&    user_lib_root,
    const std::filesystem::path&    source_pdf_path,
    const DatasheetAiCommitOptions& opts)
{
    DatasheetAiCommitResult out;
    if (!build.ok)
    {
        out.error = !build.error.empty() ? build.error : "规格书建库预览无效，无法写入库";
        return out;
    }

    std::error_code ec;
    std::filesystem::create_directories(user_lib_root, ec);

    const std::string symName = !Trim(opts.override_symbol_name).empty()
                                    ? SanitizeFilenameStem(opts.override_symbol_name)
                                    : build.canonical_symbol_name;
    const std::string fpName = !Trim(opts.override_footprint_name).empty()
                                   ? SanitizeFilenameStem(opts.override_footprint_name)
                                   : build.canonical_footprint_name;
    const std::string baseFpName = StripFootprintDensitySuffix(fpName);

    const bool shouldReuseFp =
        opts.reuse_existing_footprint && build.matched_existing_footprint &&
        !opts.overwrite_existing_footprint && Trim(opts.override_footprint_name).empty() &&
        !build.existing_footprint_fpid.empty();

    const std::string targetFpLibNick(lixteen::contracts::kFpLibUser);
    const std::string targetSymLibNick(lixteen::contracts::kSymLibUser);

    std::string finalFpId   = shouldReuseFp ? build.existing_footprint_id : fpName;
    std::string finalFpFpid = shouldReuseFp ? build.existing_footprint_fpid
                                            : (targetFpLibNick + ":" + fpName);

    // 1. Write 3D models & footprints under canonical <LibRoot>/{footprints,3dmodels}/LX_*_User.*
    if (!shouldReuseFp)
    {
        const std::filesystem::path prettyDir = user_lib_root / "footprints" / (targetFpLibNick + ".pretty");
        const std::filesystem::path shapesDir =
            user_lib_root / "3dmodels" / Model3dShapesDirForFpLib(targetFpLibNick);
        std::filesystem::create_directories(prettyDir, ec);
        std::filesystem::create_directories(shapesDir, ec);

        std::string writeErr;
        if (opts.write_3d_models)
        {
            out.model_step_path = shapesDir / (baseFpName + ".step");
            out.model_wrl_path  = shapesDir / (baseFpName + ".wrl");
            if (!build.step_3d_content.empty())
            {
                if (!WriteTextFileUtf8(out.model_step_path, build.step_3d_content, &writeErr))
                {
                    out.error = writeErr;
                    return out;
                }
            }
            if (!build.wrl_3d_content.empty())
            {
                WriteTextFileUtf8(out.model_wrl_path, build.wrl_3d_content, nullptr);
            }
        }

        std::string modToWrite = build.kicad_mod_content;
        {
            const std::string modelUri =
                "${KICAD10_3DMODEL_DIR}/" + Model3dShapesDirForFpLib(targetFpLibNick) +
                "/" + baseFpName + ".step";
            const auto resan = SanitizeKicadModAndAuditDfm(modToWrite, fpName, modelUri);
            if (resan.ok) modToWrite = resan.sanitized_mod_text;
        }
        out.fp_mod_path = prettyDir / (fpName + ".kicad_mod");
        if (!WriteTextFileUtf8(out.fp_mod_path, modToWrite, &writeErr))
        {
            out.error = writeErr;
            return out;
        }

        // Upsert primary FootprintRecord into SQLite DB
        FootprintRecord fpRec;
        fpRec.footprint_id      = fpName;
        fpRec.standard_code     = baseFpName;
        fpRec.display_name      = fpName;
        fpRec.package_family    = build.fp_result.package_family;
        fpRec.mount_type        = build.fp_result.mount_type;
        fpRec.pin_count         = build.fp_result.signal_pad_count;
        fpRec.pitch_mm          = build.extracted.ipc_params.pitch_mm;
        fpRec.body_w_mm         = build.fp_result.body_w_mm;
        fpRec.body_h_mm         = build.fp_result.body_h_mm;
        fpRec.body_z_mm         = build.fp_result.body_z_mm;
        fpRec.ipc_density       = build.fp_result.ipc_density_code;
        fpRec.description       = build.extracted.description;
        fpRec.keywords          = ToLower(fpName + " " + build.extracted.mpn + " " + build.extracted.raw_package_name);
        fpRec.kicad_fpid        = finalFpFpid;
        fpRec.disk_mod_path     = out.fp_mod_path;
        fpRec.model_3d_path     = out.model_step_path;
        fpRec.source_kind       = "ai";
        fpRec.density_tier      = ExtractFootprintDensityTier(fpName);
        fpRec.base_footprint_id = baseFpName;
        fpRec.silk_width_mm     = 0.10;
        fpRec.geom_fingerprint  = build.geometry_fingerprint;
        db.UpsertCustomFootprint(fpRec);

        // Optional _HD high-density companion
        if (opts.write_hd_companion && !build.kicad_mod_hd_content.empty())
        {
            const std::string hdName = ApplyFootprintDensitySuffix(baseFpName, "HD");
            out.fp_hd_mod_path       = prettyDir / (hdName + ".kicad_mod");
            std::string hdMod        = build.kicad_mod_hd_content;
            {
                const std::string modelUri =
                    "${KICAD10_3DMODEL_DIR}/" + Model3dShapesDirForFpLib(targetFpLibNick) +
                    "/" + baseFpName + ".step";
                FootprintDfmSanitizeOptions hdOpts;
                hdOpts.courtyard_excess_mm = 0.10;
                const auto resan = SanitizeKicadModAndAuditDfm(hdMod, hdName, modelUri, hdOpts);
                if (resan.ok) hdMod = resan.sanitized_mod_text;
            }
            if (WriteTextFileUtf8(out.fp_hd_mod_path, hdMod, nullptr))
            {
                FootprintRecord hdRec    = fpRec;
                hdRec.footprint_id       = hdName;
                hdRec.display_name       = hdName;
                hdRec.ipc_density        = "L";
                hdRec.kicad_fpid         = targetFpLibNick + ":" + hdName;
                hdRec.disk_mod_path      = out.fp_hd_mod_path;
                hdRec.density_tier       = "HD";
                hdRec.base_footprint_id  = baseFpName;
                db.UpsertCustomFootprint(hdRec);
                out.saved_hd_footprint_fpid = hdRec.kicad_fpid;
            }
        }
    }
    else
    {
        out.reused_existing_footprint = true;
    }

    // 2. Write Symbol into canonical <LibRoot>/symbols/LX_SYM_User.kicad_sym
    const std::filesystem::path symDir = user_lib_root / "symbols";
    std::filesystem::create_directories(symDir, ec);
    out.sym_lib_path = symDir / (targetSymLibNick + ".kicad_sym");
    SymbolTableSpec symToWrite = build.symbol_table_spec;
    symToWrite.symbol_name     = symName;
    symToWrite.footprint_fpid  = finalFpFpid;
    std::string savedSymName;
    std::string symErr;
    if (!WriteTabularSymbolToKiCadLib(out.sym_lib_path, symToWrite, &savedSymName, &symErr))
    {
        out.error = !symErr.empty() ? symErr : "写入原理图符号库失败";
        return out;
    }
    {
        int maxU = 1;
        for (const auto& p : symToWrite.pins) maxU = std::max(maxU, std::max(1, p.unit));
        SymbolRecord symRec;
        symRec.lib_nick             = targetSymLibNick;
        symRec.symbol_name          = savedSymName;
        symRec.symbol_id            = symRec.lib_nick + ":" + savedSymName;
        symRec.display_name         = !build.extracted.mpn.empty() ? build.extracted.mpn : savedSymName;
        symRec.category             = build.extracted.category.empty() ? "mcu_mpu" : build.extracted.category;
        symRec.archetype            = "ic";
        symRec.reference_prefix     = symToWrite.reference_prefix;
        symRec.pin_count            = static_cast<int>(symToWrite.pins.size());
        symRec.unit_count           = maxU;
        symRec.default_footprint_id = finalFpFpid;
        symRec.description          = build.extracted.description;
        symRec.keywords             = ToLower(savedSymName + " " + build.extracted.mpn);
        symRec.source_kind          = "ai";
        symRec.disk_sym_lib_path    = out.sym_lib_path;
        (void)db.UpsertGlobalSymbol(symRec, nullptr);
    }

    // 3. Optionally cache local source PDF datasheet into user_lib_root/datasheets/
    PartRecord partRec   = build.part_record;
    partRec.footprint_id = finalFpId;
    partRec.package_code = NormalizeBomBasePackage(finalFpId, true);
    partRec.symbol_lib_id = targetSymLibNick + ":" + savedSymName;
    if (!Trim(opts.override_purchase_url).empty()) partRec.purchase_url = Trim(opts.override_purchase_url);
    if (!Trim(opts.override_image_local_path).empty()) partRec.image_local_path = Trim(opts.override_image_local_path);

    if (opts.copy_local_datasheet_pdf && !source_pdf_path.empty() &&
        std::filesystem::exists(source_pdf_path, ec) && std::filesystem::is_regular_file(source_pdf_path, ec))
    {
        const std::filesystem::path dsDir = user_lib_root / "datasheets";
        std::filesystem::create_directories(dsDir, ec);
        const std::string ext = source_pdf_path.extension().empty()
                                    ? std::string(".pdf")
                                    : PathToUtf8(source_pdf_path.extension());
        out.cached_datasheet_path = dsDir / (SanitizeFilenameStem(symName) + ext);
        std::filesystem::copy_file(
            source_pdf_path, out.cached_datasheet_path,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec)
        {
            partRec.datasheet_local_path = PathToUtf8(out.cached_datasheet_path);
        }
    }

    PopulatePartIndexedParameters(partRec);
    std::string dbErr;
    if (!db.UpsertCustomPart(partRec, &dbErr))
    {
        out.error = !dbErr.empty() ? dbErr : "器件记录写入 SQLite 数据库失败";
        return out;
    }

    out.ok                   = true;
    out.saved_part_id        = partRec.part_id;
    out.saved_symbol_id      = partRec.symbol_lib_id;
    out.saved_footprint_fpid = finalFpFpid;
    return out;
}

}  // namespace lixteen::library
