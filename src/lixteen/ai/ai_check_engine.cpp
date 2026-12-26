#include "ai/ai_internal.h"
#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/version.h"
#include "lixteen/workspace/git_server_manager.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>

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

#if defined(LIXTEEN_HAS_ZLIB) && LIXTEEN_HAS_ZLIB
#include <zlib.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include <wincred.h>
#include <winhttp.h>
#elif defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
#include <arpa/inet.h>
#include <curl/curl.h>
#include <netdb.h>
#include <sys/socket.h>
#endif

namespace lixteen::ai
{
namespace
{
using namespace lixteen::ai::detail;
using json = nlohmann::json;
bool SameNetNameIgnoringLeadingSlash(std::string_view a, std::string_view b)
{
    if (a == b)
    {
        return true;
    }
    while (!a.empty() && a.front() == '/')
    {
        a.remove_prefix(1);
    }
    while (!b.empty() && b.front() == '/')
    {
        b.remove_prefix(1);
    }
    return !a.empty() && a == b;
}

lixteen::workbench::DiagnosticSeverity ParseFindingSeverity(std::string_view sev)
{
    const std::string l = ToLowerAscii(sev);
    if (l == "error" || l == "critical" || l == "high" || l == "must_fix" || l == "错误")
    {
        return lixteen::workbench::DiagnosticSeverity::Error;
    }
    if (l == "unconnected" || l == "未连接")
    {
        return lixteen::workbench::DiagnosticSeverity::Unconnected;
    }
    if (l == "info" || l == "low" || l == "note" || l == "提示")
    {
        return lixteen::workbench::DiagnosticSeverity::Info;
    }
    return lixteen::workbench::DiagnosticSeverity::Warning;
}

std::string NormalizeCoverageStatus(std::string_view status)
{
    const std::string l = ToLowerAscii(status);
    if (l == "reviewed" || l == "suspected" || l == "insufficient_evidence" ||
        l == "not_applicable")
    {
        return l;
    }
    return "insufficient_evidence";
}

std::string FormatLocationString(
    lixteen::workbench::DocumentKind doc,
    const CanvasJumpTarget& jt,
    const lixteen::workbench::FocusTarget& resolved)
{
    std::string prefix = (doc == lixteen::workbench::DocumentKind::Pcb) ? "PCB" : "原理图";
    if (!jt.ref_des.empty())
    {
        prefix += " " + jt.ref_des;
        if (!jt.pin_number.empty())
        {
            prefix += "." + jt.pin_number;
        }
    }
    else if (!jt.net_name.empty())
    {
        prefix += " [" + jt.net_name + "]";
    }

    const double scale = (doc == lixteen::workbench::DocumentKind::Pcb) ? 1000000.0 : 10000.0;
    const double xm    = static_cast<double>(resolved.pos_x_iu) / scale;
    const double ym    = static_cast<double>(resolved.pos_y_iu) / scale;

    char buf[96];
    std::snprintf(buf, sizeof(buf), " (%.2f, %.2f mm)", xm, ym);
    return prefix + buf;
}

}  // namespace

std::vector<AiEndpointConfig> DefaultEndpointPresets()
{
    return {
        {
            .provider            = AiProviderKind::GoogleGemini,
            .base_url            = "https://generativelanguage.googleapis.com/v1beta/openai",
            .model               = "gemini-4-carbon",
            .custom_prompt       = "",
            .reasoning_effort    = "high",
            .autonomous_mode     = true,
            .timeout_seconds     = 180,
            .max_tool_rounds     = 0,
            .enable_external_mcp = false,
        },
        {
            .provider            = AiProviderKind::AntigravityDesktop,
            .base_url            = "antigravity://desktop",
            .model               = "auto",
            .custom_prompt       = "",
            .reasoning_effort    = "high",
            .autonomous_mode     = true,
            .timeout_seconds     = 300,
            .max_tool_rounds     = 0,
            .enable_external_mcp = true,
        },
        {
            .provider            = AiProviderKind::DeepSeek,
            .base_url            = "https://api.deepseek.com/v1",
            .model               = "deepseek-v4.1",
            .custom_prompt       = "",
            .reasoning_effort    = "high",
            .autonomous_mode     = true,
            .timeout_seconds     = 180,
            .max_tool_rounds     = 0,
            .enable_external_mcp = false,
        },
        {
            .provider            = AiProviderKind::OpenAiCompatible,
            .base_url            = "https://api.openai.com/v1",
            .model               = "gpt-4.1",
            .custom_prompt       = "",
            .reasoning_effort    = "high",
            .autonomous_mode     = true,
            .timeout_seconds     = 120,
            .max_tool_rounds     = 0,
            .enable_external_mcp = false,
        },
        {
            .provider            = AiProviderKind::AnthropicClaude,
            .base_url            = "https://api.anthropic.com/v1",
            .model               = "claude-sonnet-4-20250514",
            .custom_prompt       = "",
            .reasoning_effort    = "high",
            .autonomous_mode     = true,
            .timeout_seconds     = 120,
            .max_tool_rounds     = 0,
            .enable_external_mcp = false,
        },
        {
            .provider            = AiProviderKind::CodexCli,
            .base_url            = "codex://cli",
            .model               = "auto",
            .custom_prompt       = "",
            .reasoning_effort    = "high",
            .autonomous_mode     = true,
            .timeout_seconds     = 300,
            .max_tool_rounds     = 0,
            .enable_external_mcp = true,
        },
    };
}

std::string_view ProviderName(AiProviderKind provider) noexcept
{
    switch (provider)
    {
        case AiProviderKind::GoogleGemini:
            return "Google Gemini 4";
        case AiProviderKind::AntigravityDesktop:
            return "Antigravity 账号套餐";
        case AiProviderKind::CodexCli:
            return "OpenAI Codex 账号套餐";
        case AiProviderKind::DeepSeek:
            return "DeepSeek";
        case AiProviderKind::OpenAiCompatible:
            return "OpenAI Compatible";
        case AiProviderKind::AnthropicClaude:
            return "Anthropic Claude";
    }
    return "Unknown";
}

std::string NormalizeReasoningEffort(std::string_view effort, std::string_view model)
{
    std::string e = ToLowerAscii(TrimAscii(effort));
    if (e == "extra high" || e == "extra_high" || e == "extra-high")
    {
        e = "xhigh";
    }
    const std::string m = ToLowerAscii(TrimAscii(model));
    if (m.rfind("gpt-", 0) == 0 || m.rfind("o3", 0) == 0 || m.rfind("o4", 0) == 0 ||
        m.find("codex") != std::string::npos || m.find("astra") != std::string::npos)
    {
        return NormalizeCodexCliEffort(e, model);
    }
    if (e == "low" || e == "medium" || e == "high")
    {
        return e;
    }
    if (e == "xhigh" || e == "max" || e == "ultra" || e == "persistent")
    {
        if (m.empty() || m == "auto" || m == "antigravity-desktop" || m == "default" ||
            m.find("neon") != std::string::npos || m.find("hydrogen") != std::string::npos ||
            m.find("flash") != std::string::npos || m.find("argon") != std::string::npos)
        {
            return "xhigh";
        }
        return "high";
    }
    return "high";
}

bool IsGeminiProviderOrModel(AiProviderKind provider, std::string_view model)
{
    if (provider == AiProviderKind::GoogleGemini || provider == AiProviderKind::AntigravityDesktop)
    {
        return true;
    }
    const std::string m = ToLowerAscii(TrimAscii(model));
    return m.rfind("gemini-4", 0) == 0 || m.rfind("gemini-3", 0) == 0;
}

bool IsOpenAiOrCodexModel(AiProviderKind provider, std::string_view model)
{
    if (provider == AiProviderKind::CodexCli || provider == AiProviderKind::OpenAiCompatible)
    {
        return true;
    }
    const std::string m = ToLowerAscii(TrimAscii(model));
    return m.rfind("gpt-", 0) == 0 || m.rfind("o3", 0) == 0 || m.rfind("o4", 0) == 0 ||
           m.find("codex") != std::string::npos || m.find("astra") != std::string::npos;
}

std::string NormalizeAntigravityModelSlug(std::string_view model_or_tier)
{
    const std::string s = ToLowerAscii(TrimAscii(model_or_tier));
    if (s.empty() || s == "auto" || s == "antigravity-desktop" || s == "default" ||
        s.find("智能自动") != std::string::npos)
    {
        return "auto";
    }
    if (s == "flash_lite" || s == "flash-lite" || s == "lite" ||
        s.find("hydrogen") != std::string::npos || s.find("免费") != std::string::npos)
    {
        return "gemini-4-hydrogen";
    }
    if (s == "flash" || s.find("neon") != std::string::npos)
    {
        if (s.find("orchestrator") != std::string::npos)
        {
            return "orchestrator-neon";
        }
        return "gemini-4-neon";
    }
    if (s == "pro" || s.find("carbon") != std::string::npos ||
        s.find("4-pro") != std::string::npos || s.find("3-pro") != std::string::npos)
    {
        return "gemini-4-carbon";
    }
    if (s.find("orchestrator") != std::string::npos)
    {
        return "orchestrator-neon";
    }
    if (s.find("claude") != std::string::npos)
    {
        if (s == "claude" || s.find("5-5") != std::string::npos || s.find("5.5") != std::string::npos)
        {
            return "claude-sonnet-5-5";
        }
        return std::string(TrimAscii(model_or_tier));
    }
    if (s.find("argon") != std::string::npos)
    {
        return "gemini-4-argon";
    }
    return std::string(TrimAscii(model_or_tier));
}

std::string NormalizeAntigravityCliEffort(std::string_view effort, std::string_view model_slug)
{
    const std::string slug = NormalizeAntigravityModelSlug(model_slug);
    const std::string lowSlug = ToLowerAscii(slug);
    if (lowSlug.find("orchestrator") != std::string::npos)
    {
        return {};  // Orchestrator handles effort internally; omit --effort.
    }

    const std::string e = ToLowerAscii(TrimAscii(effort));
    if (e == "low" || e == "medium" || e == "high")
    {
        return e;
    }
    if (e == "xhigh")
    {
        if (lowSlug == "auto" || lowSlug.find("neon") != std::string::npos ||
            lowSlug.find("hydrogen") != std::string::npos || lowSlug.find("argon") != std::string::npos)
        {
            return "xhigh";
        }
        return "high";
    }
    return "high";
}

std::string FormatAntigravityPlanAndSpeedLabel(std::string_view model_or_tier, bool compact)
{
    const std::string slug = NormalizeAntigravityModelSlug(model_or_tier);
    if (slug == "auto")
    {
        return compact ? "Antigravity · 智能自动" : "智能自动推荐 (按复杂度分流)";
    }
    if (slug == "gemini-4-hydrogen")
    {
        return compact ? "免费/Plus · 极速 (Hydrogen)" : "免费/Plus · 极速秒回 (Gemini 4 Hydrogen)";
    }
    if (slug == "gemini-4-neon")
    {
        return compact ? "Pro/Ultra · 高速 (Neon)" : "Pro/Ultra · 均衡高速 (Gemini 4 Neon)";
    }
    if (slug == "gemini-4-carbon")
    {
        return compact ? "Pro/Ultra · 旗舰 (Carbon)" : "Pro/Ultra · 旗舰深度 (Gemini 4 Carbon)";
    }
    if (slug == "orchestrator-neon")
    {
        return compact ? "Pro/Ultra · 双模 (Orchestrator)" : "Pro/Ultra · 双模协同 (Orchestrator (Neon))";
    }
    if (slug == "claude-sonnet-5-5")
    {
        return compact ? "Pro/Ultra · Claude 5.5" : "Pro/Ultra · Claude 推理 (claude-sonnet-5-5)";
    }
    if (slug == "gemini-4-argon")
    {
        return compact ? "Enterprise · 前沿 (Argon)" : "Enterprise · 前沿专享 (Gemini 4 Argon)";
    }
    const std::string raw = std::string(TrimAscii(model_or_tier));
    return compact ? ("Antigravity · " + raw) : raw;
}

std::string NormalizeCodexModelSlug(std::string_view model_or_tier)
{
    const std::string raw = std::string(TrimAscii(model_or_tier));
    const std::string s   = ToLowerAscii(raw);
    if (s.empty() || s == "auto" || s == "codex" || s == "codex-cli" || s == "default" ||
        s.find("智能自动") != std::string::npos)
    {
        return "auto";
    }
    // Extract canonical slug wrapped inside trailing parentheses, e.g. "GPT-6.3-Astra (gpt-6.3-astra)".
    if (const std::size_t lp = raw.rfind('('), rp = raw.rfind(')');
        lp != std::string::npos && rp != std::string::npos && rp > lp + 1)
    {
        const std::string inner = TrimAscii(std::string_view(raw).substr(lp + 1, rp - lp - 1));
        const std::string lowIn = ToLowerAscii(inner);
        if (lowIn.rfind("gpt-", 0) == 0 || lowIn.rfind("o4-", 0) == 0 || lowIn.rfind("o3", 0) == 0 ||
            lowIn.find("codex") != std::string::npos)
        {
            return lowIn;
        }
    }
    if (s == "fast" || s == "mini" || s == "lite" || s == "flash_lite" || s == "flash-lite" ||
        s.find("o4-mini") != std::string::npos || s.find("codex-mini") != std::string::npos ||
        s.find("极速") != std::string::npos)
    {
        return "o4-mini";
    }
    if (s.find("5.2") != std::string::npos || s.find("5-2") != std::string::npos)
    {
        return "gpt-5.2-codex";
    }
    if (s.find("5.3") != std::string::npos || s.find("5-3") != std::string::npos)
    {
        return "gpt-5.3-codex";
    }
    if (s.find("5.4") != std::string::npos || s.find("5-4") != std::string::npos)
    {
        return "gpt-5.4";
    }
    return raw;
}

std::vector<std::string> SupportedCodexReasoningEfforts(std::string_view model_slug)
{
    static const std::vector<std::string> kFullLadder = {
        "low", "medium", "high", "xhigh", "max", "ultra", "persistent"};
    static const std::vector<std::string> kUltraLadder = {
        "low", "medium", "high", "xhigh", "max", "ultra"};
    static const std::vector<std::string> kMaxLadder = {
        "low", "medium", "high", "xhigh", "max"};
    static const std::vector<std::string> kXHighLadder = {
        "low", "medium", "high", "xhigh"};
    static const std::vector<std::string> kHighLadder = {
        "low", "medium", "high"};

    const std::string slug = ToLowerAscii(NormalizeCodexModelSlug(model_slug));
    const auto        discovered = DiscoverLocalCliModels(AiProviderKind::CodexCli);

    if (slug.empty() || slug == "auto")
    {
        if (!discovered.empty() && !discovered.front().supported_efforts.empty())
        {
            return discovered.front().supported_efforts;
        }
        return kFullLadder;
    }

    for (const auto& dm : discovered)
    {
        if (ToLowerAscii(dm.id) == slug && !dm.supported_efforts.empty())
        {
            return dm.supported_efforts;
        }
    }

    if (slug == "o4-mini")
    {
        return kHighLadder;
    }
    if (slug.rfind("gpt-5.2", 0) == 0 || slug.rfind("gpt-5.3", 0) == 0 || slug.rfind("gpt-5.4", 0) == 0 ||
        slug.rfind("gpt-4", 0) == 0)
    {
        return kXHighLadder;
    }
    if (slug.find("luna") != std::string::npos)
    {
        return kMaxLadder;
    }
    if (slug.rfind("gpt-6.3", 0) == 0)
    {
        return kFullLadder;
    }
    if (slug.rfind("gpt-6", 0) == 0)
    {
        return kUltraLadder;
    }
    return kFullLadder;
}

std::string FormatOpenAiEffortLabel(std::string_view effort, bool compact)
{
    std::string e = ToLowerAscii(TrimAscii(effort));
    if (e == "extra high" || e == "extra_high" || e == "extra-high")
    {
        e = "xhigh";
    }
    if (e == "low")
    {
        return compact ? "Low" : "Low · 快速轻推理";
    }
    if (e == "medium")
    {
        return compact ? "Medium" : "Medium · 均衡推理";
    }
    if (e == "high")
    {
        return compact ? "High" : "High · 深度推理";
    }
    if (e == "xhigh")
    {
        return compact ? "XHigh" : "Extra High (xhigh) · 超高深度";
    }
    if (e == "max")
    {
        return compact ? "Max" : "Max · 极限深度";
    }
    if (e == "ultra")
    {
        return compact ? "Ultra" : "Ultra · 自动拆解与最大推理";
    }
    if (e == "persistent")
    {
        return compact ? "Persistent" : "Persistent · 持久长程攻坚";
    }
    return compact ? "High" : "High · 深度推理";
}

std::string NormalizeCodexCliEffort(std::string_view effort, std::string_view model_slug)
{
    static constexpr std::string_view kCanonicalOrder[] = {
        "low", "medium", "high", "xhigh", "max", "ultra", "persistent"};

    std::string e = ToLowerAscii(TrimAscii(effort));
    if (e == "extra high" || e == "extra_high" || e == "extra-high")
    {
        e = "xhigh";
    }
    int reqRank = -1;
    for (int i = 0; i < static_cast<int>(std::size(kCanonicalOrder)); ++i)
    {
        if (e == kCanonicalOrder[i])
        {
            reqRank = i;
            break;
        }
    }
    if (reqRank < 0)
    {
        e       = "high";
        reqRank = 2;
    }

    const auto supported = SupportedCodexReasoningEfforts(model_slug);
    if (supported.empty())
    {
        return e;
    }
    for (const auto& s : supported)
    {
        if (ToLowerAscii(s) == e)
        {
            return e;
        }
    }

    // Clamp cleanly to the highest supported effort at or below reqRank.
    std::string best;
    int         bestRank = -1;
    for (const auto& s : supported)
    {
        const std::string sl = ToLowerAscii(s);
        for (int i = 0; i < static_cast<int>(std::size(kCanonicalOrder)); ++i)
        {
            if (sl == kCanonicalOrder[i] && i <= reqRank && i > bestRank)
            {
                bestRank = i;
                best     = sl;
            }
        }
    }
    return !best.empty() ? best : supported.back();
}

std::string FormatCodexPlanAndSpeedLabel(std::string_view model_or_tier, bool compact)
{
    const std::string slug = NormalizeCodexModelSlug(model_or_tier);
    const std::string low  = ToLowerAscii(slug);
    if (low == "auto")
    {
        return compact ? "Codex · 智能自动" : "智能自动推荐 (按复杂度分流)";
    }
    if (low == "gpt-6.3-astra")
    {
        return compact ? "GPT-6.3-Astra (旗舰)" : "GPT-6.3-Astra (gpt-6.3-astra · 最新旗舰)";
    }
    if (low == "gpt-6.2-astra")
    {
        return compact ? "GPT-6.2-Astra" : "GPT-6.2-Astra (gpt-6.2-astra)";
    }
    if (low == "gpt-6.2-sol")
    {
        return compact ? "GPT-6.2-Sol (高速)" : "GPT-6.2-Sol (gpt-6.2-sol · 高速均衡)";
    }
    if (low == "gpt-6.1-terra")
    {
        return compact ? "GPT-6.1 Terra" : "GPT-6.1 Terra (gpt-6.1-terra)";
    }
    if (low == "gpt-6.1-sol")
    {
        return compact ? "GPT-6.1-Sol" : "GPT-6.1-Sol (gpt-6.1-sol)";
    }
    if (low == "gpt-6-astra")
    {
        return compact ? "GPT-6-Astra" : "GPT-6-Astra (gpt-6-astra)";
    }
    if (low == "gpt-6-sol")
    {
        return compact ? "GPT-6-Sol" : "GPT-6-Sol (gpt-6-sol)";
    }
    if (low == "gpt-6-luna")
    {
        return compact ? "GPT-6-Luna (轻量)" : "GPT-6-Luna (gpt-6-luna · 轻量极速)";
    }
    if (low == "gpt-5.6-luna")
    {
        return compact ? "GPT-5.6-Luna" : "GPT-5.6-Luna (gpt-5.6-luna)";
    }
    if (low == "o4-mini")
    {
        return compact ? "Plus/Pro · 极速 (o4-mini)" : "Plus/Pro · 极速秒回 (o4-mini)";
    }
    if (low == "gpt-5.2-codex")
    {
        return compact ? "Plus/Pro · 高速 (5.2 Codex)" : "Plus/Pro · 均衡高速 (GPT-5.2 Codex)";
    }
    if (low == "gpt-5.3-codex")
    {
        return compact ? "Plus/Pro · 旗舰 (5.3 Codex)" : "Plus/Pro · 旗舰编码 (GPT-5.3 Codex)";
    }
    if (low == "gpt-5.4")
    {
        return compact ? "Pro/Team · 全能 (GPT-5.4)" : "Pro/Team · 深度全能 (GPT-5.4)";
    }
    const std::string raw = std::string(TrimAscii(model_or_tier));
    return compact ? ("Codex · " + raw) : raw;
}

AiTaskComplexity ClassifyHardwarePromptComplexity(std::string_view prompt, bool is_design_review)
{
    if (is_design_review)
    {
        return AiTaskComplexity::Complex;
    }

    const std::string trimmed = std::string(TrimAscii(prompt));
    if (trimmed.size() >= 180 || trimmed.find('\n') != std::string::npos)
    {
        return AiTaskComplexity::Complex;
    }

    const std::string low = ToLowerAscii(trimmed);
    static constexpr std::string_view kComplexSignals[] = {
        "检查", "审查", "排错", "排查", "同步", "自动布线", "布线", "布局", "规则",
        "阻抗", "差分", "drc", "erc", "bom", "gerber", "制板", "电源树", "滤波",
        "emi", "emc", "信号完整性", "si/pi", "高速", "ddr", "lpddr", "pcie", "usb3",
        "hdmi", "lvds", "pmic", "buck", "boost", "ldo", "mosfet", "mos管", "拓扑",
        "批量", "全板", "重构", "优化", "仿真", "改图", "设计一个", "画一个", "生成原理图",
        "设计检查", "autoroute", "placement", "impedance", "stackup", "copper zone",
        "diff pair", "design review", "check schematic", "check pcb", "eco"
    };
    for (const auto sig : kComplexSignals)
    {
        if (low.find(sig) != std::string::npos)
        {
            return AiTaskComplexity::Complex;
        }
    }

    if (low.find("pcb") != std::string::npos &&
        (low.find("改") != std::string::npos || low.find("画") != std::string::npos ||
         low.find("查") != std::string::npos || low.find("优") != std::string::npos ||
         low.find("布") != std::string::npos || low.find("导出") != std::string::npos ||
         low.find("review") != std::string::npos || low.find("route") != std::string::npos))
    {
        return AiTaskComplexity::Complex;
    }

    return AiTaskComplexity::Simple;
}

ResolvedAiTaskRoute ResolveTaskRoutingForPrompt(
    const AiEndpointConfig& cfg,
    std::string_view        prompt,
    bool                    is_design_review)
{
    ResolvedAiTaskRoute out;
    out.complexity = ClassifyHardwarePromptComplexity(prompt, is_design_review);

    auto effortLabelZh = [](std::string_view eff) -> std::string {
        const std::string e = ToLowerAscii(TrimAscii(eff));
        if (e == "low")
            return "轻量";
        if (e == "medium")
            return "均衡";
        if (e == "xhigh")
            return "超深";
        if (e == "high")
            return "深度";
        return e;
    };

    if (cfg.provider == AiProviderKind::AntigravityDesktop)
    {
        const std::string baseSlug = NormalizeAntigravityModelSlug(cfg.model);
        const bool isAuto = (baseSlug == "auto" || TrimAscii(cfg.model).empty());
        if (isAuto && cfg.auto_route_by_complexity)
        {
            out.auto_routed = true;
            if (out.complexity == AiTaskComplexity::Complex)
            {
                std::string m = NormalizeAntigravityModelSlug(cfg.agy_complex_model);
                if (m.empty() || m == "auto")
                {
                    m = "gemini-4-carbon";
                }
                const std::string rawEff =
                    !TrimAscii(cfg.agy_complex_effort).empty() ? cfg.agy_complex_effort : cfg.reasoning_effort;
                out.effective_model  = m;
                out.effective_effort = NormalizeAntigravityCliEffort(rawEff, m);
                out.route_summary_zh =
                    "智能分流[复杂任务] → " + FormatAntigravityPlanAndSpeedLabel(m, true) +
                    (out.effective_effort.empty() ? std::string{} : (" · 思考=" + effortLabelZh(out.effective_effort)));
            }
            else
            {
                std::string m = NormalizeAntigravityModelSlug(cfg.agy_simple_model);
                if (m.empty() || m == "auto")
                {
                    m = "gemini-4-hydrogen";
                }
                const std::string rawEff =
                    !TrimAscii(cfg.agy_simple_effort).empty() ? cfg.agy_simple_effort : cfg.reasoning_effort;
                out.effective_model  = m;
                out.effective_effort = NormalizeAntigravityCliEffort(rawEff, m);
                out.route_summary_zh =
                    "智能分流[简单任务] → " + FormatAntigravityPlanAndSpeedLabel(m, true) +
                    (out.effective_effort.empty() ? std::string{} : (" · 思考=" + effortLabelZh(out.effective_effort)));
            }
            return out;
        }

        if (isAuto)
        {
            out.effective_model  = "auto";
            out.effective_effort = NormalizeAntigravityCliEffort(cfg.reasoning_effort, "auto");
            out.route_summary_zh = "智能自动推荐 · 思考=" + effortLabelZh(out.effective_effort);
            return out;
        }

        out.effective_model  = baseSlug;
        out.effective_effort = NormalizeAntigravityCliEffort(cfg.reasoning_effort, out.effective_model);
        out.route_summary_zh =
            FormatAntigravityPlanAndSpeedLabel(out.effective_model, true) +
            (out.effective_effort.empty() ? std::string{} : (" · 思考=" + effortLabelZh(out.effective_effort)));
        return out;
    }

    if (cfg.provider == AiProviderKind::CodexCli)
    {
        const std::string baseSlug = NormalizeCodexModelSlug(cfg.model);
        const bool isAuto = (baseSlug == "auto" || TrimAscii(cfg.model).empty());
        if (isAuto && cfg.auto_route_by_complexity)
        {
            out.auto_routed = true;
            if (out.complexity == AiTaskComplexity::Complex)
            {
                std::string m = NormalizeCodexModelSlug(cfg.codex_complex_model);
                if (m.empty() || m == "auto")
                {
                    m = "gpt-6.3-astra";
                }
                const std::string rawEff =
                    !TrimAscii(cfg.codex_complex_effort).empty() ? cfg.codex_complex_effort : cfg.reasoning_effort;
                out.effective_model  = m;
                out.effective_effort = NormalizeCodexCliEffort(rawEff, m);
                out.route_summary_zh =
                    "智能分流[复杂任务] → " + FormatCodexPlanAndSpeedLabel(m, true) +
                    " · Effort=" + FormatOpenAiEffortLabel(out.effective_effort, true);
            }
            else
            {
                std::string m = NormalizeCodexModelSlug(cfg.codex_simple_model);
                if (m.empty() || m == "auto")
                {
                    m = "gpt-6.2-sol";
                }
                const std::string rawEff =
                    !TrimAscii(cfg.codex_simple_effort).empty() ? cfg.codex_simple_effort : cfg.reasoning_effort;
                out.effective_model  = m;
                out.effective_effort = NormalizeCodexCliEffort(rawEff, m);
                out.route_summary_zh =
                    "智能分流[简单任务] → " + FormatCodexPlanAndSpeedLabel(m, true) +
                    " · Effort=" + FormatOpenAiEffortLabel(out.effective_effort, true);
            }
            return out;
        }

        if (isAuto)
        {
            out.effective_model  = "auto";
            out.effective_effort = NormalizeCodexCliEffort(cfg.reasoning_effort, "auto");
            out.route_summary_zh = "Codex 智能自动 · Effort=" + FormatOpenAiEffortLabel(out.effective_effort, true);
            return out;
        }

        out.effective_model  = baseSlug;
        out.effective_effort = NormalizeCodexCliEffort(cfg.reasoning_effort, out.effective_model);
        out.route_summary_zh =
            FormatCodexPlanAndSpeedLabel(out.effective_model, true) +
            " · Effort=" + FormatOpenAiEffortLabel(out.effective_effort, true);
        return out;
    }

    auto defaultModelForProvider = [&](bool complex) -> std::string {
        switch (cfg.provider)
        {
            case AiProviderKind::DeepSeek:
                return complex ? "deepseek-v4.1-reasoner" : "deepseek-v4.1";
            case AiProviderKind::AnthropicClaude:
                return complex ? "claude-sonnet-4-5" : "claude-haiku-4-5";
            case AiProviderKind::OpenAiCompatible:
                return complex ? "gpt-6.3-astra" : "gpt-6.2-sol";
            case AiProviderKind::GoogleGemini:
            default:
                return complex ? "gemini-4-carbon" : "gemini-4-hydrogen";
        }
    };

    auto modelMatchesDirectProvider = [&](std::string_view modelId) -> bool {
        const std::string low = ToLowerAscii(TrimAscii(modelId));
        if (low.empty() || low == "auto")
        {
            return false;
        }
        switch (cfg.provider)
        {
            case AiProviderKind::DeepSeek:
                return low.rfind("deepseek", 0) == 0;
            case AiProviderKind::GoogleGemini:
                return low.rfind("gemini", 0) == 0 || low.rfind("models/gemini", 0) == 0;
            case AiProviderKind::AnthropicClaude:
                return low.rfind("claude", 0) == 0;
            case AiProviderKind::OpenAiCompatible:
            {
                const std::string urlLow = ToLowerAscii(TrimAscii(cfg.base_url));
                if (urlLow.find("api.openai.com") != std::string::npos)
                {
                    if (low.rfind("gemini", 0) == 0 || low.rfind("deepseek", 0) == 0 ||
                        low.rfind("claude", 0) == 0)
                    {
                        return false;
                    }
                }
                return true;
            }
            default:
                return true;
        }
    };

    const std::string directLow = ToLowerAscii(TrimAscii(cfg.model));
    const bool isDirectAuto = directLow.empty() || directLow == "auto";
    if (isDirectAuto && cfg.auto_route_by_complexity)
    {
        out.auto_routed = true;
        if (out.complexity == AiTaskComplexity::Complex)
        {
            std::string m = std::string(TrimAscii(cfg.direct_complex_model));
            if (!modelMatchesDirectProvider(m))
            {
                m = defaultModelForProvider(true);
            }
            const std::string rawEff =
                !TrimAscii(cfg.direct_complex_effort).empty() ? cfg.direct_complex_effort : cfg.reasoning_effort;
            out.effective_model  = m;
            out.effective_effort = NormalizeReasoningEffort(rawEff, m);
            out.route_summary_zh = "智能分流[复杂任务] → " + m + " · 思考=" + effortLabelZh(out.effective_effort);
        }
        else
        {
            std::string m = std::string(TrimAscii(cfg.direct_simple_model));
            if (!modelMatchesDirectProvider(m))
            {
                m = defaultModelForProvider(false);
            }
            const std::string rawEff =
                !TrimAscii(cfg.direct_simple_effort).empty() ? cfg.direct_simple_effort : cfg.reasoning_effort;
            out.effective_model  = m;
            out.effective_effort = NormalizeReasoningEffort(rawEff, m);
            out.route_summary_zh = "智能分流[简单任务] → " + m + " · 思考=" + effortLabelZh(out.effective_effort);
        }
        return out;
    }

    if (isDirectAuto)
    {
        out.effective_model  = defaultModelForProvider(out.complexity == AiTaskComplexity::Complex);
        out.effective_effort = NormalizeReasoningEffort(cfg.reasoning_effort, out.effective_model);
        out.route_summary_zh =
            "智能自动 → " + out.effective_model + " · 思考=" + effortLabelZh(out.effective_effort);
        return out;
    }

    out.effective_model  = std::string(TrimAscii(cfg.model));
    out.effective_effort = NormalizeReasoningEffort(cfg.reasoning_effort, out.effective_model);
    out.route_summary_zh = out.effective_model + " · 思考=" + effortLabelZh(out.effective_effort);
    return out;
}

std::string SerializeEndpointConfigJson(const AiEndpointConfig& cfg)
{
    std::string provider_id = "google_gemini";
    if (cfg.provider == AiProviderKind::AntigravityDesktop)
    {
        provider_id = "antigravity_desktop";
    }
    else if (cfg.provider == AiProviderKind::CodexCli)
    {
        provider_id = "codex_cli";
    }
    else if (cfg.provider == AiProviderKind::DeepSeek)
    {
        provider_id = "deepseek";
    }
    else if (cfg.provider == AiProviderKind::OpenAiCompatible)
    {
        provider_id = "openai";
    }
    else if (cfg.provider == AiProviderKind::AnthropicClaude)
    {
        provider_id = "anthropic";
    }

    const std::string normEffort =
        (cfg.provider == AiProviderKind::CodexCli)
            ? NormalizeCodexCliEffort(cfg.reasoning_effort, cfg.model)
            : NormalizeReasoningEffort(cfg.reasoning_effort, cfg.model);

    // Intentionally excludes any secret/api_key field.
    return json({
        {"provider", provider_id},
        {"base_url", cfg.base_url},
        {"model", cfg.model},
        {"custom_prompt", cfg.custom_prompt},
        {"reasoning_effort", normEffort},
        {"autonomous_mode", cfg.autonomous_mode},
        {"timeout_seconds", cfg.timeout_seconds},
        {"max_tool_rounds", std::clamp(cfg.max_tool_rounds, 0, 999)},
        {"unlimited_rounds_v101", true},
        {"enable_external_mcp", cfg.enable_external_mcp},
        {"antigravity_desktop_exe", cfg.antigravity_desktop_exe},
        {"antigravity_cli_exe", cfg.antigravity_cli_exe},
        {"codex_cli_exe", cfg.codex_cli_exe},
        {"auto_route_by_complexity", cfg.auto_route_by_complexity},
        {"agy_complex_model", cfg.agy_complex_model},
        {"agy_complex_effort", NormalizeAntigravityCliEffort(cfg.agy_complex_effort, cfg.agy_complex_model)},
        {"agy_simple_model", cfg.agy_simple_model},
        {"agy_simple_effort", NormalizeAntigravityCliEffort(cfg.agy_simple_effort, cfg.agy_simple_model)},
        {"codex_complex_model", cfg.codex_complex_model},
        {"codex_complex_effort", NormalizeCodexCliEffort(cfg.codex_complex_effort, cfg.codex_complex_model)},
        {"codex_simple_model", cfg.codex_simple_model},
        {"codex_simple_effort", NormalizeCodexCliEffort(cfg.codex_simple_effort, cfg.codex_simple_model)},
        {"direct_complex_model", cfg.direct_complex_model},
        {"direct_complex_effort", NormalizeReasoningEffort(cfg.direct_complex_effort, cfg.direct_complex_model)},
        {"direct_simple_model", cfg.direct_simple_model},
        {"direct_simple_effort", NormalizeReasoningEffort(cfg.direct_simple_effort, cfg.direct_simple_model)},
        {"reference_sources", cfg.reference_sources},
        {"enable_web_search", cfg.enable_web_search},
        {"allow_unrestricted_cli_autonomy", cfg.allow_unrestricted_cli_autonomy},
        {"ai_file_read_trust_all", cfg.ai_file_read_trust_all},
    }).dump(2);
}

bool DeserializeEndpointConfigJson(std::string_view json_str, AiEndpointConfig& out_cfg)
{
    json parsed = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        return false;
    }

    const std::string p = ToLowerAscii(parsed.value("provider", "google_gemini"));
    bool              migratedFromLegacyLocal = false;
    if (p == "google_gemini" || p == "gemini")
    {
        out_cfg.provider = AiProviderKind::GoogleGemini;
    }
    else if (p == "antigravity_desktop")
    {
        out_cfg.provider = AiProviderKind::AntigravityDesktop;
    }
    else if (p == "antigravity_local" || p == "antigravity")
    {
        out_cfg.provider        = AiProviderKind::AntigravityDesktop;
        migratedFromLegacyLocal = true;
    }
    else if (p == "codex_cli" || p == "codexcli" || p == "codex" || p == "openai_codex")
    {
        out_cfg.provider = AiProviderKind::CodexCli;
    }
    else if (p == "openai" || p == "openai_compatible")
    {
        out_cfg.provider = AiProviderKind::OpenAiCompatible;
    }
    else if (p == "anthropic" || p == "claude")
    {
        out_cfg.provider = AiProviderKind::AnthropicClaude;
    }
    else
    {
        out_cfg.provider = AiProviderKind::DeepSeek;
    }

    out_cfg.base_url                = parsed.value("base_url", out_cfg.base_url);
    out_cfg.model                   = parsed.value("model", out_cfg.model);
    out_cfg.custom_prompt           = parsed.value("custom_prompt", out_cfg.custom_prompt);
    const std::string rawEff        = parsed.value("reasoning_effort", out_cfg.reasoning_effort);
    out_cfg.reasoning_effort        =
        (out_cfg.provider == AiProviderKind::CodexCli)
            ? NormalizeCodexCliEffort(rawEff, out_cfg.model)
            : NormalizeReasoningEffort(rawEff, out_cfg.model);
    out_cfg.autonomous_mode         = parsed.value("autonomous_mode", true);
    out_cfg.timeout_seconds         = std::clamp(parsed.value("timeout_seconds", 180), 5, 1800);
    out_cfg.max_tool_rounds         = std::clamp(parsed.value("max_tool_rounds", 0), 0, 999);
    if (!parsed.contains("unlimited_rounds_v101") && out_cfg.autonomous_mode &&
        out_cfg.max_tool_rounds == 24)
    {
        out_cfg.max_tool_rounds = 0;
    }
    const bool defaultMcpForProvider =
        (out_cfg.provider == AiProviderKind::AntigravityDesktop ||
         out_cfg.provider == AiProviderKind::CodexCli);
    out_cfg.enable_external_mcp     = parsed.value("enable_external_mcp", defaultMcpForProvider);
    out_cfg.antigravity_desktop_exe  = parsed.value("antigravity_desktop_exe", out_cfg.antigravity_desktop_exe);
    out_cfg.antigravity_cli_exe      = parsed.value("antigravity_cli_exe", out_cfg.antigravity_cli_exe);
    out_cfg.codex_cli_exe            = parsed.value("codex_cli_exe", out_cfg.codex_cli_exe);
    out_cfg.auto_route_by_complexity = parsed.value("auto_route_by_complexity", true);
    out_cfg.agy_complex_model        = parsed.value("agy_complex_model", out_cfg.agy_complex_model);
    if (TrimAscii(out_cfg.agy_complex_model).empty())
    {
        out_cfg.agy_complex_model = "gemini-4-carbon";
    }
    out_cfg.agy_complex_effort = NormalizeAntigravityCliEffort(
        parsed.value("agy_complex_effort", std::string("high")), out_cfg.agy_complex_model);
    if (out_cfg.agy_complex_effort.empty())
    {
        out_cfg.agy_complex_effort = "high";
    }
    out_cfg.agy_simple_model = parsed.value("agy_simple_model", out_cfg.agy_simple_model);
    if (TrimAscii(out_cfg.agy_simple_model).empty())
    {
        out_cfg.agy_simple_model = "gemini-4-hydrogen";
    }
    out_cfg.agy_simple_effort = NormalizeAntigravityCliEffort(
        parsed.value("agy_simple_effort", std::string("low")), out_cfg.agy_simple_model);
    if (out_cfg.agy_simple_effort.empty())
    {
        out_cfg.agy_simple_effort = "low";
    }
    out_cfg.codex_complex_model = parsed.value("codex_complex_model", out_cfg.codex_complex_model);
    if (TrimAscii(out_cfg.codex_complex_model).empty())
    {
        out_cfg.codex_complex_model = "gpt-6.3-astra";
    }
    out_cfg.codex_complex_effort = NormalizeCodexCliEffort(
        parsed.value("codex_complex_effort", std::string("high")), out_cfg.codex_complex_model);
    out_cfg.codex_simple_model = parsed.value("codex_simple_model", out_cfg.codex_simple_model);
    if (TrimAscii(out_cfg.codex_simple_model).empty())
    {
        out_cfg.codex_simple_model = "gpt-6.2-sol";
    }
    out_cfg.codex_simple_effort = NormalizeCodexCliEffort(
        parsed.value("codex_simple_effort", std::string("low")), out_cfg.codex_simple_model);
    out_cfg.direct_complex_model = parsed.value("direct_complex_model", out_cfg.direct_complex_model);
    if (TrimAscii(out_cfg.direct_complex_model).empty())
    {
        out_cfg.direct_complex_model = "gemini-4-carbon";
    }
    out_cfg.direct_complex_effort = NormalizeReasoningEffort(
        parsed.value("direct_complex_effort", std::string("high")), out_cfg.direct_complex_model);
    out_cfg.direct_simple_model = parsed.value("direct_simple_model", out_cfg.direct_simple_model);
    if (TrimAscii(out_cfg.direct_simple_model).empty())
    {
        out_cfg.direct_simple_model = "gemini-4-hydrogen";
    }
    out_cfg.direct_simple_effort = NormalizeReasoningEffort(
        parsed.value("direct_simple_effort", std::string("low")), out_cfg.direct_simple_model);
    out_cfg.enable_web_search = parsed.value("enable_web_search", true);
    {
        const auto it = parsed.find("allow_unrestricted_cli_autonomy");
        out_cfg.allow_unrestricted_cli_autonomy = (it != parsed.end() && it->is_boolean()) ? it->get<bool>() : false;
        const auto itTrust = parsed.find("ai_file_read_trust_all");
        out_cfg.ai_file_read_trust_all = (itTrust != parsed.end() && itTrust->is_boolean()) ? itTrust->get<bool>() : false;
    }
    out_cfg.reference_sources.clear();
    if (parsed.contains("reference_sources") && parsed["reference_sources"].is_array())
    {
        for (const auto& item : parsed["reference_sources"])
        {
            if (!item.is_string())
            {
                continue;
            }
            const std::string src = TrimAscii(item.get<std::string>());
            if (!src.empty() &&
                std::find(out_cfg.reference_sources.begin(), out_cfg.reference_sources.end(), src) ==
                    out_cfg.reference_sources.end())
            {
                out_cfg.reference_sources.push_back(src);
            }
        }
    }

    if (out_cfg.provider == AiProviderKind::AntigravityDesktop)
    {
        if (migratedFromLegacyLocal || out_cfg.base_url == "antigravity://local" || out_cfg.base_url.empty())
        {
            out_cfg.base_url = "antigravity://desktop";
        }
        const std::string lowerModel = ToLowerAscii(TrimAscii(out_cfg.model));
        if (out_cfg.model.empty() || lowerModel == "antigravity-desktop")
        {
            out_cfg.model = "auto";
        }
    }
    else if (out_cfg.provider == AiProviderKind::CodexCli)
    {
        if (out_cfg.base_url.empty())
        {
            out_cfg.base_url = "codex://cli";
        }
        if (out_cfg.model.empty())
        {
            out_cfg.model = "auto";
        }
    }
    return true;
}

namespace
{

std::filesystem::path ResolveAiModelsCachePath()
{
#ifdef _WIN32
    if (const wchar_t* appData = _wgetenv(L"APPDATA"); appData && *appData)
    {
        return std::filesystem::path(appData) / "LixteenEDA" / "ai_models_cache.json";
    }
    if (const wchar_t* localApp = _wgetenv(L"LOCALAPPDATA"); localApp && *localApp)
    {
        return std::filesystem::path(localApp) / "LixteenEDA" / "ai_models_cache.json";
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        return std::filesystem::path(home) / "Library" / "Caches" / "LixteenEDA" /
               "ai_models_cache.json";
    }
#else
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
    {
        return std::filesystem::path(xdg) / "LixteenEDA" / "ai_models_cache.json";
    }
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        return std::filesystem::path(home) / ".cache" / "LixteenEDA" / "ai_models_cache.json";
    }
#endif
    std::error_code ec;
    return std::filesystem::temp_directory_path(ec) / "lixteen_eda_ai_models_cache.json";
}

std::string ProviderStorageKey(AiProviderKind p)
{
    switch (p)
    {
        case AiProviderKind::GoogleGemini:       return "google_gemini";
        case AiProviderKind::AntigravityDesktop: return "antigravity_desktop";
        case AiProviderKind::CodexCli:           return "codex_cli";
        case AiProviderKind::DeepSeek:           return "deepseek";
        case AiProviderKind::OpenAiCompatible:   return "openai";
        case AiProviderKind::AnthropicClaude:    return "anthropic";
    }
    return "openai";
}

std::string NormalizeCacheBucketKey(AiProviderKind p, std::string_view base_url)
{
    std::string b = ToLowerAscii(TrimAscii(base_url));
    while (!b.empty() && b.back() == '/')
    {
        b.pop_back();
    }
    return ProviderStorageKey(p) + "|" + b;
}

bool ShouldSkipNonChatModelId(std::string_view id)
{
    const std::string low = ToLowerAscii(TrimAscii(id));
    if (low.empty())
    {
        return true;
    }
    static constexpr const char* kSkipSubs[] = {
        "embedding", "whisper", "tts", "dall-e", "moderation",
        "babbage", "davinci-002", "imagen", "veo-", "aqa",
        "gpt-image", "audio-preview", "transcribe", "search-preview"
    };
    for (const char* sub : kSkipSubs)
    {
        if (low.find(sub) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

std::string BuildModelsDiscoveryUrl(const AiEndpointConfig& cfg)
{
    std::string url = TrimAscii(cfg.base_url);
    while (!url.empty() && url.back() == '/')
    {
        url.pop_back();
    }
    if (url.empty())
    {
        if (cfg.provider == AiProviderKind::GoogleGemini)
        {
            return "https://generativelanguage.googleapis.com/v1beta/models";
        }
        if (cfg.provider == AiProviderKind::DeepSeek)
        {
            return "https://api.deepseek.com/v1/models";
        }
        if (cfg.provider == AiProviderKind::AnthropicClaude)
        {
            return "https://api.anthropic.com/v1/models";
        }
        if (cfg.provider == AiProviderKind::OpenAiCompatible)
        {
            return "https://api.openai.com/v1/models";
        }
        return {};
    }

    auto stripSuffix = [&](std::string_view suf) {
        if (url.size() >= suf.size() &&
            ToLowerAscii(url.substr(url.size() - suf.size())) == suf)
        {
            url.erase(url.size() - suf.size());
        }
    };
    stripSuffix("/chat/completions");
    stripSuffix("/messages");
    stripSuffix("/models");
    while (!url.empty() && url.back() == '/')
    {
        url.pop_back();
    }

    if (cfg.provider == AiProviderKind::GoogleGemini)
    {
        const std::string low = ToLowerAscii(url);
        if (low.find("generativelanguage.googleapis.com") != std::string::npos)
        {
            stripSuffix("/openai");
            while (!url.empty() && url.back() == '/')
            {
                url.pop_back();
            }
            if (ToLowerAscii(url).rfind("/v1beta") == std::string::npos &&
                ToLowerAscii(url).rfind("/v1") == std::string::npos)
            {
                url += "/v1beta";
            }
        }
    }
    return url + "/models";
}

}  // namespace

ProviderModelDiscoveryResult FetchProviderModels(
    const AiEndpointConfig&  cfg,
    std::string_view         api_key,
    const AiHttpTransport&   transport,
    const std::atomic<bool>* cancel_flag,
    int                      timeout_seconds)
{
    ProviderModelDiscoveryResult res;
    if (cfg.provider == AiProviderKind::AntigravityDesktop ||
        cfg.provider == AiProviderKind::CodexCli)
    {
        res.models = DiscoverLocalCliModels(cfg.provider);
        res.ok     = !res.models.empty();
        return res;
    }

    const std::string key = TrimAscii(api_key);
    if (key.empty())
    {
        res.error_message = "请先配置或输入有效的 API Key，再在线刷新可用模型列表。";
        return res;
    }

    std::string modelsUrl = BuildModelsDiscoveryUrl(cfg);
    if (modelsUrl.empty())
    {
        res.error_message = "AI Base URL 不能为空。";
        return res;
    }

    AiHttpRequest req;
    req.method          = "GET";
    req.timeout_seconds = std::clamp(timeout_seconds, 5, 60);
    req.headers.push_back({"Accept", "application/json"});

    const bool isGoogleDirect =
        (cfg.provider == AiProviderKind::GoogleGemini &&
         ToLowerAscii(modelsUrl).find("generativelanguage.googleapis.com") != std::string::npos);
    if (isGoogleDirect)
    {
        req.url = modelsUrl;
        req.headers.push_back({"x-goog-api-key", key});
    }
    else if (cfg.provider == AiProviderKind::AnthropicClaude)
    {
        req.url = modelsUrl;
        req.headers.push_back({"x-api-key", key});
        req.headers.push_back({"anthropic-version", "2023-06-01"});
    }
    else
    {
        req.url = modelsUrl;
        req.headers.push_back({"Authorization", "Bearer " + key});
    }

    const AiHttpTransport activeTransport =
        transport ? transport : AiHttpTransport(DefaultWinHttpTransport);
    const AiHttpResponse resp = activeTransport(req, cancel_flag);
    res.http_status           = resp.status_code;
    if (resp.cancelled)
    {
        res.error_message = "已取消刷新模型列表。";
        return res;
    }
    if (!resp.transport_ok)
    {
        res.error_message = "连接模型接口失败: " + resp.error_message;
        return res;
    }
    if (resp.status_code < 200 || resp.status_code >= 300)
    {
        res.error_message = "模型列表接口返回 HTTP " + std::to_string(resp.status_code) +
                            (resp.body.empty() ? std::string{} : (": " + resp.body.substr(0, 220)));
        return res;
    }

    const json parsed = json::parse(resp.body.begin(), resp.body.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        res.error_message = "模型列表响应不是有效的 JSON。";
        return res;
    }

    std::unordered_map<std::string, bool> seen;
    auto pushModel = [&](std::string id, std::string disp) {
        id = TrimAscii(id);
        if (id.empty() || ShouldSkipNonChatModelId(id))
        {
            return;
        }
        if (seen.emplace(ToLowerAscii(id), true).second)
        {
            disp = TrimAscii(disp);
            res.models.push_back({std::move(id), disp});
        }
    };

    if (parsed.contains("data") && parsed["data"].is_array())
    {
        for (const auto& item : parsed["data"])
        {
            if (!item.is_object())
            {
                continue;
            }
            const std::string id   = item.value("id", "");
            const std::string disp = item.value("display_name", item.value("name", ""));
            pushModel(id, disp);
        }
    }
    if (parsed.contains("models") && parsed["models"].is_array())
    {
        for (const auto& item : parsed["models"])
        {
            if (!item.is_object())
            {
                continue;
            }
            if (item.contains("supportedGenerationMethods") &&
                item["supportedGenerationMethods"].is_array())
            {
                bool supportsGen = false;
                for (const auto& m : item["supportedGenerationMethods"])
                {
                    if (m.is_string() && m.get<std::string>() == "generateContent")
                    {
                        supportsGen = true;
                        break;
                    }
                }
                if (!supportsGen)
                {
                    continue;
                }
            }
            std::string rawName = item.value("name", item.value("id", ""));
            if (rawName.rfind("models/", 0) == 0)
            {
                rawName.erase(0, 7);
            }
            const std::string disp = item.value("displayName", item.value("display_name", ""));
            pushModel(rawName, disp);
        }
    }

    if (res.models.empty())
    {
        res.error_message = "接口未返回可用对话/推理模型。";
        return res;
    }

    std::sort(res.models.begin(), res.models.end(),
              [](const DiscoveredModelInfo& a, const DiscoveredModelInfo& b) {
                  return ToLowerAscii(a.id) < ToLowerAscii(b.id);
              });
    res.ok = true;
    return res;
}

std::vector<DiscoveredModelInfo> LoadCachedProviderModels(
    AiProviderKind   provider,
    std::string_view base_url)
{
    std::vector<DiscoveredModelInfo> out;
    const std::filesystem::path cachePath = ResolveAiModelsCachePath();
    std::error_code ec;
    if (!std::filesystem::exists(cachePath, ec) || ec)
    {
        return out;
    }
    std::ifstream ifs(cachePath, std::ios::binary);
    if (!ifs)
    {
        return out;
    }
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    const json root = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object())
    {
        return out;
    }

    const std::string exactKey = NormalizeCacheBucketKey(provider, base_url);
    const std::string provPrefix = ProviderStorageKey(provider) + "|";
    const json* bucket = nullptr;
    if (root.contains(exactKey) && root[exactKey].is_object())
    {
        bucket = &root[exactKey];
    }
    else if (TrimAscii(base_url).empty())
    {
        for (auto it = root.begin(); it != root.end(); ++it)
        {
            if (it.key().rfind(provPrefix, 0) == 0 && it.value().is_object())
            {
                bucket = &it.value();
                break;
            }
        }
    }
    if (!bucket || !bucket->contains("models") || !(*bucket)["models"].is_array())
    {
        return out;
    }
    for (const auto& m : (*bucket)["models"])
    {
        if (!m.is_object())
        {
            continue;
        }
        const std::string id = TrimAscii(m.value("id", ""));
        if (!id.empty())
        {
            out.push_back({id, m.value("display_name", "")});
        }
    }
    return out;
}

void SaveCachedProviderModels(
    AiProviderKind                           provider,
    std::string_view                         base_url,
    const std::vector<DiscoveredModelInfo>&  models)
{
    if (models.empty())
    {
        return;
    }
    const std::filesystem::path cachePath = ResolveAiModelsCachePath();
    std::error_code ec;
    std::filesystem::create_directories(cachePath.parent_path(), ec);

    json root = json::object();
    if (std::filesystem::exists(cachePath, ec) && !ec)
    {
        std::ifstream ifs(cachePath, std::ios::binary);
        if (ifs)
        {
            std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            json old = json::parse(raw.begin(), raw.end(), nullptr, false);
            if (!old.is_discarded() && old.is_object())
            {
                root = std::move(old);
            }
        }
    }

    json arr = json::array();
    for (const auto& m : models)
    {
        if (!TrimAscii(m.id).empty())
        {
            arr.push_back({{"id", m.id}, {"display_name", m.display_name}});
        }
    }
    const std::string key = NormalizeCacheBucketKey(provider, base_url);
    root[key] = {{"models", arr}};

    std::ofstream ofs(cachePath, std::ios::binary | std::ios::trunc);
    if (ofs)
    {
        ofs << root.dump(2);
    }
}

std::vector<DiscoveredModelInfo> DiscoverLocalCliModels(AiProviderKind provider)
{
    std::vector<DiscoveredModelInfo> out;
    std::unordered_map<std::string, bool> seen;
    auto addUnique = [&](std::string              id,
                         std::string              disp = {},
                         std::vector<std::string> efforts = {},
                         std::string              defEffort = {},
                         int                      priority = 1000) {
        id = TrimAscii(id);
        if (id.empty() || ShouldSkipNonChatModelId(id))
        {
            return;
        }
        if (seen.emplace(ToLowerAscii(id), true).second)
        {
            DiscoveredModelInfo info;
            info.id                = std::move(id);
            info.display_name      = std::move(disp);
            info.supported_efforts = std::move(efforts);
            info.default_effort    = std::move(defEffort);
            info.priority          = priority;
            out.push_back(std::move(info));
        }
    };

    if (provider == AiProviderKind::CodexCli)
    {
        std::size_t liveCacheCount = 0;
        std::filesystem::path codexDir;
#ifdef _WIN32
        if (const wchar_t* codexHome = _wgetenv(L"CODEX_HOME"); codexHome && *codexHome)
        {
            codexDir = std::filesystem::path(codexHome);
        }
        else if (const wchar_t* userProf = _wgetenv(L"USERPROFILE"); userProf && *userProf)
        {
            codexDir = std::filesystem::path(userProf) / ".codex";
        }
#else
        if (const char* codexHome = std::getenv("CODEX_HOME"); codexHome && *codexHome)
        {
            codexDir = PathFromUtf8(codexHome);
        }
        else if (const char* home = std::getenv("HOME"); home && *home)
        {
            codexDir = PathFromUtf8(home) / ".codex";
        }
#endif
        if (!codexDir.empty())
        {
            std::error_code ec;
            const std::filesystem::path cacheFile = codexDir / "models_cache.json";
            if (std::filesystem::exists(cacheFile, ec) && !ec)
            {
                const auto ftime = std::filesystem::last_write_time(cacheFile, ec);
                const auto fsize = std::filesystem::file_size(cacheFile, ec);

                struct CodexModelsCacheState
                {
                    std::mutex                                mutex;
                    std::filesystem::path                     path;
                    std::filesystem::file_time_type           mtime{};
                    std::uintmax_t                            size = 0;
                    bool                                      valid = false;
                    std::vector<DiscoveredModelInfo>          models;
                };
                static CodexModelsCacheState s_codexCache;

                std::vector<DiscoveredModelInfo> parsedCache;
                bool                             cacheHit = false;
                {
                    std::lock_guard<std::mutex> lk(s_codexCache.mutex);
                    if (s_codexCache.valid && !ec &&
                        s_codexCache.path == cacheFile &&
                        s_codexCache.mtime == ftime &&
                        s_codexCache.size == fsize)
                    {
                        parsedCache = s_codexCache.models;
                        cacheHit    = true;
                    }
                }

                if (!cacheHit)
                {
                    auto jsonStr = [](const json& obj, const char* k) -> std::string {
                        const auto it = obj.find(k);
                        return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::string{};
                    };
                    auto jsonInt = [](const json& obj, const char* k, int defVal) -> int {
                        const auto it = obj.find(k);
                        return (it != obj.end() && it->is_number_integer()) ? it->get<int>() : defVal;
                    };

                    try
                    {
                        std::ifstream ifs(cacheFile, std::ios::binary);
                        if (ifs)
                        {
                            std::string raw((std::istreambuf_iterator<char>(ifs)),
                                            std::istreambuf_iterator<char>());
                            const json cj = json::parse(raw.begin(), raw.end(), nullptr, false);
                            auto readArr = [&](const json& arr) {
                                for (const auto& it : arr)
                                {
                                    if (it.is_string())
                                    {
                                        DiscoveredModelInfo info;
                                        info.id = TrimAscii(it.get<std::string>());
                                        if (!info.id.empty())
                                        {
                                            parsedCache.push_back(std::move(info));
                                        }
                                    }
                                    else if (it.is_object())
                                    {
                                        const std::string vis = ToLowerAscii(TrimAscii(jsonStr(it, "visibility")));
                                        if (vis == "hide" || vis == "hidden")
                                        {
                                            continue;
                                        }
                                        DiscoveredModelInfo info;
                                        std::string idRaw = jsonStr(it, "slug");
                                        if (idRaw.empty()) idRaw = jsonStr(it, "id");
                                        if (idRaw.empty()) idRaw = jsonStr(it, "model");
                                        info.id = TrimAscii(idRaw);
                                        if (info.id.empty())
                                        {
                                            continue;
                                        }
                                        std::string dispRaw = jsonStr(it, "display_name");
                                        if (dispRaw.empty()) dispRaw = jsonStr(it, "title");
                                        info.display_name   = TrimAscii(dispRaw);
                                        info.default_effort = ToLowerAscii(TrimAscii(jsonStr(it, "default_reasoning_level")));
                                        info.priority       = jsonInt(it, "priority", 1000);

                                        const auto levelsIt = it.find("supported_reasoning_levels");
                                        if (levelsIt != it.end() && levelsIt->is_array())
                                        {
                                            for (const auto& lv : *levelsIt)
                                            {
                                                std::string eff;
                                                if (lv.is_string())
                                                {
                                                    eff = ToLowerAscii(TrimAscii(lv.get<std::string>()));
                                                }
                                                else if (lv.is_object())
                                                {
                                                    std::string eRaw = jsonStr(lv, "effort");
                                                    if (eRaw.empty()) eRaw = jsonStr(lv, "level");
                                                    eff = ToLowerAscii(TrimAscii(eRaw));
                                                }
                                                if (!eff.empty() &&
                                                    std::find(info.supported_efforts.begin(),
                                                              info.supported_efforts.end(),
                                                              eff) == info.supported_efforts.end())
                                                {
                                                    info.supported_efforts.push_back(std::move(eff));
                                                }
                                            }
                                        }
                                        parsedCache.push_back(std::move(info));
                                    }
                                }
                            };
                            if (cj.is_object())
                            {
                                const auto mIt = cj.find("models");
                                if (mIt != cj.end() && mIt->is_array()) readArr(*mIt);
                                const auto dIt = cj.find("data");
                                if (dIt != cj.end() && dIt->is_array()) readArr(*dIt);
                            }
                            else if (cj.is_array())
                            {
                                readArr(cj);
                            }
                            std::stable_sort(parsedCache.begin(), parsedCache.end(),
                                             [](const DiscoveredModelInfo& a, const DiscoveredModelInfo& b) {
                                                 return a.priority < b.priority;
                                             });
                        }
                    }
                    catch (...)
                    {
                        parsedCache.clear();
                    }

                    if (!ec)
                    {
                        std::lock_guard<std::mutex> lk(s_codexCache.mutex);
                        s_codexCache.path   = cacheFile;
                        s_codexCache.mtime  = ftime;
                        s_codexCache.size   = fsize;
                        s_codexCache.models = parsedCache;
                        s_codexCache.valid  = true;
                    }
                }

                for (auto& info : parsedCache)
                {
                    const std::size_t before = out.size();
                    addUnique(std::move(info.id), std::move(info.display_name),
                              std::move(info.supported_efforts), std::move(info.default_effort),
                              info.priority);
                    if (out.size() > before)
                    {
                        ++liveCacheCount;
                    }
                }
            }
            const std::filesystem::path cfgToml = codexDir / "config.toml";
            if (std::filesystem::exists(cfgToml, ec) && !ec)
            {
                std::ifstream ifs(cfgToml, std::ios::binary);
                std::string line;
                while (std::getline(ifs, line))
                {
                    const std::string t = TrimAscii(line);
                    if (t.rfind("model", 0) == 0 && t.find('=') != std::string::npos)
                    {
                        const auto eq = t.find('=');
                        const std::string k = TrimAscii(std::string_view(t).substr(0, eq));
                        if (k == "model")
                        {
                            std::string v = TrimAscii(std::string_view(t).substr(eq + 1));
                            if (v.size() >= 2 && (v.front() == '"' || v.front() == '\''))
                            {
                                v = v.substr(1, v.size() - 2);
                            }
                            addUnique(v);
                        }
                    }
                }
            }
        }
        if (liveCacheCount == 0)
        {
            addUnique("gpt-6.3-astra", "GPT-6.3-Astra",
                      {"low", "medium", "high", "xhigh", "max", "ultra", "persistent"}, "low", 1);
            addUnique("gpt-6.2-astra", "GPT-6.2-Astra",
                      {"low", "medium", "high", "xhigh", "max", "ultra"}, "low", 2);
            addUnique("gpt-6.2-sol", "GPT-6.2-Sol",
                      {"low", "medium", "high", "xhigh", "max", "ultra"}, "low", 3);
            addUnique("gpt-6.1-terra", "GPT-6.1 Terra",
                      {"low", "medium", "high", "xhigh", "max", "ultra"}, "low", 5);
            addUnique("gpt-6-luna", "GPT-6-Luna",
                      {"low", "medium", "high", "xhigh", "max"}, "medium", 9);
        }
    }
    else if (provider == AiProviderKind::AntigravityDesktop)
    {
        addUnique("gemini-4-carbon", "Pro/Ultra · 旗舰深度 (Gemini 4 Carbon)");
        addUnique("gemini-4-neon", "Pro/Ultra · 均衡高速 (Gemini 4 Neon)");
        addUnique("gemini-4-hydrogen", "免费/Plus · 极速秒回 (Gemini 4 Hydrogen)");
        addUnique("orchestrator-neon", "Pro/Ultra · 双模协同 (Orchestrator)");
        addUnique("claude-sonnet-5-5", "Pro/Ultra · Claude 5.5");
        addUnique("gemini-4-argon", "Enterprise · 前沿专享 (Gemini 4 Argon)");
    }

    for (const auto& cached : LoadCachedProviderModels(provider))
    {
        addUnique(cached.id, cached.display_name);
    }
    return out;
}

AiReviewScope DetectPromptReviewScope(
    std::string_view user_prompt,
    bool             has_schematic,
    bool             pcb_empty,
    bool             pcb_unrouted)
{
    const std::string low = ToLowerAscii(TrimAscii(user_prompt));
    auto hasAny = [&](std::initializer_list<const char*> needles) {
        for (const char* n : needles)
        {
            if (low.find(n) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    };

    const bool mentionsSch =
        hasAny({"原理图", "线路图", "电路图", "schematic", "erc"});
    const bool mentionsPcb =
        hasAny({"pcb", "布局", "布线", "走线", "铜皮", "覆铜", "焊盘", "过孔", "叠层", "drc", "gerber", "dfm"});
    const bool mentionsAll =
        hasAny({"全部图纸", "全项", "原理图和pcb", "原理图与pcb", "原理图+pcb"});

    if (mentionsAll)
    {
        return AiReviewScope::FullProject;
    }
    if (mentionsSch && !mentionsPcb)
    {
        return AiReviewScope::SchematicOnly;
    }
    if (mentionsPcb && !mentionsSch)
    {
        return AiReviewScope::PcbOnly;
    }
    if (has_schematic && (pcb_empty || pcb_unrouted))
    {
        return AiReviewScope::SchematicOnly;
    }
    return AiReviewScope::FullProject;
}

AiReviewScope ResolveEffectiveReviewScope(
    AiReviewScope                 requested_scope,
    const DesignEvidenceSnapshot& snap)
{
    if (requested_scope == AiReviewScope::SchematicOnly ||
        requested_scope == AiReviewScope::PcbOnly ||
        requested_scope == AiReviewScope::FullProject)
    {
        return requested_scope;
    }

    const bool hasSch   = snap.schematic_present || !snap.sch_symbols.empty() || !snap.sch_nets.empty();
    const bool hasPcb   = snap.pcb_present || !snap.pcb_footprints.empty() || !snap.pcb_nets.empty();
    const bool pcbEmpty = !hasPcb || snap.pcb_footprints.empty();
    int        routedTracks = 0;
    int        zoneCount    = 0;
    for (const auto& pn : snap.pcb_nets)
    {
        routedTracks += pn.track_segment_count;
        zoneCount += pn.zone_count;
    }
    const bool pcbUnrouted = (routedTracks == 0 && zoneCount == 0);
    if (hasSch && (pcbEmpty || pcbUnrouted))
    {
        return AiReviewScope::SchematicOnly;
    }
    return AiReviewScope::FullProject;
}

std::string_view ReviewScopeBannerTextZh(AiReviewScope effective_scope) noexcept
{
    switch (effective_scope)
    {
        case AiReviewScope::SchematicOnly: return "AI 正在审查原理图...";
        case AiReviewScope::PcbOnly:       return "AI 正在审查 PCB...";
        case AiReviewScope::AutoStage:
        case AiReviewScope::FullProject:
        default:                           return "AI 正在深度审查原理图与 PCB...";
    }
}

std::string_view ReviewScopeShortLabelZh(AiReviewScope scope) noexcept
{
    switch (scope)
    {
        case AiReviewScope::AutoStage:     return "范围: 自动";
        case AiReviewScope::SchematicOnly: return "仅原理图";
        case AiReviewScope::PcbOnly:       return "仅 PCB";
        case AiReviewScope::FullProject:   return "原理图+PCB";
    }
    return "范围: 自动";
}

std::string ResolveEndpointUrl(const AiEndpointConfig& cfg)
{
    std::string url = TrimAscii(cfg.base_url);
    while (!url.empty() && url.back() == '/')
    {
        url.pop_back();
    }

    if (cfg.provider == AiProviderKind::CodexCli)
    {
        return "codex://cli";
    }
    if (cfg.provider == AiProviderKind::AntigravityDesktop)
    {
        if (url.empty() || ToLowerAscii(url).rfind("antigravity://", 0) == 0)
        {
            return "antigravity://desktop";
        }
        const std::string suffix = "/chat/completions";
        if (url.size() >= suffix.size() &&
            ToLowerAscii(url.substr(url.size() - suffix.size())) == suffix)
        {
            return url;
        }
        return url + suffix;
    }

    if (url.empty())
    {
        return {};
    }

    if (cfg.provider == AiProviderKind::GoogleGemini)
    {
        if (ToLowerAscii(url) == "https://generativelanguage.googleapis.com/v1beta")
        {
            return "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions";
        }
        const std::string suffix = "/chat/completions";
        if (url.size() >= suffix.size() &&
            ToLowerAscii(url.substr(url.size() - suffix.size())) == suffix)
        {
            return url;
        }
        return url + suffix;
    }

    const std::string suffix = (cfg.provider == AiProviderKind::AnthropicClaude)
                                   ? "/messages"
                                   : "/chat/completions";
    if (url.size() >= suffix.size() &&
        ToLowerAscii(url.substr(url.size() - suffix.size())) == suffix)
    {
        return url;
    }
    return url + suffix;
}

std::string BuildSystemPromptText(
    const AiEndpointConfig& cfg,
    AiReviewScope           review_scope)
{
    const ReviewPromptBundle promptPack = LoadReviewPromptBundle();

    std::string prompt;
    prompt += "你是 Lixteen EDA 2.0 内置资深硬件设计审查工程师。\n";
    prompt += "当前遵循规范: " + std::string(kReviewSpecId) + " v" + std::string(kReviewSpecVersion) +
              " | 审查提示词库: v" + promptPack.version + " (" + promptPack.source_label + ")。\n";
    if (review_scope == AiReviewScope::SchematicOnly)
    {
        prompt += "【本次审查范围锁定：仅审查原理图（Schematic Only）】\n";
        prompt += "- 用户仅要求审查原理图或当前 PCB 尚未开始/尚未布线。只分析原理图器件、电气连接、电源/去耦、保护器件、时钟/接口上拉、封装合理性与 ERC。\n";
        prompt += "- 严禁调用 query_pcb_layout_and_dfm，严禁检查或抱怨 PCB 布局、走线、覆铜、丝印或 DRC 问题；\n";
        prompt += "- rule_coverage 中所有纯 PCB 项直接标注 status=\"not_applicable\"，note 填 \"本次仅审查原理图\"。\n";
    }
    else if (review_scope == AiReviewScope::PcbOnly)
    {
        prompt += "【本次审查范围锁定：仅审查 PCB（PCB Only）】\n";
        prompt += "- 本次重点审查 PCB 封装合法性、原理图-PCB 一致性、板框碰撞、连接器朝向、去耦焊盘距离与极性、开关热环路、差分对等长、载流与过孔瓶颈、DRC 与 DFM；纯原理图选型项未涉及时可标注 \"not_applicable\"。\n";
    }
    prompt += "核心工具与输出铁律:\n";
    prompt += "1. 只能基于本次 KiCad 内存提取工具与手册工具返回的真实事实作答，禁止臆造参数、料号、引脚定义或未执行验证的结果。\n";
    prompt += "2. 不可自动改网、不可自动合并相似网络（如 VCC5V_IN/VCC5V_OUT、DP/DM、TX/RX 属于合理功能对，必须结合拓扑判断）。\n";
    if (review_scope == AiReviewScope::SchematicOnly)
    {
        prompt += "3. 先按流程分阶段调用只读工具（get_design_overview -> query_similar_nets_and_parity -> query_net_topology -> "
                  "query_component_details -> compute_hardware_formula），大工程必须使用 offset/limit 分页遍历，不能只看首样本。\n";
    }
    else
    {
        prompt += "3. 先按流程分阶段调用只读工具（get_design_overview -> query_similar_nets_and_parity -> query_net_topology -> "
                  "query_component_details -> query_pcb_layout_and_dfm -> compute_hardware_formula），大工程必须使用 offset/limit 分页遍历，不能只看首样本。\n";
    }
    prompt += "4. 涉及反馈分压、LDO 功耗与结温、I2C 上拉区间、晶体负载电容 CL 时，必须调用 compute_hardware_formula 获取精确计算值。\n";
    prompt += "5. 最终回复必须是单一 JSON 对象，包含 overview_summary、findings[]、rule_coverage[]：\n";
    prompt += "   - findings 每项包含 id, rule_id, severity(error|warning|unconnected|info), confidence(high|medium|low), "
              "title, summary, evidence, suggestion, jump_target{document(schematic|pcb), item_uuid, ref_des, pin_number, net_name, x_mm, y_mm}。\n";
    prompt += "   - rule_coverage 必须逐一列出以下 22 个规范编号的覆盖状态(reviewed|suspected|insufficient_evidence|not_applicable)与说明:\n";

    for (const auto& rule : Canonical22ReviewRules())
    {
        prompt += "     * ";
        prompt += rule.id;
        prompt += " (";
        prompt += rule.title;
        prompt += "): ";
        prompt += rule.focus;
        prompt += "\n";
    }

    prompt += "\n";
    prompt += BuildScopedReviewPromptBlock(review_scope, promptPack, false);

    if (!cfg.reference_sources.empty())
    {
        prompt += "\n【用户配置的参考资料文件夹/手册/网址（审图必查：支持 recursive=true 与 keyword 关键词搜章节）】:\n";
        for (const auto& src : cfg.reference_sources)
        {
            if (!TrimAscii(src).empty())
            {
                prompt += "- " + TrimAscii(src) + "\n";
            }
        }
    }
    if (const auto trustedRoots = lixteen::workspace::ListAiReadableTrustedRoots();
        !trustedRoots.empty())
    {
        prompt += "\n【用户授权的可信服务器/Git 目录与内网文档（可用 read_reference_material(recursive=true, keyword=...) 查阅）】:\n";
        for (const auto& tr : trustedRoots)
        {
            prompt += "- " + tr + "\n";
        }
    }
    if (cfg.enable_web_search)
    {
        prompt += "- 联网原厂手册查询已开启：对参考文件夹未覆盖的关键器件，务必查看 component_datasheets 链接或调用 web_search_datasheet + fetch_webpage_text 核对原厂引脚、Abs Max、Vref 与 Layout Guidelines。\n";
    }
    if (!TrimAscii(cfg.custom_prompt).empty())
    {
        prompt += "\n用户补充工况与审查重点:\n";
        prompt += cfg.custom_prompt;
        prompt += "\n";
    }
    return prompt;
}

std::string ExtractJsonObjectFromModelText(std::string_view text)
{
    std::string cleaned(text);

    // Strip optional <think>...</think> blocks emitted by reasoning models.
    while (true)
    {
        const std::size_t open = cleaned.find("<think>");
        if (open == std::string::npos)
        {
            break;
        }
        const std::size_t close = cleaned.find("</think>", open);
        if (close == std::string::npos)
        {
            cleaned.erase(open);
            break;
        }
        cleaned.erase(open, (close + 8) - open);
    }

    // Prefer content inside a fenced markdown block if present.
    const std::size_t fence = cleaned.find("```");
    if (fence != std::string::npos)
    {
        std::size_t content_start = cleaned.find('\n', fence);
        if (content_start != std::string::npos)
        {
            ++content_start;
            const std::size_t fence_end = cleaned.find("```", content_start);
            if (fence_end != std::string::npos && fence_end > content_start)
            {
                const std::string inside = cleaned.substr(content_start, fence_end - content_start);
                if (inside.find('{') != std::string::npos)
                {
                    cleaned = inside;
                }
            }
        }
    }

    const std::size_t first_brace = cleaned.find('{');
    if (first_brace == std::string::npos)
    {
        return {};
    }

    bool        in_string = false;
    bool        escaped   = false;
    int         depth     = 0;
    std::size_t end_pos   = std::string::npos;

    for (std::size_t i = first_brace; i < cleaned.size(); ++i)
    {
        const char ch = cleaned[i];
        if (escaped)
        {
            escaped = false;
            continue;
        }
        if (in_string)
        {
            if (ch == '\\')
            {
                escaped = true;
            }
            else if (ch == '"')
            {
                in_string = false;
            }
            continue;
        }
        if (ch == '"')
        {
            in_string = true;
        }
        else if (ch == '{')
        {
            ++depth;
        }
        else if (ch == '}')
        {
            --depth;
            if (depth == 0)
            {
                end_pos = i;
                break;
            }
        }
    }

    if (end_pos != std::string::npos && end_pos >= first_brace)
    {
        return cleaned.substr(first_brace, end_pos - first_brace + 1);
    }
    return cleaned.substr(first_brace);
}

lixteen::workbench::FocusTarget ResolveFindingFocusTarget(
    const DesignEvidenceSnapshot& snap,
    CanvasJumpTarget& jump_target)
{
    lixteen::workbench::FocusTarget target;

    // Infer PCB when item_uuid directly belongs to a PCB footprint or track/net.
    bool uuid_is_pcb = false;
    bool uuid_is_sch = false;
    if (!jump_target.item_uuid.empty())
    {
        for (const auto& fp : snap.pcb_footprints)
        {
            if (fp.uuid == jump_target.item_uuid)
            {
                uuid_is_pcb = true;
                break;
            }
            for (const auto& pad : fp.pads)
            {
                if (pad.uuid == jump_target.item_uuid)
                {
                    uuid_is_pcb = true;
                    break;
                }
            }
            if (uuid_is_pcb)
            {
                break;
            }
        }
        if (!uuid_is_pcb)
        {
            for (const auto& pnet : snap.pcb_nets)
            {
                if (pnet.sample_item_uuid == jump_target.item_uuid)
                {
                    uuid_is_pcb = true;
                    break;
                }
            }
        }
        if (!uuid_is_pcb)
        {
            for (const auto& sym : snap.sch_symbols)
            {
                if (sym.uuid == jump_target.item_uuid)
                {
                    uuid_is_sch = true;
                    break;
                }
            }
        }
    }

    const std::string doc_lower = ToLowerAscii(jump_target.document_path);
    const bool want_pcb = uuid_is_pcb ||
                          (!uuid_is_sch &&
                           (doc_lower.find("pcb") != std::string::npos ||
                            doc_lower.find("kicad_pcb") != std::string::npos));

    target.document = want_pcb ? lixteen::workbench::DocumentKind::Pcb
                               : lixteen::workbench::DocumentKind::Schematic;

    if (want_pcb)
    {
        bool matched = false;
        if (!jump_target.item_uuid.empty())
        {
            for (const auto& fp : snap.pcb_footprints)
            {
                if (fp.uuid == jump_target.item_uuid)
                {
                    target.item_uuid = fp.uuid;
                    target.layer_id  = fp.layer_id;
                    target.pos_x_iu  = fp.pos_x_iu;
                    target.pos_y_iu  = fp.pos_y_iu;
                    if (jump_target.ref_des.empty())
                    {
                        jump_target.ref_des = fp.ref_des;
                    }
                    matched = true;
                    break;
                }
                for (const auto& pad : fp.pads)
                {
                    if (pad.uuid == jump_target.item_uuid)
                    {
                        target.item_uuid = pad.uuid;
                        target.layer_id  = fp.layer_id;
                        target.pos_x_iu  = pad.pos_x_iu;
                        target.pos_y_iu  = pad.pos_y_iu;
                        matched          = true;
                        break;
                    }
                }
                if (matched)
                {
                    break;
                }
            }
            if (!matched)
            {
                for (const auto& pnet : snap.pcb_nets)
                {
                    if (pnet.sample_item_uuid == jump_target.item_uuid)
                    {
                        target.item_uuid = pnet.sample_item_uuid;
                        target.layer_id  = pnet.sample_layer_id;
                        target.pos_x_iu  = pnet.sample_pos_x_iu;
                        target.pos_y_iu  = pnet.sample_pos_y_iu;
                        if (jump_target.net_name.empty())
                        {
                            jump_target.net_name = pnet.net_name;
                        }
                        matched = true;
                        break;
                    }
                }
            }
        }
        if (!matched && !jump_target.ref_des.empty())
        {
            for (const auto& fp : snap.pcb_footprints)
            {
                if (fp.ref_des == jump_target.ref_des)
                {
                    target.item_uuid = fp.uuid;
                    target.layer_id  = fp.layer_id;
                    target.pos_x_iu  = fp.pos_x_iu;
                    target.pos_y_iu  = fp.pos_y_iu;
                    matched          = true;
                    break;
                }
            }
        }
        if (!matched && !jump_target.net_name.empty())
        {
            for (const auto& pnet : snap.pcb_nets)
            {
                if (SameNetNameIgnoringLeadingSlash(pnet.net_name, jump_target.net_name))
                {
                    target.item_uuid = pnet.sample_item_uuid;
                    target.layer_id  = pnet.sample_layer_id;
                    target.pos_x_iu  = pnet.sample_pos_x_iu;
                    target.pos_y_iu  = pnet.sample_pos_y_iu;
                    matched          = true;
                    break;
                }
            }
        }
        if (!matched)
        {
            target.item_uuid = jump_target.item_uuid;
            target.pos_x_iu  = static_cast<std::int64_t>(std::llround(jump_target.x_mm * 1000000.0));
            target.pos_y_iu  = static_cast<std::int64_t>(std::llround(jump_target.y_mm * 1000000.0));
        }
        return target;
    }

    // Schematic resolution
    bool matched = false;
    auto populateFromSym = [&](const SchSymbolEvidence& sym)
    {
        target.item_uuid  = sym.uuid;
        target.sheet_path = sym.sheet_path;
        target.pos_x_iu   = sym.pos_x_iu;
        target.pos_y_iu   = sym.pos_y_iu;
        if (jump_target.ref_des.empty())
        {
            jump_target.ref_des = sym.ref_des;
        }
        if (!jump_target.pin_number.empty())
        {
            for (const auto& pin : sym.pins)
            {
                if (pin.pin_number == jump_target.pin_number)
                {
                    target.pos_x_iu = pin.pos_x_iu;
                    target.pos_y_iu = pin.pos_y_iu;
                    break;
                }
            }
        }
        matched = true;
    };

    if (!jump_target.item_uuid.empty())
    {
        for (const auto& sym : snap.sch_symbols)
        {
            if (sym.uuid == jump_target.item_uuid)
            {
                populateFromSym(sym);
                break;
            }
        }
    }
    if (!matched && !jump_target.ref_des.empty())
    {
        for (const auto& sym : snap.sch_symbols)
        {
            if (sym.ref_des == jump_target.ref_des)
            {
                populateFromSym(sym);
                break;
            }
        }
    }
    if (!matched && !jump_target.net_name.empty())
    {
        for (const auto& net : snap.sch_nets)
        {
            if (SameNetNameIgnoringLeadingSlash(net.net_name, jump_target.net_name) && !net.nodes.empty())
            {
                const auto& node = net.nodes.front();
                target.item_uuid  = node.symbol_uuid;
                target.sheet_path = node.sheet_path;
                target.pos_x_iu   = node.pos_x_iu;
                target.pos_y_iu   = node.pos_y_iu;
                matched           = true;
                break;
            }
        }
    }
    if (!matched)
    {
        target.item_uuid = jump_target.item_uuid;
        target.pos_x_iu  = static_cast<std::int64_t>(std::llround(jump_target.x_mm * 10000.0));
        target.pos_y_iu  = static_cast<std::int64_t>(std::llround(jump_target.y_mm * 10000.0));
    }

    return target;
}

AiHttpResponse DefaultWinHttpTransport(
    const AiHttpRequest& req,
    const std::atomic<bool>* cancel_flag)
{
    AiHttpResponse resp;
#ifndef _WIN32
#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
    if (cancel_flag && cancel_flag->load())
    {
        resp.cancelled     = true;
        resp.error_message = "cancelled";
        return resp;
    }
    if (req.url.empty())
    {
        resp.error_message = "Invalid empty URL";
        return resp;
    }

    auto extractUrlHostLower = [](std::string_view u) -> std::string {
        const std::size_t schemeEnd = u.find("://");
        if (schemeEnd == std::string_view::npos) return {};
        std::size_t authStart = schemeEnd + 3;
        std::size_t authEnd   = u.find_first_of("/?#", authStart);
        std::string_view auth = (authEnd == std::string_view::npos)
                                    ? u.substr(authStart)
                                    : u.substr(authStart, authEnd - authStart);
        if (const std::size_t at = auth.rfind('@'); at != std::string_view::npos)
        {
            auth = auth.substr(at + 1);
        }
        if (!auth.empty() && auth.front() == '[')
        {
            const std::size_t rb = auth.find(']');
            if (rb != std::string_view::npos)
            {
                return ToLowerAscii(auth.substr(1, rb - 1));
            }
        }
        if (const std::size_t colon = auth.rfind(':'); colon != std::string_view::npos)
        {
            auth = auth.substr(0, colon);
        }
        return ToLowerAscii(auth);
    };

    const std::string hostLower = extractUrlHostLower(req.url);
    const bool isLoopbackHost =
        (hostLower == "127.0.0.1" || hostLower == "localhost" || hostLower == "::1");

    if (req.public_internet_only && !req.allow_trusted_internal_hosts)
    {
        std::string ssrfErr;
        if (!IsPublicHttpUrlForAiFetch(req.url, &ssrfErr))
        {
            resp.error_message = ssrfErr.empty() ? "Blocked by SSRF policy" : ssrfErr;
            return resp;
        }
    }

    bool hasCredentialHeader = false;
    for (const auto& [k, v] : req.headers)
    {
        auto hasCtl = [](std::string_view s) {
            return s.find('\r') != std::string_view::npos ||
                   s.find('\n') != std::string_view::npos ||
                   s.find('\0') != std::string_view::npos;
        };
        if (k.empty() || hasCtl(k) || hasCtl(v))
        {
            resp.error_message = "HTTP 请求头包含非法控制字符。";
            return resp;
        }
        const std::string lk = ToLowerAscii(k);
        if (lk == "authorization" || lk == "x-api-key" || lk == "x-goog-api-key" ||
            lk == "api-key" || lk == "cookie")
        {
            hasCredentialHeader = true;
        }
    }

    bool        usingProxy = false;
    std::string sysProxy;
    if (!isLoopbackHost)
    {
        for (const char* envKey : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
        {
            if (const char* v = std::getenv(envKey); v && *v)
            {
                usingProxy = true;
                break;
            }
        }
        if (!usingProxy)
        {
            sysProxy = DetectWindowsSystemHttpProxyUrl();
            if (!sysProxy.empty())
            {
                usingProxy = true;
            }
        }
    }

    // DNS-resolved IP SSRF guard when connecting directly (mirrors Windows GetAddrInfoW validation)
    if (req.public_internet_only && !usingProxy && !hostLower.empty())
    {
        struct addrinfo hints{};
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        struct addrinfo* resList = nullptr;
        if (::getaddrinfo(hostLower.c_str(), nullptr, &hints, &resList) == 0 && resList)
        {
            std::string blockedIp;
            for (const struct addrinfo* ai = resList; ai != nullptr; ai = ai->ai_next)
            {
                char ipBuf[INET6_ADDRSTRLEN]{};
                const void* srcAddr = nullptr;
                if (ai->ai_family == AF_INET)
                {
                    srcAddr = &reinterpret_cast<const struct sockaddr_in*>(ai->ai_addr)->sin_addr;
                }
                else if (ai->ai_family == AF_INET6)
                {
                    srcAddr = &reinterpret_cast<const struct sockaddr_in6*>(ai->ai_addr)->sin6_addr;
                }
                if (srcAddr && ::inet_ntop(ai->ai_family, srcAddr, ipBuf, sizeof(ipBuf)))
                {
                    const std::string ipStr(ipBuf);
                    if (IsNonPublicIpAddressLiteral(ipStr))
                    {
                        const bool allowedTrusted =
                            req.allow_trusted_internal_hosts &&
                            lixteen::workspace::IsHttpConnectedIpAllowedForTrustedUrl(req.url, ipStr);
                        if (!allowedTrusted)
                        {
                            blockedIp = ipStr;
                            break;
                        }
                    }
                }
            }
            ::freeaddrinfo(resList);
            if (!blockedIp.empty())
            {
                resp.error_message = "安全策略已阻止访问本机/内网地址 (" + blockedIp + ")。";
                return resp;
            }
        }
    }

    struct CurlGlobalInit
    {
        CurlGlobalInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    };
    static CurlGlobalInit s_aiCurlInit;

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        resp.error_message = "curl_easy_init failed";
        return resp;
    }

    struct StreamCtx
    {
        std::string*                                 body        = nullptr;
        const std::function<void(std::string_view)>* on_chunk    = nullptr;
        const std::atomic<bool>*                     cancel_flag = nullptr;
        bool                                         cancelled   = false;
    };
    StreamCtx sctx{&resp.body, &req.on_stream_chunk, cancel_flag, false};

    auto writeCb = +[](char* ptr, std::size_t size, std::size_t nmemb, void* userdata) -> std::size_t
    {
        auto* ctx = static_cast<StreamCtx*>(userdata);
        if (!ctx) return 0;
        if (ctx->cancel_flag && ctx->cancel_flag->load())
        {
            ctx->cancelled = true;
            return 0;
        }
        const std::size_t bytes = size * nmemb;
        if (ctx->body) ctx->body->append(ptr, bytes);
        if (ctx->on_chunk && *ctx->on_chunk) (*ctx->on_chunk)(std::string_view(ptr, bytes));
        return bytes;
    };

    auto xferCb = +[](void* clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int
    {
        auto* ctx = static_cast<StreamCtx*>(clientp);
        if (ctx && ctx->cancel_flag && ctx->cancel_flag->load())
        {
            ctx->cancelled = true;
            return 1;
        }
        return 0;
    };

    curl_slist* hdrs = nullptr;
    for (const auto& [k, v] : req.headers)
    {
        hdrs = curl_slist_append(hdrs, (k + ": " + v).c_str());
    }

    const bool followRedirects = !req.public_internet_only && !hasCredentialHeader;
    curl_easy_setopt(curl, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LixteenEDA-AI/1.0 (macOS/Linux)");
    if (hdrs) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    if (req.on_stream_chunk)
    {
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME,
                         static_cast<long>(std::max(600, req.timeout_seconds)));
    }
    else
    {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(std::max(10, req.timeout_seconds)));
    }
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, followRedirects ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "127.0.0.1,localhost,::1");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (!sysProxy.empty())
    {
        curl_easy_setopt(curl, CURLOPT_PROXY, sysProxy.c_str());
    }
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
#ifdef CURLSSLOPT_NATIVE_CA
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &sctx);

    const std::string method = req.method.empty() ? std::string("POST") : req.method;
    if (method == "POST")
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
    }
    else if (method != "GET")
    {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
        if (!req.body.empty())
        {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.data());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
        }
    }

    const CURLcode cc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    if (sctx.cancelled || (cancel_flag && cancel_flag->load()))
    {
        resp.cancelled     = true;
        resp.error_message = "cancelled";
        return resp;
    }
    if (cc != CURLE_OK)
    {
        resp.error_message = std::string("libcurl transport error: ") + curl_easy_strerror(cc);
        return resp;
    }

    resp.status_code  = static_cast<int>(httpCode);
    resp.transport_ok = true;
    return resp;
#else
    (void)req;
    (void)cancel_flag;
    resp.error_message = "HTTP transport requires Windows WinHTTP or POSIX libcurl (LIXTEEN_HAS_CURL=1)";
    return resp;
#endif
#else
    if (cancel_flag && cancel_flag->load())
    {
        resp.cancelled     = true;
        resp.error_message = "cancelled";
        return resp;
    }

    const std::wstring wurl = Utf8ToWide(req.url);
    if (wurl.empty())
    {
        resp.error_message = "Invalid empty URL";
        return resp;
    }

    URL_COMPONENTSW uc{};
    uc.dwStructSize      = sizeof(uc);
    uc.dwSchemeLength    = static_cast<DWORD>(-1);
    uc.dwHostNameLength  = static_cast<DWORD>(-1);
    uc.dwUrlPathLength   = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc) != TRUE)
    {
        resp.error_message = "Failed to parse URL";
        return resp;
    }

    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring plainHost = host;
    if (plainHost.size() >= 2 && plainHost.front() == L'[' && plainHost.back() == L']')
    {
        plainHost = plainHost.substr(1, plainHost.size() - 2);
    }

    if (req.public_internet_only)
    {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0)
        {
            ADDRINFOW hints{};
            hints.ai_family   = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            PADDRINFOW resInfo = nullptr;
            std::string blockedIp;
            if (GetAddrInfoW(plainHost.c_str(), nullptr, &hints, &resInfo) == 0 && resInfo)
            {
                for (PADDRINFOW p = resInfo; p != nullptr; p = p->ai_next)
                {
                    wchar_t ipBuf[128] = {};
                    DWORD   ipLen      = static_cast<DWORD>(std::size(ipBuf));
                    if (p->ai_addr &&
                        WSAAddressToStringW(p->ai_addr, static_cast<DWORD>(p->ai_addrlen), nullptr, ipBuf, &ipLen) == 0)
                    {
                        std::string ipUtf8 = WideToUtf8(ipBuf);
                        // Strip optional IPv6 scope %id or [ ]
                        const std::size_t pct = ipUtf8.find('%');
                        if (pct != std::string::npos) ipUtf8.resize(pct);
                        if (IsNonPublicIpAddressLiteral(ipUtf8))
                        {
                            const bool allowedTrusted =
                                req.allow_trusted_internal_hosts &&
                                lixteen::workspace::IsHttpConnectedIpAllowedForTrustedUrl(req.url, ipUtf8);
                            if (!allowedTrusted)
                            {
                                blockedIp = ipUtf8;
                                break;
                            }
                        }
                    }
                }
                FreeAddrInfoW(resInfo);
            }
            WSACleanup();
            if (!blockedIp.empty())
            {
                resp.transport_ok  = false;
                resp.error_message = "安全策略已阻止访问本机/内网地址 (" + blockedIp + ")。";
                return resp;
            }
        }
    }

    std::wstring path_and_query;
    if (uc.dwUrlPathLength > 0)
    {
        path_and_query.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    }
    else
    {
        path_and_query = L"/";
    }
    if (uc.dwExtraInfoLength > 0)
    {
        path_and_query.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }

#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
    const DWORD proxy_type = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
#else
    const DWORD proxy_type = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif
    HINTERNET hSession = WinHttpOpen(
        L"LixteenEDA-2.0/M3",
        (req.allow_trusted_internal_hosts || host == L"127.0.0.1" || host == L"localhost" || host == L"::1")
            ? WINHTTP_ACCESS_TYPE_NO_PROXY
            : proxy_type,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession)
    {
        resp.error_message = "WinHttpOpen failed";
        return resp;
    }

    const int timeout_ms = (std::max)(5, req.timeout_seconds) * 1000;
    WinHttpSetTimeouts(hSession, 15000, 15000, timeout_ms, timeout_ms);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (!hConnect)
    {
        WinHttpCloseHandle(hSession);
        resp.error_message = "WinHttpConnect failed";
        return resp;
    }

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    const bool  is_get = (req.method == "GET" || req.method == "get");
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, is_get ? L"GET" : L"POST", path_and_query.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        resp.error_message = "WinHttpOpenRequest failed";
        return resp;
    }

    {
        // Never follow redirects for model-chosen URLs (each hop would bypass the SSRF host check)
        // or for requests carrying credentials (custom auth headers are replayed to the new host).
        bool hasCredentialHeader = false;
        for (const auto& [name, val] : req.headers)
        {
            const std::string lowName = ToLowerAscii(name);
            if (lowName == "authorization" || lowName == "x-api-key" || lowName == "x-goog-api-key" ||
                lowName == "api-key" || lowName == "cookie")
            {
                hasCredentialHeader = true;
                break;
            }
        }
        if (req.public_internet_only || hasCredentialHeader)
        {
            DWORD disable = WINHTTP_DISABLE_REDIRECTS;
            WinHttpSetOption(hRequest, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));
        }
    }

    std::wstring all_headers;
    for (const auto& [name, val] : req.headers)
    {
        auto containsCrlfOrNull = [](std::string_view s) {
            return std::any_of(s.begin(), s.end(), [](unsigned char c) {
                return c == '\r' || c == '\n' || c == '\0';
            });
        };
        if (containsCrlfOrNull(name) || containsCrlfOrNull(val))
        {
            resp.transport_ok  = false;
            resp.error_message = "HTTP 请求头包含非法控制字符";
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return resp;
        }
        all_headers += Utf8ToWide(name);
        all_headers += L": ";
        all_headers += Utf8ToWide(val);
        all_headers += L"\r\n";
    }

    const BOOL sent = WinHttpSendRequest(
        hRequest,
        all_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : all_headers.c_str(),
        all_headers.empty() ? 0 : static_cast<DWORD>(all_headers.size()),
        (is_get || req.body.empty()) ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(req.body.data()),
        is_get ? 0 : static_cast<DWORD>(req.body.size()),
        is_get ? 0 : static_cast<DWORD>(req.body.size()),
        0);

    if (sent == TRUE && WinHttpReceiveResponse(hRequest, nullptr) == TRUE)
    {
        DWORD status_code = 0;
        DWORD sc_size     = sizeof(status_code);
        WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status_code,
            &sc_size,
            WINHTTP_NO_HEADER_INDEX);
        resp.status_code  = static_cast<int>(status_code);
        resp.transport_ok = true;

        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) == TRUE && avail > 0)
        {
            if (cancel_flag && cancel_flag->load())
            {
                resp.cancelled     = true;
                resp.error_message = "cancelled";
                break;
            }
            std::string chunk(avail, '\0');
            DWORD read_bytes = 0;
            if (WinHttpReadData(hRequest, chunk.data(), avail, &read_bytes) != TRUE)
            {
                break;
            }
            chunk.resize(read_bytes);
            resp.body.append(chunk);
            if (req.on_stream_chunk && !chunk.empty())
            {
                req.on_stream_chunk(chunk);
            }
        }
    }
    else
    {
        resp.error_message = "WinHttpSendRequest/ReceiveResponse failed (err=" +
                             std::to_string(GetLastError()) + ")";
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
#endif
}

AiReviewSessionResult RunAiDesignReviewSession(
    const AiEndpointConfig& cfg,
    const DesignEvidenceSnapshot& snap,
    std::string_view api_key_override,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag,
    const AiProgressCallback& progress_cb,
    AiReviewScope review_scope)
{
    AiReviewSessionResult result;
    result.spec_version = std::string(kReviewSpecVersion);

    const AiReviewScope effective_scope = ResolveEffectiveReviewScope(review_scope, snap);
    std::string api_key = TrimAscii(api_key_override);
    const std::string sys_prompt = BuildSystemPromptText(cfg, effective_scope);
    const std::string cliFastMcpHint =
        (cfg.provider == AiProviderKind::AntigravityDesktop ||
         cfg.provider == AiProviderKind::CodexCli)
            ? "\n执行效率硬要求：直接调用已连接的 lixteen-eda 内存 MCP 工具（如 get_design_overview / query_component_details / query_net_topology / query_similar_nets_and_parity / verify_run_erc_drc_summary）；严禁 read_file 原始 .kicad_sch/.kicad_pcb 文本，严禁 write_file/run_command 执行外部脚本。"
            : std::string{};
    const std::string refPromptHint =
        (!cfg.reference_sources.empty() || !lixteen::workspace::ListAiReadableTrustedRoots().empty() ||
         cfg.enable_web_search)
            ? "\n参考与原厂资料核查要求：若工程概览中出现 `project_reference_subdirs`、`component_datasheets` 或已配参考文件夹，请先调 `read_reference_material(recursive=true)` 摸清规范与原厂参考电路/EVB，并用 `keyword` 参数检索原厂 PDF 关键章节（Pinout/Vref/Typical Application/Layout Guidelines），必要时调用 `web_search_datasheet` 交叉核对。"
            : std::string{};
    std::string user_prompt;
    if (effective_scope == AiReviewScope::SchematicOnly)
    {
        user_prompt =
            "请严格按照 22 项规范、《原理图深度审查专项清单》与《参考文件夹及原厂资料对照审查规范》仅对当前工程的【原理图】进行多阶段地毯式审查（重点核对分网/悬空脚、BGA/QFN 封装错位、电源降额与开关反馈计算、LDO 热计算、EN/PG/防倒灌、USB-C CC 独立 5.1k、晶振 CL、测试点及参考目录/原厂手册比对；PCB 尚未绘制或不在范围内，严禁输出 PCB/DRC 问题，PCB 类项标注 not_applicable）。" +
            refPromptHint +
            cliFastMcpHint +
            "\n下面是工程精简概览，请按 Pass SOP 分页调用只读工具核对细节后输出严格 JSON：\n" +
            BuildCompactDesignOverviewJson(snap);
    }
    else if (effective_scope == AiReviewScope::PcbOnly)
    {
        user_prompt =
            "请严格按照 22 项规范、《PCB 布局、布线与 DFM 深度审查清单》与《参考文件夹及原厂资料对照审查规范》仅对当前工程的【PCB 布局布线与 DFM】进行多阶段地毯式审查（重点核对封装异常 BGA/QFN、越界碰撞与安装孔避让、去耦焊盘级距离与反接、Buck 热环路/FB/SW、差分等长与参考面回流过孔、单过孔与细线载流、TVS 距离、原厂 Layout Guidelines 及未灌铜/立碑/盘中孔）。" +
            refPromptHint +
            cliFastMcpHint +
            "\n下面是工程精简概览，请按 Pass SOP 分页调用只读工具核对细节后输出严格 JSON：\n" +
            BuildCompactDesignOverviewJson(snap);
    }
    else
    {
        user_prompt =
            "请严格按照 22 项规范、《原理图 + PCB + 参考文件夹/原厂资料 + 跨领域一致性审查清单》对当前工程进行深度原理图与 PCB 联合审查（完整排查电气拓扑、定量公式核验、参考文件夹规范/原厂 EVB 比对、原厂手册核查、BGA/封装一致性、PCB 热环路/去耦/回流/载流与 DFM，避免遗漏与误报）。" +
            refPromptHint +
            cliFastMcpHint +
            "\n下面是工程精简概览，请按 Pass SOP 分页调用只读工具核对细节后输出严格 JSON：\n" +
            BuildCompactDesignOverviewJson(snap);
    }

    std::string final_model_text;
    const ResolvedAiTaskRoute route = ResolveTaskRoutingForPrompt(cfg, user_prompt, true);
    if (cfg.provider == AiProviderKind::AntigravityDesktop ||
        cfg.provider == AiProviderKind::CodexCli)
    {
        const bool isCodex = (cfg.provider == AiProviderKind::CodexCli);
        if (progress_cb)
        {
            const std::string detail =
                route.route_summary_zh.empty()
                    ? (isCodex ? "正在通过 OpenAI Codex 客户端执行设计规范检查..."
                               : "正在通过 Antigravity 客户端执行设计规范检查...")
                    : ("正在通过 " + route.route_summary_zh + " 执行设计规范检查...");
            progress_cb(1, detail);
        }
        AntigravityCliRunRequest cliReq;
        cliReq.cli_path_override = isCodex ? cfg.codex_cli_exe : cfg.antigravity_cli_exe;
        cliReq.model_tier        = route.effective_model;
        cliReq.reasoning_effort  = route.effective_effort;
        cliReq.timeout_seconds   = cfg.timeout_seconds;
        cliReq.allow_unrestricted_autonomy = cfg.allow_unrestricted_cli_autonomy;
        cliReq.prompt            = sys_prompt + "\n\n" + user_prompt;
        auto streamHandler       = [&](const AntigravityCliStreamEvent& evt) {
            if (evt.is_error || (cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
            {
                return;
            }
            if (!evt.tool_name.empty())
            {
                ++result.tool_call_count;
                if (progress_cb)
                {
                    progress_cb(1, (isCodex ? "Codex MCP 工具核查: " : "Antigravity MCP 工具核查: ") +
                                       evt.tool_name);
                }
            }
        };
        const auto cliRes = isCodex
                                ? RunCodexCliPrompt(cliReq, cancel_flag, streamHandler)
                                : RunAntigravityCliPrompt(cliReq, cancel_flag, streamHandler);
        result.rounds_used = 1;
        if (cancel_flag && cancel_flag->load())
        {
            result.cancelled = true;
            result.error_message = "用户已取消本次 AI 审查。";
            return result;
        }
        if (!cliRes.ok)
        {
            result.error_message =
                !cliRes.error_message.empty()
                    ? cliRes.error_message
                    : (isCodex ? "Codex CLI 执行 AI 设计审查失败。" : "Antigravity CLI 执行 AI 设计审查失败。");
            return result;
        }
        final_model_text = cliRes.assistant_reply;
    }
    else
    {
    const std::string effModel  = route.effective_model;
    const std::string effEffort = route.effective_effort;
    if (TrimAscii(effModel).empty())
    {
        result.error_message = "AI Model 不能为空。";
        return result;
    }

    if (api_key.empty())
    {
        const ModelApiKeyStatus st = GetProviderApiKeyStatus(cfg.provider);
        if (st == ModelApiKeyStatus::Disabled)
        {
            result.error_message =
                "当前服务商 (" + std::string(ProviderName(cfg.provider)) +
                ") 的 API 密钥处于「已禁用」状态，请在「密钥库」页启用后再试。";
            return result;
        }
        (void)LoadApiKeyForProvider(cfg.provider, api_key, true);
    }

    std::string endpoint_url = ResolveEndpointUrl(cfg);
    if (endpoint_url.empty())
    {
        result.error_message = "AI Base URL 不能为空。";
        return result;
    }

    if (api_key.empty())
    {
        result.error_message =
            "未配置服务商 (" + std::string(ProviderName(cfg.provider)) +
            ") 的有效 API Key，请先在「AI 接口与密钥设置」中保存一次即可通用于该服务商下全部模型。";
        return result;
    }

    const AiHttpTransport active_transport =
        transport ? transport : AiHttpTransport(DefaultWinHttpTransport);

    const bool is_anthropic = (cfg.provider == AiProviderKind::AnthropicClaude);
    const bool is_gemini    = IsGeminiProviderOrModel(cfg.provider, effModel);
    const bool include_pcb_tools = (effective_scope != AiReviewScope::SchematicOnly);
    const json tools_json = json::parse(
        BuildToolDeclarationsJson(is_anthropic, cfg.enable_web_search, include_pcb_tools), nullptr, false);
    json       messages     = json::array();
    if (!is_anthropic)
    {
        messages.push_back({{"role", "system"}, {"content", sys_prompt}});
    }
    messages.push_back({{"role", "user"}, {"content", user_prompt}});

    auto executeToolDispatch = [&](std::string_view tool_name, std::string_view tool_args) -> std::string {
        std::string ext = ExecuteReferenceOrWebToolJson(cfg, tool_name, tool_args, active_transport, cancel_flag);
        if (!ext.empty())
        {
            return ext;
        }
        if (effective_scope == AiReviewScope::SchematicOnly &&
            tool_name == "query_pcb_layout_and_dfm")
        {
            return R"json({"ok":false,"error":"当前锁定仅审查原理图，禁止调用 PCB 查询工具。"})json";
        }
        return ExecuteDesignQueryTool(snap, tool_name, tool_args);
    };

    const int max_rounds = (cfg.max_tool_rounds <= 0)
                               ? 256
                               : std::clamp(cfg.max_tool_rounds, 1, 999);

    for (int round = 1; round <= max_rounds + 1; ++round)
    {
        if (cancel_flag && cancel_flag->load())
        {
            result.cancelled     = true;
            result.error_message = "用户已取消本次 AI 审查。";
            return result;
        }

        const bool allow_tools = (round <= max_rounds);
        result.rounds_used     = round;

        if (progress_cb)
        {
            const std::string routeTag = route.auto_routed && round == 1
                                             ? ("[" + route.route_summary_zh + "] ")
                                             : std::string{};
            progress_cb(
                round,
                allow_tools
                    ? (routeTag + "第 " + std::to_string(round) + " 轮请求模型分析与工具查询...")
                    : "汇总审查结果与 22 项规范覆盖表...");
        }

        json req_json;
        req_json["model"] = effModel;

        if (is_anthropic)
        {
            req_json["max_tokens"] = 4096;
            req_json["system"]     = sys_prompt;
            req_json["messages"]   = messages;
            if (allow_tools && tools_json.is_array() && !tools_json.empty())
            {
                req_json["tools"] = tools_json;
            }
        }
        else
        {
            req_json["messages"] = messages;
            if (is_gemini)
            {
                req_json["reasoning_effort"] = effEffort;
            }
            else if (ToLowerAscii(effModel).find("reasoner") == std::string::npos)
            {
                req_json["temperature"] = 0.1;
            }
            if (allow_tools && tools_json.is_array() && !tools_json.empty())
            {
                req_json["tools"]       = tools_json;
                req_json["tool_choice"] = "auto";
            }
        }

        AiHttpRequest http_req;
        http_req.url             = endpoint_url;
        http_req.timeout_seconds = std::clamp(cfg.timeout_seconds, 5, 600);
        http_req.body            = req_json.dump();
        http_req.headers.push_back({"Content-Type", "application/json"});
        http_req.headers.push_back({"Accept", "application/json"});
        if (is_anthropic)
        {
            http_req.headers.push_back({"x-api-key", api_key});
            http_req.headers.push_back({"anthropic-version", "2023-06-01"});
        }
        else
        {
            http_req.headers.push_back({"Authorization", "Bearer " + api_key});
        }

        const AiHttpResponse http_resp = active_transport(http_req, cancel_flag);
        result.http_status             = http_resp.status_code;
        if (http_resp.cancelled || (cancel_flag && cancel_flag->load()))
        {
            result.cancelled     = true;
            result.error_message = "用户已取消本次 AI 审查。";
            return result;
        }
        if (!http_resp.transport_ok)
        {
            result.error_message = "网络请求失败: " + http_resp.error_message;
            return result;
        }
        if (http_resp.status_code < 200 || http_resp.status_code >= 300)
        {
            std::string excerpt = http_resp.body.substr(0, 320);
            result.error_message = "AI 接口返回 HTTP " + std::to_string(http_resp.status_code) +
                                   (excerpt.empty() ? std::string() : (": " + excerpt));
            return result;
        }

        const json resp_json = json::parse(http_resp.body.begin(), http_resp.body.end(), nullptr, false);
        const auto turn = detail::StepLlmDialectTurn(
            resp_json,
            is_anthropic,
            allow_tools,
            messages,
            [&](const std::string& /*call_id*/, const std::string& tname, const std::string& targs) -> std::string {
                if (progress_cb)
                {
                    progress_cb(round, "执行工具查询: " + tname);
                }
                const std::string tool_out = executeToolDispatch(tname, targs);
                ++result.tool_call_count;
                return tool_out;
            });
        if (turn.outcome == detail::LlmTurnOutcome::ProtocolError)
        {
            result.error_message = turn.error_message;
            return result;
        }
        if (turn.outcome == detail::LlmTurnOutcome::ContinueToolRound)
        {
            continue;
        }
        final_model_text = turn.final_text;
        break;
    }
    }

    const std::string json_payload = ExtractJsonObjectFromModelText(final_model_text);
    const json parsed = json::parse(json_payload.begin(), json_payload.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        result.error_message = "模型最终未输出可解析的 JSON 结构化审查报告。";
        return result;
    }

    auto jStrOr = [](const json& obj, const char* k, std::string def = {}) -> std::string {
        const auto it = obj.find(k);
        return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::move(def);
    };
    auto jDblOr = [](const json& obj, const char* k, double def = 0.0) -> double {
        const auto it = obj.find(k);
        if (it == obj.end() || !it->is_number()) return def;
        const double v = it->get<double>();
        return std::isfinite(v) ? v : def;
    };

    result.overview_summary = jStrOr(parsed, "overview_summary");

    // Normalize 22-rule coverage table
    std::unordered_map<std::string, RuleCoverageItem> cov_map;
    if (const auto covIt = parsed.find("rule_coverage"); covIt != parsed.end() && covIt->is_array())
    {
        for (const auto& item : *covIt)
        {
            if (!item.is_object())
            {
                continue;
            }
            const std::string rid = jStrOr(item, "rule_id");
            if (!IsCanonicalRuleId(rid))
            {
                continue;
            }
            cov_map[rid] = {
                rid,
                NormalizeCoverageStatus(jStrOr(item, "status", "insufficient_evidence")),
                jStrOr(item, "note"),
            };
        }
    }

    std::size_t reviewed_cnt  = 0;
    std::size_t suspected_cnt = 0;
    for (const auto& rule : Canonical22ReviewRules())
    {
        const auto it = cov_map.find(std::string(rule.id));
        if (it != cov_map.end())
        {
            if (it->second.status == "reviewed")
            {
                ++reviewed_cnt;
            }
            else if (it->second.status == "suspected")
            {
                ++suspected_cnt;
            }
            result.rule_coverage.push_back(it->second);
        }
        else
        {
            result.rule_coverage.push_back({
                std::string(rule.id),
                "insufficient_evidence",
                "模型未返回该检查项覆盖状态",
            });
        }
    }

    if (const auto findIt = parsed.find("findings"); findIt != parsed.end() && findIt->is_array())
    {
        std::vector<AiCheckFinding> rawFindings;
        std::size_t                 idx = 1;
        for (const auto& f : *findIt)
        {
            if (!f.is_object())
            {
                continue;
            }
            AiCheckFinding finding;
            finding.id         = jStrOr(f, "id", "AI-" + std::to_string(idx++));
            finding.rule_id    = jStrOr(f, "rule_id");
            finding.category   = jStrOr(f, "category");
            finding.severity   = jStrOr(f, "severity", "warning");
            finding.confidence = jStrOr(f, "confidence", "medium");
            finding.title      = jStrOr(f, "title");
            finding.summary    = jStrOr(f, "summary");
            finding.evidence   = jStrOr(f, "evidence");
            finding.suggestion = jStrOr(f, "suggestion");

            if (const auto jtIt = f.find("jump_target"); jtIt != f.end() && jtIt->is_object())
            {
                const json& jt = *jtIt;
                std::string docP = jStrOr(jt, "document");
                if (docP.empty()) docP = jStrOr(jt, "document_path");
                finding.jump_target.document_path = std::move(docP);
                finding.jump_target.item_uuid     = jStrOr(jt, "item_uuid");
                finding.jump_target.ref_des       = jStrOr(jt, "ref_des");
                finding.jump_target.pin_number    = jStrOr(jt, "pin_number");
                finding.jump_target.net_name      = jStrOr(jt, "net_name");
                finding.jump_target.x_mm          = jDblOr(jt, "x_mm", 0.0);
                finding.jump_target.y_mm          = jDblOr(jt, "y_mm", 0.0);
            }
            rawFindings.push_back(std::move(finding));
        }

        (void)ValidateAndTagAiReviewFindings(snap, rawFindings, false);

        for (auto& finding : rawFindings)
        {
            const lixteen::workbench::FocusTarget focus_target =
                ResolveFindingFocusTarget(snap, finding.jump_target);

            lixteen::workbench::DiagnosticEntry diag;
            diag.source   = lixteen::workbench::DiagnosticSource::AiCheck;
            diag.severity = ParseFindingSeverity(finding.severity);
            diag.code     = finding.rule_id.empty() ? finding.id : finding.rule_id;
            diag.title    = finding.title;
            diag.detail   = finding.summary;
            if (!finding.evidence.empty())
            {
                if (!diag.detail.empty())
                {
                    diag.detail += " | ";
                }
                diag.detail += "依据: " + finding.evidence;
            }
            if (!finding.suggestion.empty())
            {
                if (!diag.detail.empty())
                {
                    diag.detail += " | ";
                }
                diag.detail += "建议: " + finding.suggestion;
            }
            diag.location = FormatLocationString(focus_target.document, finding.jump_target, focus_target);
            diag.target   = focus_target;

            result.findings.push_back(std::move(finding));
            result.diagnostic_entries.push_back(std::move(diag));
        }
    }

    lixteen::workbench::DiagnosticEntry summary_entry;
    summary_entry.source   = lixteen::workbench::DiagnosticSource::AiCheck;
    summary_entry.severity = lixteen::workbench::DiagnosticSeverity::Info;
    summary_entry.code     = "AI_REVIEW_SUMMARY";
    summary_entry.title    = "AI 审查已完成（规范 v" + result.spec_version + "）";
    summary_entry.detail   =
        (result.overview_summary.empty() ? std::string("完成本轮审查") : result.overview_summary) +
        " | 覆盖 22 项（reviewed=" + std::to_string(reviewed_cnt) +
        ", suspected=" + std::to_string(suspected_cnt) +
        "）| 工具查询 " + std::to_string(result.tool_call_count) + " 次";
    summary_entry.location = cfg.model;
    result.diagnostic_entries.push_back(std::move(summary_entry));

    if (cancel_flag && cancel_flag->load())
    {
        result = {};
        result.cancelled = true;
        result.error_message = "用户已取消本次 AI 审查。";
        return result;
    }
    result.ok = true;
    return result;
}

AiFindingValidationStats ValidateAndTagAiReviewFindings(
    const DesignEvidenceSnapshot& snap,
    std::vector<AiCheckFinding>&  findings,
    bool                          drop_hallucinated_refs)
{
    AiFindingValidationStats stats;

    const bool hasComponentEvidence =
        !snap.sch_symbols.empty() || !snap.pcb_footprints.empty();
    const bool hasNetEvidence =
        !snap.sch_nets.empty() || !snap.pcb_nets.empty();

    std::vector<std::string> knownRefsLower;
    if (hasComponentEvidence)
    {
        knownRefsLower.reserve(snap.sch_symbols.size() + snap.pcb_footprints.size());
        for (const auto& sym : snap.sch_symbols)
        {
            const std::string r = ToLowerAscii(TrimAscii(sym.ref_des));
            if (!r.empty())
            {
                knownRefsLower.push_back(r);
            }
        }
        for (const auto& fp : snap.pcb_footprints)
        {
            const std::string r = ToLowerAscii(TrimAscii(fp.ref_des));
            if (!r.empty())
            {
                knownRefsLower.push_back(r);
            }
        }
        std::sort(knownRefsLower.begin(), knownRefsLower.end());
        knownRefsLower.erase(
            std::unique(knownRefsLower.begin(), knownRefsLower.end()),
            knownRefsLower.end());
    }

    std::vector<std::string> knownNets;
    if (hasNetEvidence)
    {
        knownNets.reserve(snap.sch_nets.size() + snap.pcb_nets.size());
        for (const auto& n : snap.sch_nets)
        {
            const std::string nm(TrimAscii(n.net_name));
            if (!nm.empty())
            {
                knownNets.push_back(nm);
            }
        }
        for (const auto& n : snap.pcb_nets)
        {
            const std::string nm(TrimAscii(n.net_name));
            if (!nm.empty())
            {
                knownNets.push_back(nm);
            }
        }
        for (const auto& sym : snap.sch_symbols)
        {
            for (const auto& pin : sym.pins)
            {
                const std::string nm(TrimAscii(pin.net_name));
                if (!nm.empty())
                {
                    knownNets.push_back(nm);
                }
            }
        }
        for (const auto& fp : snap.pcb_footprints)
        {
            for (const auto& pad : fp.pads)
            {
                const std::string nm(TrimAscii(pad.net_name));
                if (!nm.empty())
                {
                    knownNets.push_back(nm);
                }
            }
        }
    }

    auto refExistsInDesign = [&](std::string_view rawRef) -> bool
    {
        const std::string needle = ToLowerAscii(TrimAscii(rawRef));
        if (needle.empty())
        {
            return true;
        }
        return std::binary_search(knownRefsLower.begin(), knownRefsLower.end(), needle);
    };

    auto netExistsInDesign = [&](std::string_view rawNet) -> bool
    {
        const std::string needle(TrimAscii(rawNet));
        if (needle.empty())
        {
            return true;
        }
        const std::string needleLow = ToLowerAscii(needle);
        for (const std::string& kn : knownNets)
        {
            if (SameNetNameIgnoringLeadingSlash(kn, needle) ||
                SameNetNameIgnoringLeadingSlash(ToLowerAscii(kn), needleLow))
            {
                return true;
            }
        }
        return false;
    };

    auto normalizeConfidenceSlug = [](std::string_view c) -> std::string
    {
        const std::string low = ToLowerAscii(TrimAscii(c));
        if (low == "high" || low == "高")
        {
            return "high";
        }
        if (low == "low" || low == "低")
        {
            return "low";
        }
        return "medium";
    };

    auto confidenceLabelZh = [](std::string_view normConf) -> std::string_view
    {
        if (normConf == "high")
        {
            return "高";
        }
        if (normConf == "low")
        {
            return "低";
        }
        return "中";
    };

    std::vector<AiCheckFinding> kept;
    kept.reserve(findings.size());

    for (auto& finding : findings)
    {
        finding.confidence = normalizeConfidenceSlug(finding.confidence);
        bool hadUnverifiedTarget = false;

        const std::string trimmedRef(TrimAscii(finding.jump_target.ref_des));
        if (hasComponentEvidence && !trimmedRef.empty() && !refExistsInDesign(trimmedRef))
        {
            ++stats.downgraded_unverified_refs;
            hadUnverifiedTarget = true;
            if (drop_hallucinated_refs)
            {
                ++stats.dropped_hallucinated;
                continue;
            }
            finding.confidence             = "low";
            finding.severity               = "info";
            finding.jump_target.ref_des.clear();
            finding.jump_target.pin_number.clear();
            const std::string note =
                "[未在当前图纸中检出位号 " + trimmedRef + "，已自动降级仅供参考] ";
            if (finding.summary.find(trimmedRef) == std::string::npos ||
                finding.summary.rfind("[未在当前图纸中检出位号", 0) != 0)
            {
                finding.summary = note + finding.summary;
            }
        }

        const std::string trimmedNet(TrimAscii(finding.jump_target.net_name));
        if (hasNetEvidence && !trimmedNet.empty() && !netExistsInDesign(trimmedNet))
        {
            ++stats.downgraded_unverified_nets;
            hadUnverifiedTarget = true;
            if (drop_hallucinated_refs && finding.jump_target.ref_des.empty())
            {
                ++stats.dropped_hallucinated;
                continue;
            }
            finding.confidence = "low";
            finding.severity   = "info";
            finding.jump_target.net_name.clear();
            const std::string note =
                "[未在当前网表中检出网络 " + trimmedNet + "，已自动降级仅供参考] ";
            if (finding.summary.rfind("[未在当前网表中检出网络", 0) != 0)
            {
                finding.summary = note + finding.summary;
            }
        }

        if (!hadUnverifiedTarget)
        {
            ++stats.verified_count;
        }

        // Strip any stale `[AI 建议...]` prefix before applying canonical confidence badge.
        if (finding.title.rfind("[AI 建议", 0) == 0)
        {
            const std::size_t closeBracket = finding.title.find(']');
            if (closeBracket != std::string::npos)
            {
                std::size_t nextStart = closeBracket + 1;
                while (nextStart < finding.title.size() && finding.title[nextStart] == ' ')
                {
                    ++nextStart;
                }
                finding.title.erase(0, nextStart);
            }
        }

        const std::string prefix =
            "[AI 建议 · 置信度:" + std::string(confidenceLabelZh(finding.confidence)) + "] ";
        finding.title = prefix + finding.title;

        kept.push_back(std::move(finding));
    }

    findings = std::move(kept);
    return stats;
}

namespace
{

std::string SanitizeMarkdownCell(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (char ch : text)
    {
        if (ch == '\r')
        {
            continue;
        }
        if (ch == '\n' || ch == '\t')
        {
            out.push_back(' ');
        }
        else if (ch == '|')
        {
            out += "\\|";
        }
        else
        {
            out.push_back(ch);
        }
    }
    return out;
}

std::string FormatMmCoord(double v)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << v;
    return oss.str();
}

std::string_view DocumentKindJsonLabel(lixteen::workbench::DocumentKind kind) noexcept
{
    switch (kind)
    {
        case lixteen::workbench::DocumentKind::Welcome:
            return "welcome";
        case lixteen::workbench::DocumentKind::Schematic:
            return "schematic";
        case lixteen::workbench::DocumentKind::Pcb:
            return "pcb";
    }
    return "welcome";
}

}  // namespace

std::string FormatDiagnosticsAndAiReportMarkdown(
    std::string_view project_name,
    const lixteen::workbench::MessagesBoard& board,
    const AiReviewSessionResult* last_ai_result)
{
    const auto totalCounts = board.Counts();
    const auto ercCounts   = board.Counts(lixteen::workbench::DiagnosticSource::Erc);
    const auto drcCounts   = board.Counts(lixteen::workbench::DiagnosticSource::Drc);
    const auto impCounts   = board.Counts(lixteen::workbench::DiagnosticSource::Import);
    const auto aiCounts    = board.Counts(lixteen::workbench::DiagnosticSource::AiCheck);

    std::ostringstream md;
    md << "# Lixteen EDA 设计诊断与审查报告\n\n";
    md << "- **工程名称**：" << (project_name.empty() ? std::string("(未命名工程)") : std::string(project_name)) << "\n";
    md << "- **软件版本**：Lixteen EDA `" << lixteen::kVersion << "`\n";
    md << "- **审查规范**：`" << kReviewSpecId << "` v`" << kReviewSpecVersion << "`（22 项硬件设计规范）\n\n";

    md << "## 1. 诊断统计概览\n\n";
    md << "| 来源 | 总计 | 错误 | 警告 | 未连接 | 提示 |\n";
    md << "| --- | ---: | ---: | ---: | ---: | ---: |\n";
    auto writeCountRow = [&](const char* label, const lixteen::workbench::DiagnosticCounts& c)
    {
        md << "| " << label << " | " << c.total << " | " << c.errors << " | " << c.warnings
           << " | " << c.unconnected << " | " << c.info << " |\n";
    };
    writeCountRow("**全部来源汇总**", totalCounts);
    writeCountRow("原理图 ERC", ercCounts);
    writeCountRow("PCB DRC", drcCounts);
    writeCountRow("导入诊断", impCounts);
    writeCountRow("AI 检查", aiCounts);
    md << "\n";

    md << "## 2. AI 智能设计审查结果\n\n";
    if (!last_ai_result)
    {
        md << "_本次会话尚未执行 AI 智能设计审查。_\n\n";
    }
    else
    {
        md << "- **执行状态**：" << (last_ai_result->ok ? "已完成" : (last_ai_result->cancelled ? "已取消" : "失败")) << "\n";
        md << "- **规范版本**：`" << (last_ai_result->spec_version.empty() ? std::string(kReviewSpecVersion) : last_ai_result->spec_version) << "`\n";
        md << "- **多轮 Tool-Calling**：共 `" << last_ai_result->rounds_used << "` 轮，工具调用 `" << last_ai_result->tool_call_count << "` 次\n";
        if (!last_ai_result->overview_summary.empty())
        {
            md << "- **总览结论**：" << last_ai_result->overview_summary << "\n";
        }
        if (!last_ai_result->error_message.empty())
        {
            md << "- **错误信息**：" << last_ai_result->error_message << "\n";
        }
        md << "\n";

        if (!last_ai_result->rule_coverage.empty())
        {
            md << "### 2.1 22 项规范覆盖矩阵\n\n";
            md << "| 规则 ID | 分类 | 检查项名称 | 覆盖状态 | 备注 |\n";
            md << "| --- | --- | --- | --- | --- |\n";
            std::unordered_map<std::string, RuleCoverageItem> covById;
            for (const auto& item : last_ai_result->rule_coverage)
            {
                covById[item.rule_id] = item;
            }
            for (const auto& rule : Canonical22ReviewRules())
            {
                const auto it = covById.find(std::string(rule.id));
                const std::string status = (it != covById.end()) ? it->second.status : "insufficient_evidence";
                const std::string note   = (it != covById.end()) ? it->second.note : "";
                md << "| `" << rule.id << "` | " << SanitizeMarkdownCell(rule.category)
                   << " | " << SanitizeMarkdownCell(rule.title)
                   << " | `" << SanitizeMarkdownCell(status) << "` | "
                   << SanitizeMarkdownCell(note) << " |\n";
            }
            md << "\n";
        }

        md << "### 2.2 AI 检出问题明细（共 " << last_ai_result->findings.size() << " 条）\n\n";
        if (last_ai_result->findings.empty())
        {
            md << "_未发现需报告的问题。_\n\n";
        }
        else
        {
            for (std::size_t i = 0; i < last_ai_result->findings.size(); ++i)
            {
                const auto& f = last_ai_result->findings[i];
                md << "#### " << (i + 1) << ". [" << (f.rule_id.empty() ? f.id : f.rule_id)
                   << "] " << f.title << "\n\n";
                md << "- **级别 / 置信度**：`" << f.severity << "` / `" << f.confidence << "`\n";
                if (!f.summary.empty())
                {
                    md << "- **问题描述**：" << f.summary << "\n";
                }
                if (!f.evidence.empty())
                {
                    md << "- **取证依据**：" << f.evidence << "\n";
                }
                if (!f.suggestion.empty())
                {
                    md << "- **整改建议**：" << f.suggestion << "\n";
                }
                const auto& jt = f.jump_target;
                md << "- **定位目标**：文档=`" << (jt.document_path.empty() ? "-" : jt.document_path)
                   << "` | 位号=`" << (jt.ref_des.empty() ? "-" : jt.ref_des)
                   << "` | 网络=`" << (jt.net_name.empty() ? "-" : jt.net_name)
                   << "` | 坐标=(" << FormatMmCoord(jt.x_mm) << ", " << FormatMmCoord(jt.y_mm) << ") mm\n\n";
            }
        }
    }

    md << "## 3. 面板全部诊断条目（共 " << board.Entries().size() << " 条）\n\n";
    if (board.Entries().empty())
    {
        md << "_当前消息面板为空。_\n";
    }
    else
    {
        md << "| # | 级别 | 来源 | 规则代码 | 详情 | 位置 |\n";
        md << "| ---: | --- | --- | --- | --- | --- |\n";
        for (std::size_t i = 0; i < board.Entries().size(); ++i)
        {
            const auto& e = board.Entries()[i];
            const std::string detail = e.detail.empty() ? e.title : e.detail;
            md << "| " << (i + 1)
               << " | " << SanitizeMarkdownCell(lixteen::workbench::DiagnosticSeverityLabel(e.severity))
               << " | " << SanitizeMarkdownCell(lixteen::workbench::DiagnosticSourceLabel(e.source))
               << " | `" << SanitizeMarkdownCell(e.code) << "`"
               << " | " << SanitizeMarkdownCell(detail)
               << " | " << SanitizeMarkdownCell(e.location)
               << " |\n";
        }
    }

    return md.str();
}

std::string FormatDiagnosticsAndAiReportJson(
    std::string_view project_name,
    const lixteen::workbench::MessagesBoard& board,
    const AiReviewSessionResult* last_ai_result)
{
    auto countsToJson = [](const lixteen::workbench::DiagnosticCounts& c)
    {
        return json{
            {"total", c.total},
            {"errors", c.errors},
            {"warnings", c.warnings},
            {"unconnected", c.unconnected},
            {"info", c.info},
        };
    };

    json ai_obj = {
        {"available", last_ai_result != nullptr},
    };
    if (last_ai_result)
    {
        ai_obj["ok"]               = last_ai_result->ok;
        ai_obj["cancelled"]        = last_ai_result->cancelled;
        ai_obj["http_status"]      = last_ai_result->http_status;
        ai_obj["tool_call_count"]  = last_ai_result->tool_call_count;
        ai_obj["rounds_used"]      = last_ai_result->rounds_used;
        ai_obj["spec_version"]     = last_ai_result->spec_version;
        ai_obj["overview_summary"] = last_ai_result->overview_summary;
        ai_obj["error_message"]    = last_ai_result->error_message;

        json cov_arr = json::array();
        for (const auto& cov : last_ai_result->rule_coverage)
        {
            cov_arr.push_back({
                {"rule_id", cov.rule_id},
                {"status", cov.status},
                {"note", cov.note},
            });
        }
        ai_obj["rule_coverage"] = std::move(cov_arr);

        json find_arr = json::array();
        for (const auto& f : last_ai_result->findings)
        {
            find_arr.push_back({
                {"id", f.id},
                {"rule_id", f.rule_id},
                {"category", f.category},
                {"severity", f.severity},
                {"confidence", f.confidence},
                {"title", f.title},
                {"summary", f.summary},
                {"evidence", f.evidence},
                {"suggestion", f.suggestion},
                {"jump_target", {
                    {"document_path", f.jump_target.document_path},
                    {"item_uuid", f.jump_target.item_uuid},
                    {"ref_des", f.jump_target.ref_des},
                    {"pin_number", f.jump_target.pin_number},
                    {"net_name", f.jump_target.net_name},
                    {"x_mm", f.jump_target.x_mm},
                    {"y_mm", f.jump_target.y_mm},
                }},
            });
        }
        ai_obj["findings"] = std::move(find_arr);
    }

    json diags = json::array();
    for (const auto& e : board.Entries())
    {
        diags.push_back({
            {"source", std::string(lixteen::workbench::DiagnosticSourceLabel(e.source))},
            {"severity", std::string(lixteen::workbench::DiagnosticSeverityLabel(e.severity))},
            {"code", e.code},
            {"title", e.title},
            {"detail", e.detail},
            {"location", e.location},
            {"target", {
                {"document", std::string(DocumentKindJsonLabel(e.target.document))},
                {"item_uuid", e.target.item_uuid},
                {"aux_item_uuid", e.target.aux_item_uuid},
                {"sheet_path", e.target.sheet_path},
                {"layer_id", e.target.layer_id},
                {"pos_x_iu", e.target.pos_x_iu},
                {"pos_y_iu", e.target.pos_y_iu},
            }},
        });
    }

    json root = {
        {"generator", "Lixteen EDA"},
        {"version", std::string(lixteen::kVersion)},
        {"base_kicad_version", std::string(lixteen::kBaseKiCadVersion)},
        {"project_name", std::string(project_name)},
        {"spec_id", std::string(kReviewSpecId)},
        {"spec_version", std::string(kReviewSpecVersion)},
        {"counts", {
            {"all", countsToJson(board.Counts())},
            {"erc", countsToJson(board.Counts(lixteen::workbench::DiagnosticSource::Erc))},
            {"drc", countsToJson(board.Counts(lixteen::workbench::DiagnosticSource::Drc))},
            {"import", countsToJson(board.Counts(lixteen::workbench::DiagnosticSource::Import))},
            {"ai_check", countsToJson(board.Counts(lixteen::workbench::DiagnosticSource::AiCheck))},
            {"system", countsToJson(board.Counts(lixteen::workbench::DiagnosticSource::System))},
        }},
        {"ai_review", std::move(ai_obj)},
        {"diagnostics", std::move(diags)},
    };

    return root.dump(2) + "\n";
}

}  // namespace lixteen::ai
