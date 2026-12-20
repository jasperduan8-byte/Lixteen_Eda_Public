#pragma once

#include "lixteen/agent/agent_core.h"
#include "lixteen/util/str.h"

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

#include <string_view>

namespace lixteen::agent::agent_detail
{

using json = nlohmann::json;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

inline json ParseJsonObjectOrEmpty(std::string_view text)
{
    json j = json::parse(text.begin(), text.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return json::object();
    }
    return j;
}

}  // namespace lixteen::agent::agent_detail
