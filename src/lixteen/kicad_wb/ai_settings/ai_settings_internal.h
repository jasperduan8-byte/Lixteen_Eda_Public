#pragma once

#include "kicad_wb/lixteen_ai_settings_dialog.h"
#include "kicad_wb/lixteen_ai_http_curl.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/agent/mcp_prompt_catalog.h"
#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/util/str.h"
#include "lixteen/workspace/git_server_manager.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/dirdlg.h>
#include <wx/display.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/weakref.h>


namespace lixteen::wb::ai_settings_detail
{
using lixteen::wb::SafeUtf8;
inline std::string TrimAsciiStr(std::string_view s) { return lixteen::util::TrimAscii(s); }

struct CuratedModelPreset
{
    lixteen::ai::AiProviderKind provider;
    const char*                 display_name;
    const char*                 model_id;
    const char*                 default_base_url;
    const char*                 hint;
};

inline constexpr std::array<CuratedModelPreset, 20> kCuratedModels = {{
    {lixteen::ai::AiProviderKind::GoogleGemini, "Gemini 4 Carbon (旗舰推理)", "gemini-4-carbon",
     "https://generativelanguage.googleapis.com/v1beta/openai", "推荐"},
    {lixteen::ai::AiProviderKind::GoogleGemini, "Gemini 4 Neon (均衡高速)", "gemini-4-neon",
     "https://generativelanguage.googleapis.com/v1beta/openai", ""},
    {lixteen::ai::AiProviderKind::GoogleGemini, "Gemini 4 Hydrogen (极速执行)", "gemini-4-hydrogen",
     "https://generativelanguage.googleapis.com/v1beta/openai", ""},
    {lixteen::ai::AiProviderKind::GoogleGemini, "Gemini 4 Argon (前沿推理)", "gemini-4-argon",
     "https://generativelanguage.googleapis.com/v1beta/openai", ""},
    {lixteen::ai::AiProviderKind::DeepSeek, "DeepSeek V4.1 (旗舰均衡)", "deepseek-v4.1",
     "https://api.deepseek.com/v1", "推荐"},
    {lixteen::ai::AiProviderKind::DeepSeek, "DeepSeek V4.1 Reasoner (深度推理)", "deepseek-v4.1-reasoner",
     "https://api.deepseek.com/v1", "推理"},
    {lixteen::ai::AiProviderKind::DeepSeek, "DeepSeek V4 (通用)", "deepseek-v4",
     "https://api.deepseek.com/v1", ""},
    {lixteen::ai::AiProviderKind::DeepSeek, "DeepSeek Reasoner (R1)", "deepseek-reasoner",
     "https://api.deepseek.com/v1", ""},
    {lixteen::ai::AiProviderKind::DeepSeek, "DeepSeek Chat (V3)", "deepseek-chat",
     "https://api.deepseek.com/v1", ""},
    {lixteen::ai::AiProviderKind::AnthropicClaude, "Claude Opus 4 (旗舰深度)", "claude-opus-4-20250514",
     "https://api.anthropic.com/v1", ""},
    {lixteen::ai::AiProviderKind::AnthropicClaude, "Claude Sonnet 4.5 (工程推荐)", "claude-sonnet-4-5",
     "https://api.anthropic.com/v1", "推荐"},
    {lixteen::ai::AiProviderKind::AnthropicClaude, "Claude Sonnet 4", "claude-sonnet-4-20250514",
     "https://api.anthropic.com/v1", ""},
    {lixteen::ai::AiProviderKind::AnthropicClaude, "Claude Haiku 4.5 (极速轻量)", "claude-haiku-4-5",
     "https://api.anthropic.com/v1", ""},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-6.3-Astra (最新旗舰)", "gpt-6.3-astra",
     "https://api.openai.com/v1", "推荐"},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-6.2-Astra", "gpt-6.2-astra",
     "https://api.openai.com/v1", ""},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-6.2-Sol (高速均衡)", "gpt-6.2-sol",
     "https://api.openai.com/v1", "高速"},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-6.1 Terra", "gpt-6.1-terra",
     "https://api.openai.com/v1", ""},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-5.4", "gpt-5.4",
     "https://api.openai.com/v1", ""},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-4.1", "gpt-4.1",
     "https://api.openai.com/v1", ""},
    {lixteen::ai::AiProviderKind::OpenAiCompatible, "OpenAI GPT-4o", "gpt-4o",
     "https://api.openai.com/v1", ""},
}};

inline std::string EffortShortLabelZh(std::string_view aEffort)
{
    if (aEffort == "low") return "轻量";
    if (aEffort == "medium") return "均衡";
    if (aEffort == "xhigh") return "超深";
    if (aEffort == "max") return "Max";
    if (aEffort == "ultra") return "Ultra";
    if (aEffort == "persistent") return "Persistent";
    return "深度";
}

inline std::string EffortLabelForProvider(
    lixteen::ai::AiProviderKind aProvider,
    std::string_view            aModel,
    std::string_view            aEffort)
{
    if (lixteen::ai::IsOpenAiOrCodexModel(aProvider, aModel))
    {
        return lixteen::ai::FormatOpenAiEffortLabel(aEffort, true);
    }
    return EffortShortLabelZh(aEffort);
}

inline int EffortSegmentIndex(std::string_view aEffort)
{
    if (aEffort == "low") return 0;
    if (aEffort == "medium") return 1;
    if (aEffort == "xhigh") return 3;
    return 2;
}

inline const char* EffortSlugAtIndex(int aIdx)
{
    switch (aIdx)
    {
        case 0: return "low";
        case 1: return "medium";
        case 3: return "xhigh";
        case 2:
        default: return "high";
    }
}

inline const char* DefaultBaseUrlForDirectProvider(lixteen::ai::AiProviderKind aProvider)
{
    switch (aProvider)
    {
        case lixteen::ai::AiProviderKind::GoogleGemini:
            return "https://generativelanguage.googleapis.com/v1beta/openai";
        case lixteen::ai::AiProviderKind::DeepSeek:
            return "https://api.deepseek.com/v1";
        case lixteen::ai::AiProviderKind::OpenAiCompatible:
            return "https://api.openai.com/v1";
        case lixteen::ai::AiProviderKind::AnthropicClaude:
            return "https://api.anthropic.com/v1";
        case lixteen::ai::AiProviderKind::AntigravityDesktop:
        case lixteen::ai::AiProviderKind::CodexCli:
            break;
    }
    return "https://generativelanguage.googleapis.com/v1beta/openai";
}

inline const char* DefaultModelForDirectProvider(lixteen::ai::AiProviderKind aProvider)
{
    switch (aProvider)
    {
        case lixteen::ai::AiProviderKind::GoogleGemini:
            return "gemini-4-carbon";
        case lixteen::ai::AiProviderKind::DeepSeek:
            return "deepseek-v4.1";
        case lixteen::ai::AiProviderKind::OpenAiCompatible:
            return "gpt-6.3-astra";
        case lixteen::ai::AiProviderKind::AnthropicClaude:
            return "claude-sonnet-4-5";
        case lixteen::ai::AiProviderKind::AntigravityDesktop:
        case lixteen::ai::AiProviderKind::CodexCli:
            break;
    }
    return "gemini-4-carbon";
}

inline const char* DefaultDirectComplexModelForProvider(lixteen::ai::AiProviderKind aProvider)
{
    switch (aProvider)
    {
        case lixteen::ai::AiProviderKind::DeepSeek:
            return "deepseek-v4.1-reasoner";
        case lixteen::ai::AiProviderKind::AnthropicClaude:
            return "claude-sonnet-4-5";
        case lixteen::ai::AiProviderKind::OpenAiCompatible:
            return "gpt-6.3-astra";
        case lixteen::ai::AiProviderKind::GoogleGemini:
        default:
            return "gemini-4-carbon";
    }
}

inline const char* DefaultDirectSimpleModelForProvider(lixteen::ai::AiProviderKind aProvider)
{
    switch (aProvider)
    {
        case lixteen::ai::AiProviderKind::DeepSeek:
            return "deepseek-v4.1";
        case lixteen::ai::AiProviderKind::AnthropicClaude:
            return "claude-haiku-4-5";
        case lixteen::ai::AiProviderKind::OpenAiCompatible:
            return "gpt-6.2-sol";
        case lixteen::ai::AiProviderKind::GoogleGemini:
        default:
            return "gemini-4-hydrogen";
    }
}

inline std::string ProviderKeyStatusShortTag(lixteen::ai::AiProviderKind aProvider)
{
    const auto st = lixteen::ai::GetProviderApiKeyStatus(aProvider);
    if (st == lixteen::ai::ModelApiKeyStatus::Enabled)
    {
        return "● 已启用";
    }
    if (st == lixteen::ai::ModelApiKeyStatus::Disabled)
    {
        return "○ 已禁用";
    }
    return "未配密钥";
}

}  // namespace lixteen::wb::ai_settings_detail
