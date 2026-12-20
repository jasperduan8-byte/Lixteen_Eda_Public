#pragma once

#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"
#include "lixteen/util/win_utf8.h"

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

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace lixteen::ai::detail
{

using json = nlohmann::json;

using lixteen::util::EndsWithInsensitiveAscii;
using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;
#ifdef _WIN32
using lixteen::util::Utf8ToWide;
using lixteen::util::WideToUtf8;
#endif

inline std::string SafeJsonStr(const json& obj, const char* key, std::string def = {})
{
    if (!obj.is_object() || !key)
    {
        return def;
    }
    const auto it = obj.find(key);
    if (it != obj.end() && it->is_string())
    {
        return it->get<std::string>();
    }
    return def;
}

inline int ClampJsonInt(const json& obj, const char* key, int def, int lo, int hi)
{
    if (!obj.is_object() || !key)
    {
        return def;
    }
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_number())
    {
        return def;
    }
    const double v = it->get<double>();
    if (!std::isfinite(v))
    {
        return def;
    }
    return static_cast<int>(std::clamp(v, static_cast<double>(lo), static_cast<double>(hi)));
}

inline std::string DefaultModelForProvider(AiProviderKind provider)
{
    switch (provider)
    {
        case AiProviderKind::GoogleGemini:
            return "gemini-4-carbon";
        case AiProviderKind::AntigravityDesktop:
            return "antigravity-desktop";
        case AiProviderKind::CodexCli:
            return "auto";
        case AiProviderKind::DeepSeek:
            return "deepseek-v4.1";
        case AiProviderKind::OpenAiCompatible:
            return "gpt-4.1";
        case AiProviderKind::AnthropicClaude:
            return "claude-sonnet-4-20250514";
    }
    return "default";
}

// Implemented in ai_reference_policy.cpp
std::string SanitizeValidUtf8(std::string_view input);
bool IsSafePublicHttpUrl(std::string_view url, std::string* err_out = nullptr);

enum class LlmTurnOutcome
{
    ContinueToolRound,
    FinalText,
    ProtocolError,
};

struct LlmTurnStep
{
    LlmTurnOutcome outcome = LlmTurnOutcome::ProtocolError;
    std::string    final_text;
    std::string    error_message;
    int            tool_calls_executed = 0;
};

// Shared OpenAI / DeepSeek / Anthropic response parser and multi-turn tool dispatcher.
// invoke_tool(call_id, tool_name, args_json) -> serialized tool content JSON.
template <typename ToolExecutorFn>
inline LlmTurnStep StepLlmDialectTurn(const json&      resp_json,
                                        bool             is_anthropic,
                                        bool             allow_tools,
                                        json&            messages,
                                        ToolExecutorFn&& invoke_tool)
{
    LlmTurnStep step;
    if (!resp_json.is_object())
    {
        step.error_message = "AI 接口返回内容不是有效 JSON。";
        return step;
    }

    if (is_anthropic)
    {
        const auto cIt = resp_json.find("content");
        if (cIt == resp_json.end() || !cIt->is_array())
        {
            step.error_message = "Anthropic 响应缺少 content 数组。";
            return step;
        }
        const json& content_arr = *cIt;
        json        tool_uses   = json::array();
        std::string text_accum;

        for (const auto& blk : content_arr)
        {
            if (!blk.is_object())
            {
                continue;
            }
            const std::string btype = SafeJsonStr(blk, "type");
            if (btype == "tool_use")
            {
                tool_uses.push_back(blk);
            }
            else if (btype == "text")
            {
                text_accum += SafeJsonStr(blk, "text");
            }
        }

        if (!tool_uses.empty() && allow_tools)
        {
            messages.push_back({{"role", "assistant"}, {"content", content_arr}});
            json tool_results = json::array();
            for (const auto& tu : tool_uses)
            {
                const std::string tid   = SafeJsonStr(tu, "id");
                const std::string tname = SafeJsonStr(tu, "name");
                const auto        inIt  = tu.find("input");
                const std::string targs =
                    (inIt != tu.end() && !inIt->is_null()) ? inIt->dump() : std::string("{}");
                const std::string tool_out = invoke_tool(tid, tname, targs);
                ++step.tool_calls_executed;
                tool_results.push_back({
                    {"type", "tool_result"},
                    {"tool_use_id", tid},
                    {"content", tool_out},
                });
            }
            messages.push_back({{"role", "user"}, {"content", tool_results}});
            step.outcome = LlmTurnOutcome::ContinueToolRound;
            return step;
        }

        step.outcome    = LlmTurnOutcome::FinalText;
        step.final_text = std::move(text_accum);
        return step;
    }

    // OpenAI / DeepSeek chat completions dialect
    const auto choicesIt = resp_json.find("choices");
    if (choicesIt == resp_json.end() || !choicesIt->is_array() || choicesIt->empty() ||
        !(*choicesIt)[0].is_object())
    {
        step.error_message = "模型响应缺少 choices 字段。";
        return step;
    }

    const auto msgIt = (*choicesIt)[0].find("message");
    if (msgIt == (*choicesIt)[0].end() || !msgIt->is_object())
    {
        step.error_message = "模型响应 choices[0].message 无效。";
        return step;
    }
    const json& msg = *msgIt;

    if (const auto tcsIt = msg.find("tool_calls");
        tcsIt != msg.end() && tcsIt->is_array() && !tcsIt->empty() && allow_tools)
    {
        json assistant_msg = {
            {"role", "assistant"},
            {"content", msg.contains("content") && !msg["content"].is_null() ? msg["content"] : json("")},
            {"tool_calls", *tcsIt},
        };
        // Preserve DeepSeek reasoning_content across multi-turn tool calls when present.
        if (msg.contains("reasoning_content") && !msg["reasoning_content"].is_null())
        {
            assistant_msg["reasoning_content"] = msg["reasoning_content"];
        }
        messages.push_back(std::move(assistant_msg));

        for (const auto& tc : *tcsIt)
        {
            if (!tc.is_object())
            {
                continue;
            }
            const std::string tc_id = SafeJsonStr(tc, "id");
            const auto        fnIt  = tc.find("function");
            const json&       fn    = (fnIt != tc.end() && fnIt->is_object()) ? *fnIt : json::object();
            const std::string fname = SafeJsonStr(fn, "name");
            std::string       fargs = "{}";
            if (const auto faIt = fn.find("arguments"); faIt != fn.end() && !faIt->is_null())
            {
                fargs = faIt->is_string() ? faIt->get<std::string>() : faIt->dump();
            }
            const std::string tool_out = invoke_tool(tc_id, fname, fargs);
            ++step.tool_calls_executed;
            messages.push_back({
                {"role", "tool"},
                {"tool_call_id", tc_id},
                {"content", tool_out},
            });
        }
        step.outcome = LlmTurnOutcome::ContinueToolRound;
        return step;
    }

    step.outcome = LlmTurnOutcome::FinalText;
    if (msg.contains("content") && msg["content"].is_string())
    {
        step.final_text = msg["content"].get<std::string>();
    }
    return step;
}

}  // namespace lixteen::ai::detail
