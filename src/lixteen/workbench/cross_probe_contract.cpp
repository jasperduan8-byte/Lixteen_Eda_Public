#include <lixteen/contracts/cross_probe_contract.h>

#include <cctype>
#include <sstream>

namespace lixteen::contracts
{
namespace
{

std::string_view TrimView(std::string_view aSv)
{
    while (!aSv.empty() && std::isspace(static_cast<unsigned char>(aSv.front())))
    {
        aSv.remove_prefix(1);
    }
    while (!aSv.empty() && std::isspace(static_cast<unsigned char>(aSv.back())))
    {
        aSv.remove_suffix(1);
    }
    return aSv;
}

// KiCad CTX_IPC escaping (matches engine/kicad/common/string_utils.cpp EscapeString(..., CTX_IPC)).
std::string EscapeKicadIpcToken(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size() + 8);
    for (char ch : aText)
    {
        if (ch == '/')
        {
            out += "{slash}";
        }
        else if (ch == ',')
        {
            out += "{comma}";
        }
        else if (ch == '"')
        {
            out += "{dblquote}";
        }
        else
        {
            out.push_back(ch);
        }
    }
    return out;
}

std::string UnescapeKicadIpcToken(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size());
    for (size_t i = 0; i < aText.size(); ++i)
    {
        if (aText[i] == '{')
        {
            const size_t closePos = aText.find('}', i + 1);
            if (closePos != std::string_view::npos)
            {
                const std::string_view tok = aText.substr(i + 1, closePos - i - 1);
                if (tok == "slash")
                {
                    out.push_back('/');
                    i = closePos;
                    continue;
                }
                if (tok == "comma")
                {
                    out.push_back(',');
                    i = closePos;
                    continue;
                }
                if (tok == "dblquote")
                {
                    out.push_back('"');
                    i = closePos;
                    continue;
                }
                if (tok == "backslash")
                {
                    out.push_back('\\');
                    i = closePos;
                    continue;
                }
                if (tok == "colon")
                {
                    out.push_back(':');
                    i = closePos;
                    continue;
                }
                if (tok == "space")
                {
                    out.push_back(' ');
                    i = closePos;
                    continue;
                }
                if (tok == "brace")
                {
                    out.push_back('{');
                    i = closePos;
                    continue;
                }
            }
        }
        else if (aText[i] == '\\' && i + 1 < aText.size())
        {
            out.push_back(aText[++i]);
            continue;
        }
        out.push_back(aText[i]);
    }
    return out;
}

std::string EscapeIpcToken(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size() + 4);
    for (char ch : aText)
    {
        if (ch == '\\' || ch == ',' || ch == '/' || ch == '"' || ch == ';' || ch == '=')
        {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

std::string UnescapeToken(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size());
    bool escaped = false;
    for (char ch : aText)
    {
        if (escaped)
        {
            out.push_back(ch);
            escaped = false;
        }
        else if (ch == '\\')
        {
            escaped = true;
        }
        else
        {
            out.push_back(ch);
        }
    }
    if (escaped)
    {
        out.push_back('\\');
    }
    return out;
}

std::vector<std::string> SplitEscaped(std::string_view aText, char aDelim)
{
    std::vector<std::string> parts;
    std::string              cur;
    bool                     escaped = false;
    for (char ch : aText)
    {
        if (escaped)
        {
            cur.push_back('\\');
            cur.push_back(ch);
            escaped = false;
        }
        else if (ch == '\\')
        {
            escaped = true;
        }
        else if (ch == aDelim)
        {
            parts.push_back(std::move(cur));
            cur.clear();
        }
        else
        {
            cur.push_back(ch);
        }
    }
    if (escaped)
    {
        cur.push_back('\\');
    }
    parts.push_back(std::move(cur));
    return parts;
}

std::string TargetKindToString(CrossProbeTargetKind aKind)
{
    switch (aKind)
    {
    case CrossProbeTargetKind::Footprint: return "footprint";
    case CrossProbeTargetKind::Symbol: return "symbol";
    case CrossProbeTargetKind::Pad: return "pad";
    case CrossProbeTargetKind::Pin: return "pin";
    case CrossProbeTargetKind::Net: return "net";
    case CrossProbeTargetKind::Clear: return "clear";
    case CrossProbeTargetKind::None:
    default: return "none";
    }
}

CrossProbeTargetKind ParseTargetKind(std::string_view aText)
{
    if (aText == "footprint") return CrossProbeTargetKind::Footprint;
    if (aText == "symbol") return CrossProbeTargetKind::Symbol;
    if (aText == "pad") return CrossProbeTargetKind::Pad;
    if (aText == "pin") return CrossProbeTargetKind::Pin;
    if (aText == "net") return CrossProbeTargetKind::Net;
    if (aText == "clear") return CrossProbeTargetKind::Clear;
    return CrossProbeTargetKind::None;
}

}  // namespace

bool IsClear3DCrossProbePayload(std::string_view aPayload) noexcept
{
    const std::string_view trimmed = TrimView(aPayload);
    if (trimmed.rfind(kMailPrefixClear3D, 0) == 0)
    {
        return true;
    }
    if (trimmed == kMailPrefixClear3DBare)
    {
        return true;
    }
    if (trimmed.size() > kMailPrefixClear3DBare.size() &&
        trimmed.rfind(kMailPrefixClear3DBare, 0) == 0 &&
        std::isspace(static_cast<unsigned char>(trimmed[kMailPrefixClear3DBare.size()])))
    {
        return true;
    }
    return false;
}

bool Is3DOnlyCrossProbePayload(std::string_view aPayload) noexcept
{
    const std::string_view trimmed = TrimView(aPayload);
    return trimmed.rfind(kMailPrefixNet3D, 0) == 0 || IsClear3DCrossProbePayload(trimmed);
}

std::string EncodeSelectMail(const CrossProbeSelectMessage& aMsg)
{
    std::string out(kMailPrefixSelect);
    out.push_back(' ');
    out.push_back(aMsg.force_focus ? '1' : '0');
    out.push_back(',');

    bool first = true;
    for (const auto& tok : aMsg.tokens)
    {
        if (tok.ref.empty())
        {
            continue;
        }
        if (!first)
        {
            out.push_back(',');
        }
        first = false;

        if ((tok.kind == CrossProbeTargetKind::Pad || tok.kind == CrossProbeTargetKind::Pin) &&
            !tok.pin_or_pad.empty())
        {
            out.push_back('P');
            out += EscapeKicadIpcToken(tok.ref);
            out.push_back('/');
            out += EscapeKicadIpcToken(tok.pin_or_pad);
        }
        else
        {
            out.push_back('F');
            out += EscapeKicadIpcToken(tok.ref);
        }
    }
    return out;
}

std::optional<CrossProbeSelectMessage> DecodeSelectMail(std::string_view aPayload)
{
    aPayload = TrimView(aPayload);
    if (aPayload.rfind(kMailPrefixSelect, 0) != 0)
    {
        return std::nullopt;
    }

    std::string_view body = TrimView(aPayload.substr(kMailPrefixSelect.size()));
    if (body.empty())
    {
        return std::nullopt;
    }

    const auto parts = SplitEscaped(body, ',');
    if (parts.empty())
    {
        return std::nullopt;
    }

    const std::string_view focusFlag = TrimView(parts[0]);
    if (focusFlag != "0" && focusFlag != "1")
    {
        return std::nullopt;
    }

    CrossProbeSelectMessage msg;
    msg.force_focus = (focusFlag == "1");

    for (size_t i = 1; i < parts.size(); ++i)
    {
        const std::string_view rawTok = TrimView(parts[i]);
        if (rawTok.size() < 2)
        {
            continue;
        }
        const char             prefix = rawTok.front();
        const std::string_view rest   = rawTok.substr(1);
        if (prefix == 'F')
        {
            msg.tokens.push_back(CrossProbeSelectToken{
                CrossProbeTargetKind::Footprint,
                UnescapeKicadIpcToken(rest),
                {},
            });
        }
        else if (prefix == 'P')
        {
            const auto slashParts = SplitEscaped(rest, '/');
            if (slashParts.size() >= 2)
            {
                msg.tokens.push_back(CrossProbeSelectToken{
                    CrossProbeTargetKind::Pad,
                    UnescapeKicadIpcToken(slashParts[0]),
                    UnescapeKicadIpcToken(slashParts[1]),
                });
            }
            else if (!slashParts.empty())
            {
                msg.tokens.push_back(CrossProbeSelectToken{
                    CrossProbeTargetKind::Footprint,
                    UnescapeKicadIpcToken(slashParts[0]),
                    {},
                });
            }
        }
    }
    return msg;
}

std::string EncodeNetMail(std::string_view aNetName)
{
    std::string out(kMailPrefixNet);
    out += " \"";
    for (char ch : aNetName)
    {
        if (ch == '\\' || ch == '"')
        {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

std::optional<std::string> DecodeNetMail(std::string_view aPayload)
{
    aPayload = TrimView(aPayload);
    if (aPayload.rfind(kMailPrefixNet, 0) != 0)
    {
        return std::nullopt;
    }
    std::string_view body = TrimView(aPayload.substr(kMailPrefixNet.size()));
    if (body.size() >= 2 && body.front() == '"' && body.back() == '"')
    {
        return UnescapeToken(body.substr(1, body.size() - 2));
    }
    return std::string(body);
}

std::string EncodeNet3DMail(std::string_view aNetListCsv)
{
    std::string out(kMailPrefixNet3D);
    out += " \"";
    for (char ch : aNetListCsv)
    {
        if (ch == '\\' || ch == '"')
        {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

std::optional<std::string> DecodeNet3DMail(std::string_view aPayload)
{
    aPayload = TrimView(aPayload);
    if (aPayload.rfind(kMailPrefixNet3D, 0) != 0)
    {
        return std::nullopt;
    }
    std::string_view body = TrimView(aPayload.substr(kMailPrefixNet3D.size()));
    if (body.size() >= 2 && body.front() == '"' && body.back() == '"')
    {
        return UnescapeToken(body.substr(1, body.size() - 2));
    }
    return std::string(body);
}

std::string EncodeClear3DMail()
{
    std::string out(kMailPrefixClear3D);
    out += " \"\"";
    return out;
}

std::string EncodePcbLocateMail(const CrossProbeLocateRequest& aReq)
{
    std::ostringstream oss;
    oss << kMailPrefixPcbLocate
        << "kind=" << TargetKindToString(aReq.kind)
        << ";ref=" << EscapeIpcToken(aReq.ref)
        << ";pin=" << EscapeIpcToken(aReq.pin_or_pad)
        << ";net=" << EscapeIpcToken(aReq.net_name)
        << ";zoom=" << (aReq.zoom_fit ? "1" : "0")
        << ";layer=" << (aReq.switch_layer ? "1" : "0")
        << ";sync3d=" << (aReq.sync_3d ? "1" : "0");
    return oss.str();
}

std::optional<CrossProbeLocateRequest> DecodePcbLocateMail(std::string_view aPayload)
{
    aPayload = TrimView(aPayload);
    if (aPayload.rfind(kMailPrefixPcbLocate, 0) != 0)
    {
        return std::nullopt;
    }

    const std::string_view body  = aPayload.substr(kMailPrefixPcbLocate.size());
    const auto             parts = SplitEscaped(body, ';');

    CrossProbeLocateRequest req;
    bool                    foundAnyKey = false;
    for (const std::string& kvRaw : parts)
    {
        const auto kv = SplitEscaped(kvRaw, '=');
        if (kv.size() < 2)
        {
            continue;
        }
        const std::string_view key = TrimView(kv[0]);
        const std::string      val = UnescapeToken(kv[1]);
        foundAnyKey                = true;
        if (key == "kind")
        {
            req.kind = ParseTargetKind(val);
        }
        else if (key == "ref")
        {
            req.ref = val;
        }
        else if (key == "pin")
        {
            req.pin_or_pad = val;
        }
        else if (key == "net")
        {
            req.net_name = val;
        }
        else if (key == "zoom")
        {
            req.zoom_fit = (val != "0");
        }
        else if (key == "layer")
        {
            req.switch_layer = (val != "0");
        }
        else if (key == "sync3d")
        {
            req.sync_3d = (val != "0");
        }
    }

    if (!foundAnyKey)
    {
        return std::nullopt;
    }
    return req;
}

}  // namespace lixteen::contracts
