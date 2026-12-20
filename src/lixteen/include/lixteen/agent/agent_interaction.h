#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{

struct ChoiceOptionItem
{
    std::string label;        // Crisp clickable chip/option label
    std::string detail;       // Optional secondary explanation / tooltip
    std::string value;        // Text submitted when chosen (defaults to label)
    bool        recommended = false;
};

struct ChoiceQuestionGroup
{
    std::string                   id;
    std::string                   title;
    bool                          multi_select = false;
    std::vector<ChoiceOptionItem> options;
};

struct ParsedAgentChoices
{
    std::string                      cleaned_reply;
    std::string                      summary_title;
    std::vector<ChoiceQuestionGroup> questions;
    bool                             from_structured_block = false;
};

// Extract interactive confirmation choices from an assistant reply.
// Priority 1: explicit ```lixteen-choices ... ``` JSON block (stripped from cleaned_reply).
// Priority 2: smart Markdown fallback parser for confirmation questions ("请确认", "二选一", "还是", "?").
ParsedAgentChoices ExtractInteractiveChoicesFromReply(std::string_view aReplyText);

// Format user-clicked selections (+ optional freeform note) into a concise follow-up prompt.
std::string FormatChoiceSelectionsPrompt(
    const ParsedAgentChoices&            aParsed,
    const std::vector<std::vector<int>>& aSelectedIndices,
    std::string_view                     aCustomNote = {});

// Build an integrated prompt when the user sends a new instruction while the AI is already running.
std::string BuildIntegratedSteeringPrompt(
    std::string_view                aInFlightPrompt,
    std::string_view                aNewUserPrompt,
    const std::vector<std::string>& aPendingQueuedPrompts = {});

}  // namespace lixteen::agent
