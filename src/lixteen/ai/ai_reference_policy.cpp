#include "ai/ai_internal.h"
#include "lixteen/workspace/git_server_manager.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>
#if defined(LIXTEEN_HAS_ZLIB) && LIXTEEN_HAS_ZLIB
#include <zlib.h>
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <iconv.h>
#endif

namespace lixteen::ai
{
namespace detail
{
std::string SanitizeValidUtf8(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    std::size_t i = 0;
    while (i < input.size())
    {
        const unsigned char b0 = static_cast<unsigned char>(input[i]);
        if (b0 < 0x80)
        {
            if (b0 >= 0x20 || b0 == '\n' || b0 == '\r' || b0 == '\t')
            {
                out.push_back(static_cast<char>(b0));
            }
            ++i;
            continue;
        }
        std::size_t seqLen = 0;
        if ((b0 & 0xE0) == 0xC0 && b0 >= 0xC2)
        {
            seqLen = 2;
        }
        else if ((b0 & 0xF0) == 0xE0)
        {
            seqLen = 3;
        }
        else if ((b0 & 0xF8) == 0xF0 && b0 <= 0xF4)
        {
            seqLen = 4;
        }
        if (seqLen > 0 && i + seqLen <= input.size())
        {
            bool valid = true;
            for (std::size_t k = 1; k < seqLen; ++k)
            {
                const unsigned char bk = static_cast<unsigned char>(input[i + k]);
                if ((bk & 0xC0) != 0x80)
                {
                    valid = false;
                    break;
                }
            }
            if (valid)
            {
                out.append(input.substr(i, seqLen));
                i += seqLen;
                continue;
            }
        }
        out.push_back(' ');
        ++i;
    }
    return out;
}
}  // namespace detail

namespace
{
using namespace lixteen::ai::detail;
inline std::string RefPolicyJsonStr(const json& args, const char* key) { return SafeJsonStr(args, key); }
inline int RefPolicyJsonInt(const json& args, const char* key, int def, int lo, int hi) { return ClampJsonInt(args, key, def, lo, hi); }
std::string SliceUtf8Window(
    std::string_view text,
    int              page_offset,
    int              max_chars,
    bool&            out_truncated)
{
    const std::size_t start = static_cast<std::size_t>((std::max)(0, page_offset));
    const std::size_t limit = static_cast<std::size_t>(std::clamp(max_chars, 256, 60000));
    if (start >= text.size())
    {
        out_truncated = false;
        return {};
    }
    std::size_t s = start;
    while (s < text.size() && (static_cast<unsigned char>(text[s]) & 0xC0) == 0x80)
    {
        ++s;
    }
    std::size_t e = (std::min)(text.size(), s + limit);
    out_truncated = (e < text.size());
    while (e > s && e < text.size() && (static_cast<unsigned char>(text[e]) & 0xC0) == 0x80)
    {
        --e;
    }
    return std::string(text.substr(s, e - s));
}

bool IsUtf8StrictlyValid(std::string_view s)
{
    std::size_t i = 0;
    while (i < s.size())
    {
        const unsigned char b0 = static_cast<unsigned char>(s[i]);
        if (b0 < 0x80)
        {
            ++i;
            continue;
        }
        std::size_t seqLen = 0;
        if ((b0 & 0xE0) == 0xC0 && b0 >= 0xC2)
        {
            seqLen = 2;
        }
        else if ((b0 & 0xF0) == 0xE0)
        {
            seqLen = 3;
        }
        else if ((b0 & 0xF8) == 0xF0 && b0 <= 0xF4)
        {
            seqLen = 4;
        }
        else
        {
            return false;
        }
        if (i + seqLen > s.size())
        {
            return false;
        }
        for (std::size_t k = 1; k < seqLen; ++k)
        {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80)
            {
                return false;
            }
        }
        i += seqLen;
    }
    return true;
}

std::string DecodeFileBytesToUtf8(std::string_view raw)
{
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF)
    {
        return SanitizeValidUtf8(raw.substr(3));
    }
    auto decodeUtf16ToUtf8 = [](std::string_view bytes, bool littleEndian) -> std::string {
        std::string out;
        out.reserve(bytes.size());
        auto appendCodePoint = [&](std::uint32_t cp) {
            if (cp <= 0x7FU)
            {
                out.push_back(static_cast<char>(cp));
            }
            else if (cp <= 0x7FFU)
            {
                out.push_back(static_cast<char>(0xC0U | (cp >> 6)));
                out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
            }
            else if (cp <= 0xFFFFU)
            {
                out.push_back(static_cast<char>(0xE0U | (cp >> 12)));
                out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
                out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
            }
            else if (cp <= 0x10FFFFU)
            {
                out.push_back(static_cast<char>(0xF0U | (cp >> 18)));
                out.push_back(static_cast<char>(0x80U | ((cp >> 12) & 0x3FU)));
                out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
                out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
            }
        };
        const std::size_t units = bytes.size() / 2;
        for (std::size_t i = 0; i < units; ++i)
        {
            const unsigned char b0 = static_cast<unsigned char>(bytes[i * 2]);
            const unsigned char b1 = static_cast<unsigned char>(bytes[i * 2 + 1]);
            const std::uint16_t u  = littleEndian
                                         ? static_cast<std::uint16_t>(b0 | (b1 << 8))
                                         : static_cast<std::uint16_t>((b0 << 8) | b1);
            if (u >= 0xD800U && u <= 0xDBFFU && (i + 1) < units)
            {
                const unsigned char n0 = static_cast<unsigned char>(bytes[(i + 1) * 2]);
                const unsigned char n1 = static_cast<unsigned char>(bytes[(i + 1) * 2 + 1]);
                const std::uint16_t v  = littleEndian
                                             ? static_cast<std::uint16_t>(n0 | (n1 << 8))
                                             : static_cast<std::uint16_t>((n0 << 8) | n1);
                if (v >= 0xDC00U && v <= 0xDFFFU)
                {
                    const std::uint32_t cp =
                        0x10000U + ((static_cast<std::uint32_t>(u - 0xD800U) << 10) |
                                    static_cast<std::uint32_t>(v - 0xDC00U));
                    appendCodePoint(cp);
                    ++i;
                    continue;
                }
            }
            appendCodePoint(u);
        }
        return out;
    };

    if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF &&
        static_cast<unsigned char>(raw[1]) == 0xFE)
    {
        return SanitizeValidUtf8(decodeUtf16ToUtf8(raw.substr(2), true));
    }
    if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFE &&
        static_cast<unsigned char>(raw[1]) == 0xFF)
    {
        return SanitizeValidUtf8(decodeUtf16ToUtf8(raw.substr(2), false));
    }
    if (!IsUtf8StrictlyValid(raw))
    {
#ifdef _WIN32
        const int wlen = MultiByteToWideChar(
            CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
        if (wlen > 0)
        {
            std::wstring ws(static_cast<std::size_t>(wlen), L'\0');
            MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), ws.data(), wlen);
            return SanitizeValidUtf8(WideToUtf8(ws));
        }
#else
        auto tryIconv = [&](const char* fromEnc, bool ignoreErrors) -> std::string {
            iconv_t cd = ::iconv_open(ignoreErrors ? "UTF-8//IGNORE" : "UTF-8", fromEnc);
            if (cd == reinterpret_cast<iconv_t>(-1))
            {
                return {};
            }
            std::string out;
            out.reserve(raw.size() * 2 + 16);
            char*       inPtr  = const_cast<char*>(raw.data());
            std::size_t inLeft = raw.size();
            char        chunk[4096];
            bool        ok     = true;
            while (inLeft > 0)
            {
                char*       outPtr  = chunk;
                std::size_t outLeft = sizeof(chunk);
                const std::size_t rc = ::iconv(cd, &inPtr, &inLeft, &outPtr, &outLeft);
                const std::size_t produced = sizeof(chunk) - outLeft;
                if (produced > 0) out.append(chunk, produced);
                if (rc == static_cast<std::size_t>(-1))
                {
                    if (errno == E2BIG) continue;
                    if (ignoreErrors && (errno == EILSEQ || errno == EINVAL))
                    {
                        if (inLeft > 0)
                        {
                            ++inPtr;
                            --inLeft;
                            continue;
                        }
                    }
                    ok = false;
                    break;
                }
            }
            if (ok)
            {
                char*       outPtr  = chunk;
                std::size_t outLeft = sizeof(chunk);
                (void)::iconv(cd, nullptr, nullptr, &outPtr, &outLeft);
                const std::size_t produced = sizeof(chunk) - outLeft;
                if (produced > 0) out.append(chunk, produced);
            }
            ::iconv_close(cd);
            return (ok && !out.empty() && IsUtf8StrictlyValid(out)) ? out : std::string{};
        };
        static constexpr const char* kEncodings[] = {"GB18030", "GBK", "BIG5", "WINDOWS-1252"};
        for (const char* enc : kEncodings)
        {
            if (std::string dec = tryIconv(enc, false); !dec.empty())
            {
                return SanitizeValidUtf8(dec);
            }
        }
        for (const char* enc : kEncodings)
        {
            if (std::string dec = tryIconv(enc, true); !dec.empty())
            {
                return SanitizeValidUtf8(dec);
            }
        }
#endif
    }
    return SanitizeValidUtf8(raw);
}

std::string UrlEncodeComponent(std::string_view input)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string           out;
    out.reserve(input.size() * 2);
    for (unsigned char ch : input)
    {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~')
        {
            out.push_back(static_cast<char>(ch));
        }
        else if (ch == ' ')
        {
            out.push_back('+');
        }
        else
        {
            out.push_back('%');
            out.push_back(kHex[(ch >> 4) & 0x0F]);
            out.push_back(kHex[ch & 0x0F]);
        }
    }
    return out;
}

std::string UrlDecodeComponent(std::string_view input)
{
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        if (input[i] == '%' && i + 2 < input.size())
        {
            const int hi = hexVal(input[i + 1]);
            const int lo = hexVal(input[i + 2]);
            if (hi >= 0 && lo >= 0)
            {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        else if (input[i] == '+')
        {
            out.push_back(' ');
            continue;
        }
        out.push_back(input[i]);
    }
    return out;
}

std::string DecodeHtmlOrXmlEntities(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '&')
        {
            const std::size_t semi = s.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 10)
            {
                const std::string_view ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos" || ent == "#39") { out.push_back('\''); i = semi; continue; }
                if (ent == "nbsp" || ent == "#160") { out.push_back(' '); i = semi; continue; }
                if (!ent.empty() && ent[0] == '#')
                {
                    unsigned long cp = 0;
                    bool          ok = false;
                    if (ent.size() >= 2 && (ent[1] == 'x' || ent[1] == 'X'))
                    {
                        for (std::size_t k = 2; k < ent.size(); ++k)
                        {
                            const char c = ent[k];
                            cp <<= 4;
                            if (c >= '0' && c <= '9') cp |= static_cast<unsigned long>(c - '0');
                            else if (c >= 'a' && c <= 'f') cp |= static_cast<unsigned long>(c - 'a' + 10);
                            else if (c >= 'A' && c <= 'F') cp |= static_cast<unsigned long>(c - 'A' + 10);
                            else { cp = 0; break; }
                            ok = true;
                        }
                    }
                    else
                    {
                        for (std::size_t k = 1; k < ent.size(); ++k)
                        {
                            if (ent[k] >= '0' && ent[k] <= '9')
                            {
                                cp = cp * 10 + static_cast<unsigned long>(ent[k] - '0');
                                ok = true;
                            }
                            else
                            {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok && cp > 0 && cp <= 0x10FFFF)
                    {
                        if (cp < 0x80)
                        {
                            out.push_back(static_cast<char>(cp));
                        }
                        else if (cp < 0x800)
                        {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        else if (cp < 0x10000)
                        {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        else
                        {
                            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string ExtractHtmlTitle(std::string_view html)
{
    const std::string low = ToLowerAscii(html.substr(0, (std::min<std::size_t>)(html.size(), 32768)));
    const std::size_t o   = low.find("<title");
    if (o == std::string::npos) return {};
    const std::size_t gt = low.find('>', o);
    if (gt == std::string::npos) return {};
    const std::size_t c = low.find("</title>", gt + 1);
    if (c == std::string::npos || c <= gt + 1) return {};
    return TrimAscii(SanitizeValidUtf8(DecodeHtmlOrXmlEntities(html.substr(gt + 1, c - gt - 1))));
}

std::string StripHtmlToReadableText(std::string_view html)
{
    std::string low = ToLowerAscii(html);
    std::string cleaned;
    cleaned.reserve(html.size() / 2);

    std::size_t i = 0;
    while (i < html.size())
    {
        if (html[i] == '<')
        {
            if (low.compare(i, 7, "<script") == 0)
            {
                const std::size_t end = low.find("</script>", i + 7);
                i                     = (end == std::string::npos) ? html.size() : (end + 9);
                continue;
            }
            if (low.compare(i, 6, "<style") == 0)
            {
                const std::size_t end = low.find("</style>", i + 6);
                i                     = (end == std::string::npos) ? html.size() : (end + 8);
                continue;
            }
            if (low.compare(i, 9, "<noscript") == 0)
            {
                const std::size_t end = low.find("</noscript>", i + 9);
                i                     = (end == std::string::npos) ? html.size() : (end + 11);
                continue;
            }
            const std::size_t gt = html.find('>', i + 1);
            if (gt == std::string::npos)
            {
                break;
            }
            const std::string_view tag = std::string_view(low).substr(i + 1, gt - i - 1);
            if (tag.starts_with("br") || tag.starts_with("/p") || tag.starts_with("/div") ||
                tag.starts_with("/li") || tag.starts_with("/tr") || tag.starts_with("tr") ||
                tag.starts_with("/h") || tag.starts_with("li"))
            {
                cleaned.push_back('\n');
            }
            else if (tag.starts_with("td") || tag.starts_with("th"))
            {
                cleaned.push_back(' ');
            }
            i = gt + 1;
            continue;
        }
        cleaned.push_back(html[i]);
        ++i;
    }

    const std::string decoded = SanitizeValidUtf8(DecodeHtmlOrXmlEntities(cleaned));
    std::string       out;
    out.reserve(decoded.size());
    bool prevSpace = false;
    int  nlCount   = 0;
    for (char ch : decoded)
    {
        if (ch == '\r') continue;
        if (ch == '\n')
        {
            if (nlCount < 2)
            {
                out.push_back('\n');
                ++nlCount;
            }
            prevSpace = false;
        }
        else if (ch == ' ' || ch == '\t')
        {
            if (!prevSpace && nlCount == 0 && !out.empty())
            {
                out.push_back(' ');
            }
            else if (!prevSpace && nlCount > 0 && !out.empty() && out.back() != '\n')
            {
                out.push_back(' ');
            }
            prevSpace = true;
        }
        else
        {
            out.push_back(ch);
            prevSpace = false;
            nlCount   = 0;
        }
    }
    return TrimAscii(out);
}

// inet_aton-compatible parser: accepts 1-4 dot-separated parts in decimal, octal (leading 0)
// or hex (0x), e.g. 2130706433, 0x7f000001, 0177.1 -- all forms that resolve to an IPv4 address.
bool ParseInetAtonV4(std::string_view s, std::uint32_t& out)
{
    if (s.empty() || s.size() > 64)
    {
        return false;
    }
    std::uint64_t parts[4] = {};
    int           count    = 0;
    std::size_t   i        = 0;
    while (true)
    {
        if (count >= 4 || i >= s.size())
        {
            return false;
        }
        int base = 10;
        if (s[i] == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X'))
        {
            base = 16;
            i += 2;
        }
        else if (s[i] == '0' && i + 1 < s.size() && s[i + 1] != '.')
        {
            base = 8;
            ++i;
        }
        std::uint64_t v      = 0;
        bool          digits = (base == 8);  // a lone leading '0' already counted as digit
        while (i < s.size() && s[i] != '.')
        {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
            int        d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
            if (d < 0 || d >= base)
            {
                return false;
            }
            v = v * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(d);
            if (v > 0xFFFFFFFFull)
            {
                return false;
            }
            digits = true;
            ++i;
        }
        if (!digits)
        {
            return false;
        }
        parts[count++] = v;
        if (i >= s.size())
        {
            break;
        }
        ++i;  // skip '.'
    }
    std::uint64_t addr = 0;
    switch (count)
    {
    case 1: addr = parts[0]; break;
    case 2:
        if (parts[0] > 0xFF || parts[1] > 0xFFFFFF) return false;
        addr = (parts[0] << 24) | parts[1];
        break;
    case 3:
        if (parts[0] > 0xFF || parts[1] > 0xFF || parts[2] > 0xFFFF) return false;
        addr = (parts[0] << 24) | (parts[1] << 16) | parts[2];
        break;
    default:
        if (parts[0] > 0xFF || parts[1] > 0xFF || parts[2] > 0xFF || parts[3] > 0xFF) return false;
        addr = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
        break;
    }
    out = static_cast<std::uint32_t>(addr);
    return true;
}

bool IsNonPublicIpv4(std::uint32_t a)
{
    const unsigned o0 = (a >> 24) & 0xFFu;
    const unsigned o1 = (a >> 16) & 0xFFu;
    if (o0 == 0u || o0 == 10u || o0 == 127u) return true;
    if (o0 == 169u && o1 == 254u) return true;
    if (o0 == 172u && o1 >= 16u && o1 <= 31u) return true;
    if (o0 == 192u && o1 == 168u) return true;
    if (o0 == 192u && o1 == 0u && ((a >> 8) & 0xFFu) == 0u) return true;  // 192.0.0.0/24
    if (o0 == 100u && o1 >= 64u && o1 <= 127u) return true;               // CGNAT
    if (o0 == 198u && (o1 == 18u || o1 == 19u)) return true;              // benchmarking
    if (o0 >= 224u) return true;                                          // multicast / reserved
    return false;
}

bool IsNonPublicIpv6(const unsigned char b[16])
{
    bool allZeroPrefix = true;
    for (int i = 0; i < 15; ++i)
    {
        if (b[i] != 0) { allZeroPrefix = false; break; }
    }
    if (allZeroPrefix && (b[15] == 0 || b[15] == 1)) return true;  // :: and ::1
    if ((b[0] & 0xFE) == 0xFC) return true;                         // fc00::/7 ULA
    if (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) return true;         // fe80::/10 link-local
    if (b[0] == 0xFE && (b[1] & 0xC0) == 0xC0) return true;         // fec0::/10 site-local
    if (b[0] == 0xFF) return true;                                  // multicast
    const bool v4Mapped = std::all_of(b, b + 10, [](unsigned char x) { return x == 0; }) && b[10] == 0xFF && b[11] == 0xFF;
    const bool v4Compat = std::all_of(b, b + 12, [](unsigned char x) { return x == 0; });
    const bool nat64    = b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xFF && b[3] == 0x9B &&
                       std::all_of(b + 4, b + 12, [](unsigned char x) { return x == 0; });
    if (v4Mapped || v4Compat || nat64)
    {
        const std::uint32_t v4 = (static_cast<std::uint32_t>(b[12]) << 24) | (static_cast<std::uint32_t>(b[13]) << 16) |
                                 (static_cast<std::uint32_t>(b[14]) << 8) | static_cast<std::uint32_t>(b[15]);
        return IsNonPublicIpv4(v4);
    }
    return false;
}

bool IsPrivateOrLoopbackHost(std::string_view raw_host)
{
    std::string h = ToLowerAscii(TrimAscii(raw_host));
    if (h.empty()) return true;
    if (h.front() == '[' && h.back() == ']' && h.size() > 2)
    {
        h = h.substr(1, h.size() - 2);
    }
    while (!h.empty() && h.back() == '.')
    {
        h.pop_back();  // "localhost." style FQDN
    }
    if (h.empty() || h == "localhost" || h.ends_with(".localhost") || h.ends_with(".local") ||
        h.ends_with(".internal") || h.ends_with(".lan") || h.ends_with(".home.arpa"))
    {
        return true;
    }

    if (h.find(':') != std::string::npos)
    {
        // IPv6 literal (zone ids such as %eth0 are rejected outright).
        if (h.find('%') != std::string::npos)
        {
            return true;
        }
        unsigned char b[16] = {};
        if (inet_pton(AF_INET6, h.c_str(), b) != 1)
        {
            return true;  // unparsable literal: refuse
        }
        return IsNonPublicIpv6(b);
    }

    // Anything whose final label is numeric/hex is an IP literal for the resolver (inet_aton
    // semantics), so it must be classified numerically rather than treated as a hostname.
    const std::size_t lastDot   = h.rfind('.');
    const std::string lastLabel = (lastDot == std::string::npos) ? h : h.substr(lastDot + 1);
    const bool        numericish =
        !lastLabel.empty() &&
        (std::all_of(lastLabel.begin(), lastLabel.end(), [](char c) { return c >= '0' && c <= '9'; }) ||
         lastLabel.starts_with("0x"));
    if (numericish)
    {
        std::uint32_t v4 = 0;
        if (!ParseInetAtonV4(h, v4))
        {
            return true;
        }
        return IsNonPublicIpv4(v4);
    }
    return false;
}

using detail::IsSafePublicHttpUrl;
bool InflateZlibStream(std::string_view compressed, std::string& out)
{
    out.clear();
#if defined(LIXTEEN_HAS_ZLIB) && LIXTEEN_HAS_ZLIB
    auto runInflate = [&](int windowBits) -> bool {
        out.clear();
        z_stream zs{};
        if (inflateInit2(&zs, windowBits) != Z_OK)
        {
            return false;
        }
        zs.next_in  = reinterpret_cast<Bytef*>(const_cast<char*>(compressed.data()));
        zs.avail_in = static_cast<uInt>((std::min<std::size_t>)(compressed.size(), 16u * 1024u * 1024u));
        char buf[16384];
        int  rc = Z_OK;
        while (rc == Z_OK && out.size() < 4u * 1024u * 1024u)
        {
            zs.next_out  = reinterpret_cast<Bytef*>(buf);
            zs.avail_out = static_cast<uInt>(sizeof(buf));
            rc           = inflate(&zs, Z_NO_FLUSH);
            const std::size_t produced = sizeof(buf) - zs.avail_out;
            if (produced > 0)
            {
                out.append(buf, produced);
            }
            if (rc == Z_STREAM_END)
            {
                break;
            }
        }
        inflateEnd(&zs);
        return !out.empty() && (rc == Z_STREAM_END || rc == Z_OK || rc == Z_BUF_ERROR);
    };
    return runInflate(15 + 32) || runInflate(-15);
#else
    (void)compressed;
    return false;
#endif
}

std::string DecodePdfLiteralOrHexTokens(std::string_view stream_text)
{
    std::string out;
    out.reserve(stream_text.size() / 3);
    auto appendUtf8Codepoint = [&](unsigned int cp) {
        if (cp < 0x20 && cp != '\n' && cp != '\r' && cp != '\t') return;
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    };

    const bool hasBtEt = (stream_text.find("BT") != std::string_view::npos &&
                          stream_text.find("Tj") != std::string_view::npos) ||
                         stream_text.find("TJ") != std::string_view::npos;
    if (!hasBtEt)
    {
        return {};
    }

    std::size_t i = 0;
    while (i < stream_text.size())
    {
        if (stream_text[i] == '(')
        {
            ++i;
            int         depth = 1;
            std::string lit;
            while (i < stream_text.size() && depth > 0)
            {
                const char c = stream_text[i++];
                if (c == '\\' && i < stream_text.size())
                {
                    const char esc = stream_text[i++];
                    if (esc == 'n') lit.push_back('\n');
                    else if (esc == 'r') lit.push_back('\r');
                    else if (esc == 't') lit.push_back('\t');
                    else if (esc == '(' || esc == ')' || esc == '\\') lit.push_back(esc);
                    else if (esc >= '0' && esc <= '7')
                    {
                        unsigned int oct = static_cast<unsigned int>(esc - '0');
                        for (int k = 0; k < 2 && i < stream_text.size() && stream_text[i] >= '0' &&
                                            stream_text[i] <= '7';
                             ++k)
                        {
                            oct = (oct << 3) | static_cast<unsigned int>(stream_text[i++] - '0');
                        }
                        if (oct >= 0x20 && oct < 0x80) lit.push_back(static_cast<char>(oct));
                    }
                    else if (esc != '\r' && esc != '\n')
                    {
                        lit.push_back(esc);
                    }
                }
                else if (c == '(')
                {
                    ++depth;
                    lit.push_back(c);
                }
                else if (c == ')')
                {
                    --depth;
                    if (depth > 0) lit.push_back(c);
                }
                else
                {
                    const unsigned char uc = static_cast<unsigned char>(c);
                    if (uc >= 0x20 && uc < 0x7F)
                    {
                        lit.push_back(c);
                    }
                    else if (uc >= 0x80)
                    {
                        lit.push_back(' ');
                    }
                }
            }
            if (!lit.empty())
            {
                out.append(lit);
                out.push_back(' ');
            }
            continue;
        }
        if (stream_text[i] == '<' && i + 4 < stream_text.size() && stream_text[i + 1] != '<')
        {
            const std::size_t close = stream_text.find('>', i + 1);
            if (close != std::string_view::npos && close - i < 2048)
            {
                std::vector<unsigned char> bytes;
                auto                       hv = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    return -1;
                };
                int hi = -1;
                for (std::size_t k = i + 1; k < close; ++k)
                {
                    const int v = hv(stream_text[k]);
                    if (v < 0) continue;
                    if (hi < 0) hi = v;
                    else
                    {
                        bytes.push_back(static_cast<unsigned char>((hi << 4) | v));
                        hi = -1;
                    }
                }
                if (bytes.size() >= 4 && bytes[0] == 0xFE && bytes[1] == 0xFF)
                {
                    for (std::size_t b = 2; b + 1 < bytes.size(); b += 2)
                    {
                        const unsigned int cp =
                            (static_cast<unsigned int>(bytes[b]) << 8) | bytes[b + 1];
                        appendUtf8Codepoint(cp);
                    }
                    out.push_back(' ');
                }
                i = close + 1;
                continue;
            }
        }
        if (i + 2 < stream_text.size() &&
            ((stream_text[i] == 'T' && (stream_text[i + 1] == 'd' || stream_text[i + 1] == 'D' ||
                                        stream_text[i + 1] == '*'))))
        {
            if (!out.empty() && out.back() != '\n') out.push_back('\n');
        }
        ++i;
    }
    return out;
}

std::size_t AdvanceUtf8SafeIndex(std::string_view text, std::size_t idx, bool forward)
{
    if (idx >= text.size())
    {
        return text.size();
    }
    while (idx > 0 && idx < text.size() && (static_cast<unsigned char>(text[idx]) & 0xC0) == 0x80)
    {
        idx += forward ? 1 : static_cast<std::size_t>(-1);
    }
    return idx;
}

bool IsPlainTextRefExtension(std::string_view ext_lower)
{
    static constexpr std::string_view kPlainExts[] = {
        ".txt", ".md", ".markdown", ".csv", ".tsv", ".json", ".yaml", ".yml",
        ".xml", ".ini", ".cfg", ".conf", ".log", ".kicad_sch", ".kicad_pcb",
        ".kicad_sym", ".kicad_mod", ".kicad_pro", ".net", ".cir", ".sp",
        ".lib", ".sch", ".pcb", ".asc", ".bom", ".py", ".h", ".hpp", ".cpp", ".c",
    };
    for (std::string_view e : kPlainExts)
    {
        if (ext_lower == e)
        {
            return true;
        }
    }
    return false;
}

std::string ExtractKeywordWindows(
    std::string_view text,
    std::string_view keyword,
    int              max_chars,
    bool&            out_found,
    bool&            out_truncated)
{
    out_found     = false;
    out_truncated = false;
    const std::string kwTrim = TrimAscii(keyword);
    if (kwTrim.empty() || text.empty())
    {
        return {};
    }

    const std::string lowText = ToLowerAscii(text);
    const std::string lowKw   = ToLowerAscii(kwTrim);

    std::vector<std::size_t> hitOffsets;
    auto collectHitsForNeedle = [&](std::string_view needle, std::size_t cap) {
        if (needle.empty()) return;
        std::size_t pos = 0;
        while (hitOffsets.size() < cap)
        {
            const std::size_t found = lowText.find(needle, pos);
            if (found == std::string::npos) break;
            bool overlapsPrev = false;
            for (const std::size_t prev : hitOffsets)
            {
                if (found >= prev && (found - prev) < 900)
                {
                    overlapsPrev = true;
                    break;
                }
                if (prev > found && (prev - found) < 900)
                {
                    overlapsPrev = true;
                    break;
                }
            }
            if (!overlapsPrev)
            {
                hitOffsets.push_back(found);
            }
            pos = found + needle.size();
        }
    };

    collectHitsForNeedle(lowKw, 8);
    if (hitOffsets.empty() && lowKw.find(' ') != std::string::npos)
    {
        std::istringstream iss(lowKw);
        std::string        tok;
        while (iss >> tok && hitOffsets.size() < 8)
        {
            if (tok.size() >= 2)
            {
                collectHitsForNeedle(tok, 8);
            }
        }
    }

    if (hitOffsets.empty())
    {
        return {};
    }

    out_found = true;
    const std::size_t budget = static_cast<std::size_t>(std::clamp(max_chars, 512, 60000));
    std::ostringstream oss;
    oss << "[关键词检索命中: \"" << kwTrim << "\" | 共摘录 " << hitOffsets.size() << " 处上下文]\n";

    std::size_t matchIdx = 1;
    for (const std::size_t off : hitOffsets)
    {
        const std::size_t winStartRaw = (off > 420) ? (off - 420) : 0;
        const std::size_t winEndRaw   = (std::min)(text.size(), off + 1180);
        const std::size_t winStart    = AdvanceUtf8SafeIndex(text, winStartRaw, true);
        const std::size_t winEnd      = AdvanceUtf8SafeIndex(text, winEndRaw, false);
        if (winEnd <= winStart) continue;

        std::ostringstream sec;
        sec << "\n--- [Match #" << matchIdx++ << " | char page_offset=" << winStart << "] ---\n"
            << text.substr(winStart, winEnd - winStart) << "\n";
        const std::string secStr = sec.str();
        if (static_cast<std::size_t>(oss.tellp()) + secStr.size() > budget)
        {
            out_truncated = true;
            break;
        }
        oss << secStr;
    }
    return oss.str();
}

std::string ExtractPdfPlainText(std::string_view pdf_bytes, std::string& out_note)
{
    std::string collected;
    collected.reserve(131072);

    std::size_t pos = 0;
    int         streamCount = 0;
    while (pos < pdf_bytes.size() && collected.size() < 1048576 && streamCount < 2500)
    {
        const std::size_t st = pdf_bytes.find("stream", pos);
        if (st == std::string_view::npos) break;
        std::size_t dataStart = st + 6;
        if (dataStart < pdf_bytes.size() && pdf_bytes[dataStart] == '\r') ++dataStart;
        if (dataStart < pdf_bytes.size() && pdf_bytes[dataStart] == '\n') ++dataStart;
        else
        {
            pos = st + 6;
            continue;
        }
        const std::size_t ed = pdf_bytes.find("endstream", dataStart);
        if (ed == std::string_view::npos || ed <= dataStart) break;
        ++streamCount;

        const std::size_t dictStart = (st > 512) ? (st - 512) : 0;
        const std::string_view dict = pdf_bytes.substr(dictStart, st - dictStart);
        const std::string_view raw  = pdf_bytes.substr(dataStart, ed - dataStart);

        std::string inflated;
        std::string_view content = raw;
        if (dict.find("/FlateDecode") != std::string_view::npos)
        {
            if (InflateZlibStream(raw, inflated))
            {
                content = inflated;
            }
            else
            {
                content = {};
            }
        }
        if (!content.empty())
        {
            const std::string txt = DecodePdfLiteralOrHexTokens(content);
            if (!txt.empty())
            {
                collected.append(txt);
                collected.push_back('\n');
            }
        }
        pos = ed + 9;
    }

    const std::string clean = TrimAscii(SanitizeValidUtf8(collected));
    if (clean.size() < 40)
    {
        out_note = "该 PDF 主要为扫描图片或自定义字库编码，纯文本提取较少；建议提供文本版 datasheet 或芯片网页链接。";
    }
    return clean;
}

std::string ExtractXmlTagText(std::string_view xml, std::string_view tag, std::size_t start_pos, std::size_t end_pos)
{
    const std::string openTag  = "<" + std::string(tag) + ">";
    const std::string closeTag = "</" + std::string(tag) + ">";
    const std::size_t o        = xml.find(openTag, start_pos);
    if (o == std::string_view::npos || o >= end_pos) return {};
    const std::size_t c = xml.find(closeTag, o + openTag.size());
    if (c == std::string_view::npos || c > end_pos) return {};
    std::string_view inner = xml.substr(o + openTag.size(), c - (o + openTag.size()));
    if (inner.starts_with("<![CDATA[") && inner.ends_with("]]>"))
    {
        inner = inner.substr(9, inner.size() - 12);
    }
    return TrimAscii(SanitizeValidUtf8(DecodeHtmlOrXmlEntities(inner)));
}

}  // namespace
AiReferenceReadResult ReadAiReferenceMaterial(
    std::string_view source_or_url,
    int max_chars,
    int page_offset,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag)
{
    return ReadAiReferenceMaterial(source_or_url, max_chars, page_offset, transport, cancel_flag, {}, true);
}

AiReferenceReadResult ReadAiReferenceMaterial(
    std::string_view source_or_url,
    int max_chars,
    int page_offset,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag,
    std::string_view keyword,
    bool recursive)
{
    AiReferenceReadResult res;
    res.source = TrimAscii(source_or_url);
    if (res.source.empty())
    {
        res.error_message = "参考资料路径或网址不能为空。";
        return res;
    }

    auto formatTextOrKeywordResult = [&](std::string_view fullText) {
        if (!TrimAscii(keyword).empty())
        {
            bool found   = false;
            bool kwTrunc = false;
            const std::string hits = ExtractKeywordWindows(fullText, keyword, max_chars, found, kwTrunc);
            if (found)
            {
                res.content   = hits;
                res.truncated = kwTrunc;
                return;
            }
            const std::string prefix =
                "[提示] 未在文档中匹配到关键词 \"" + TrimAscii(keyword) + "\"，以下返回分段正文：\n";
            bool bodyTrunc = false;
            res.content    = prefix + SliceUtf8Window(fullText, page_offset, max_chars, bodyTrunc);
            res.truncated  = bodyTrunc;
            return;
        }
        res.content = SliceUtf8Window(fullText, page_offset, max_chars, res.truncated);
    };

    const std::string lowSource = ToLowerAscii(res.source);
    const AiHttpTransport activeTransport =
        transport ? transport : AiHttpTransport(DefaultWinHttpTransport);

    if (lowSource.starts_with("http://") || lowSource.starts_with("https://"))
    {
        std::string urlErr;
        bool        isTrustedInternal = false;
        if (!IsAllowedHttpUrlForAiFetch(res.source, &isTrustedInternal, &urlErr))
        {
            res.error_message = urlErr;
            return res;
        }
        AiHttpRequest req;
        req.method                       = "GET";
        req.url                          = res.source;
        req.timeout_seconds              = 15;
        req.public_internet_only         = true;
        req.allow_trusted_internal_hosts = isTrustedInternal;
        req.headers.emplace_back(
            "User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) LixteenEDA/1.0.5");
        req.headers.emplace_back(
            "Accept", "text/html,application/xhtml+xml,application/pdf,*/*;q=0.8");
        req.headers.emplace_back("Accept-Encoding", "identity");

        const AiHttpResponse httpResp = activeTransport(req, cancel_flag);
        if (httpResp.cancelled)
        {
            res.error_message = "读取网页/在线资料已取消。";
            return res;
        }
        if (!httpResp.transport_ok || httpResp.status_code < 200 || httpResp.status_code >= 400)
        {
            res.error_message = !httpResp.error_message.empty()
                                    ? httpResp.error_message
                                    : ("HTTP 请求失败，状态码: " + std::to_string(httpResp.status_code));
            return res;
        }
        const bool looksPdf =
            httpResp.body.starts_with("%PDF-") || lowSource.find(".pdf") != std::string::npos;
        if (looksPdf)
        {
            res.source_type = "pdf";
            std::string note;
            std::string extracted = ExtractPdfPlainText(httpResp.body, note);
            if (!note.empty())
            {
                extracted = "[提示] " + note + "\n" + extracted;
            }
            res.title = res.source;
            formatTextOrKeywordResult(extracted);
            res.ok    = true;
            return res;
        }
        const std::string bodyLow = ToLowerAscii(httpResp.body.substr(0, (std::min<std::size_t>)(httpResp.body.size(), 2048)));
        if (bodyLow.find("<html") != std::string::npos || bodyLow.find("<!doctype html") != std::string::npos)
        {
            res.source_type = "html";
            res.title       = ExtractHtmlTitle(httpResp.body);
            const std::string plain = StripHtmlToReadableText(httpResp.body);
            formatTextOrKeywordResult(plain);
            res.ok                  = true;
            return res;
        }
        res.source_type = "url";
        res.title       = res.source;
        const std::string txt = DecodeFileBytesToUtf8(httpResp.body);
        formatTextOrKeywordResult(txt);
        res.ok                = true;
        return res;
    }

    std::error_code ec;
#ifdef _WIN32
    const std::filesystem::path fsPath(Utf8ToWide(res.source));
#else
    const std::filesystem::path fsPath(res.source);
#endif
    if (!std::filesystem::exists(fsPath, ec) || ec)
    {
        res.error_message = "本地参考资料不存在或无法访问: " + res.source;
        return res;
    }

    if (std::filesystem::is_directory(fsPath, ec) && !ec)
    {
        res.source_type = "directory";
        res.title       = res.source;
        std::ostringstream ls;
        std::filesystem::path gitHead = fsPath / ".git" / "HEAD";
        if (std::filesystem::is_regular_file(gitHead, ec) && !ec)
        {
            std::ifstream hIfs(gitHead);
            std::string   hLine;
            if (std::getline(hIfs, hLine))
            {
                ls << "[Git 仓库目录] HEAD: " << TrimAscii(hLine) << "\n";
            }
        }

        struct DirFileItem
        {
            std::filesystem::path abs_path;
            std::string           rel_utf8;
            std::string           ext_lower;
            std::uintmax_t        size_bytes = 0;
        };
        std::vector<DirFileItem>           discoveredFiles;
        std::vector<std::string>           listingLines;
        const int                          maxDepth = recursive ? 4 : 1;
        std::vector<std::pair<std::filesystem::path, int>> queue = {{fsPath, 1}};
        int count = 0;

        for (std::size_t qi = 0; qi < queue.size() && count < 400; ++qi)
        {
            const auto curDir   = queue[qi].first;
            const int  curDepth = queue[qi].second;
            std::error_code dec;
            for (const auto& entry : std::filesystem::directory_iterator(
                     curDir, std::filesystem::directory_options::skip_permission_denied, dec))
            {
                if (count >= 400)
                {
                    res.truncated = true;
                    break;
                }
                std::error_code sec;
                if (entry.is_symlink(sec) || sec)
                {
                    continue;
                }
#ifdef _WIN32
                const std::string nameUtf8 = WideToUtf8(entry.path().filename().wstring());
#else
                const std::string nameUtf8 = entry.path().filename().string();
#endif
                if (nameUtf8 == ".git" || nameUtf8 == ".vs" || nameUtf8 == "__pycache__" ||
                    nameUtf8 == "node_modules" || nameUtf8 == ".local")
                {
                    continue;
                }
                std::filesystem::path relPath = entry.path().lexically_relative(fsPath);
#ifdef _WIN32
                std::string relUtf8 = WideToUtf8(relPath.wstring());
#else
                std::string relUtf8 = relPath.string();
#endif
                std::replace(relUtf8.begin(), relUtf8.end(), '\\', '/');
                if (entry.is_directory(sec))
                {
                    listingLines.push_back("- [DIR] " + relUtf8);
                    ++count;
                    if (curDepth < maxDepth)
                    {
                        queue.emplace_back(entry.path(), curDepth + 1);
                    }
                }
                else if (entry.is_regular_file(sec))
                {
                    const auto fsz = entry.file_size(sec);
                    listingLines.push_back("- " + relUtf8 + " (" + std::to_string(fsz) + " bytes)");
                    discoveredFiles.push_back({
                        entry.path(),
                        relUtf8,
                        ToLowerAscii(entry.path().extension().string()),
                        fsz,
                    });
                    ++count;
                }
            }
        }

        const std::string kwTrim = TrimAscii(keyword);
        if (!kwTrim.empty())
        {
            const std::string lowKw = ToLowerAscii(kwTrim);
            ls << "[参考目录关键词过滤: \"" << kwTrim << "\"]\n";
            int nameHits = 0;
            for (const auto& df : discoveredFiles)
            {
                if (ToLowerAscii(df.rel_utf8).find(lowKw) != std::string::npos)
                {
                    ls << "* [文件名命中] " << df.rel_utf8 << " (" << df.size_bytes << " bytes)\n";
                    ++nameHits;
                }
            }
            if (nameHits == 0)
            {
                ls << "* [文件名命中] 无\n";
            }

            // Scan readable plain-text reference files (MD/TXT/CSV/JSON/KiCad SCH) and small/medium PDFs
            int scannedDocs = 0;
            int contentHits = 0;
            for (const auto& df : discoveredFiles)
            {
                if (scannedDocs >= 32 || contentHits >= 8) break;
                const bool isText = IsPlainTextRefExtension(df.ext_lower) && df.size_bytes > 0 && df.size_bytes <= 1048576u;
                const bool isPdf  = (df.ext_lower == ".pdf") && df.size_bytes > 0 && df.size_bytes <= 16u * 1024u * 1024u;
                if (!isText && !isPdf) continue;

                std::ifstream fStream(df.abs_path, std::ios::binary);
                if (!fStream) continue;
                std::string rawBytes(static_cast<std::size_t>(df.size_bytes), '\0');
                fStream.read(rawBytes.data(), static_cast<std::streamsize>(rawBytes.size()));
                rawBytes.resize(static_cast<std::size_t>(fStream.gcount()));
                ++scannedDocs;

                std::string docText;
                if (isPdf)
                {
                    std::string pnote;
                    docText = ExtractPdfPlainText(rawBytes, pnote);
                }
                else
                {
                    docText = DecodeFileBytesToUtf8(rawBytes);
                }
                bool hitFound = false, hitTrunc = false;
                const std::string win = ExtractKeywordWindows(docText, kwTrim, 2200, hitFound, hitTrunc);
                if (hitFound)
                {
                    ++contentHits;
                    ls << "\n=== [内容命中文件: " << df.rel_utf8 << "] ===\n" << win << "\n";
                }
            }
            ls << "\n";
        }

        ls << "参考资料目录文件清单 (" << res.source << ", recursive=" << (recursive ? "true" : "false") << "):\n";
        for (const auto& line : listingLines)
        {
            ls << line << "\n";
        }
        res.content = SliceUtf8Window(SanitizeValidUtf8(ls.str()), page_offset, max_chars, res.truncated);
        res.ok      = true;
        return res;
    }

    std::ifstream ifs(fsPath, std::ios::binary);
    if (!ifs)
    {
        res.error_message = "无法打开参考文件: " + res.source;
        return res;
    }
    constexpr std::size_t kMaxLocalFileBytes = 48u * 1024u * 1024u;
    std::string           raw;
    raw.resize(kMaxLocalFileBytes);
    ifs.read(raw.data(), static_cast<std::streamsize>(raw.size()));
    raw.resize(static_cast<std::size_t>(ifs.gcount()));

#ifdef _WIN32
    res.title = SanitizeValidUtf8(WideToUtf8(fsPath.filename().wstring()));
#else
    res.title = SanitizeValidUtf8(fsPath.filename().string());
#endif
    const std::string ext = ToLowerAscii(fsPath.extension().string());
    if (ext == ".pdf" || raw.starts_with("%PDF-"))
    {
        res.source_type = "pdf";
        std::string note;
        std::string extracted = ExtractPdfPlainText(raw, note);
        if (!note.empty())
        {
            extracted = "[提示] " + note + "\n" + extracted;
        }
        formatTextOrKeywordResult(extracted);
        res.ok    = true;
        return res;
    }
    if (ext == ".html" || ext == ".htm")
    {
        res.source_type         = "html";
        const std::string htit  = ExtractHtmlTitle(raw);
        if (!htit.empty()) res.title = htit;
        const std::string plain = StripHtmlToReadableText(raw);
        formatTextOrKeywordResult(plain);
        res.ok                  = true;
        return res;
    }

    // Reject obvious unparsed binary blobs / office archives (e.g. png/exe/zip/xlsx/docx) instead of emitting garbage
    const bool hasZipOrOfficeSig =
        raw.starts_with("PK\x03\x04") ||
        (raw.size() >= 4 && static_cast<unsigned char>(raw[0]) == 0xD0 &&
         static_cast<unsigned char>(raw[1]) == 0xCF &&
         static_cast<unsigned char>(raw[2]) == 0x11 &&
         static_cast<unsigned char>(raw[3]) == 0xE0) ||
        raw.starts_with("\x89PNG");
    std::size_t nulCount = 0;
    const std::size_t probeLen = (std::min<std::size_t>)(raw.size(), 1024);
    for (std::size_t i = 0; i < probeLen; ++i)
    {
        if (raw[i] == '\0') ++nulCount;
    }
    if ((hasZipOrOfficeSig || nulCount > probeLen / 4) && !IsPlainTextRefExtension(ext))
    {
        res.error_message = "该文件为不支持直接文本解析的二进制/办公压缩格式 (" + ext + ")，建议将参考文档/表格导出为文本型 PDF、CSV、Markdown 或 KiCad 文本工程。";
        return res;
    }

    res.source_type = "text";
    const std::string utf8 = DecodeFileBytesToUtf8(raw);
    formatTextOrKeywordResult(utf8);
    res.ok                 = true;
    return res;
}

WebDatasheetSearchResult SearchOnlineDatasheets(
    std::string_view query,
    int max_results,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag)
{
    WebDatasheetSearchResult res;
    res.query = TrimAscii(query);
    if (res.query.empty())
    {
        res.error_message = "检索关键词不能为空。";
        return res;
    }
    const int limit = std::clamp(max_results, 1, 10);
    const AiHttpTransport activeTransport =
        transport ? transport : AiHttpTransport(DefaultWinHttpTransport);

    std::string searchQ = res.query;
    const std::string lowQ = ToLowerAscii(searchQ);
    if (lowQ.find("datasheet") == std::string::npos && lowQ.find("数据手册") == std::string::npos)
    {
        searchQ += " datasheet";
    }

    auto makeGetReq = [](std::string url) {
        AiHttpRequest req;
        req.method          = "GET";
        req.url             = std::move(url);
        req.timeout_seconds = 15;
        req.public_internet_only = true;
        req.headers.emplace_back(
            "User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) LixteenEDA/1.0.5");
        req.headers.emplace_back("Accept-Encoding", "identity");
        return req;
    };

    // Primary: Bing RSS endpoint
    {
        const AiHttpResponse r = activeTransport(
            makeGetReq("https://www.bing.com/search?q=" + UrlEncodeComponent(searchQ) + "&format=rss"),
            cancel_flag);
        if (r.cancelled)
        {
            res.error_message = "联网检索已取消。";
            return res;
        }
        if (r.transport_ok && r.status_code >= 200 && r.status_code < 400 && !r.body.empty())
        {
            std::size_t pos = 0;
            while (static_cast<int>(res.hits.size()) < limit)
            {
                const std::size_t itemOpen = r.body.find("<item>", pos);
                if (itemOpen == std::string::npos) break;
                const std::size_t itemClose = r.body.find("</item>", itemOpen + 6);
                if (itemClose == std::string::npos) break;
                WebDatasheetHit hit;
                hit.title         = ExtractXmlTagText(r.body, "title", itemOpen, itemClose);
                hit.url           = ExtractXmlTagText(r.body, "link", itemOpen, itemClose);
                hit.snippet       = ExtractXmlTagText(r.body, "description", itemOpen, itemClose);
                hit.source_engine = "bing_rss";
                if (!hit.title.empty() && !hit.url.empty())
                {
                    res.hits.push_back(std::move(hit));
                }
                pos = itemClose + 7;
            }
        }
        else if (!r.error_message.empty())
        {
            res.error_message = r.error_message;
        }
    }

    // Fallback: DuckDuckGo HTML endpoint
    if (res.hits.empty() && !(cancel_flag && cancel_flag->load()))
    {
        const AiHttpResponse r = activeTransport(
            makeGetReq("https://html.duckduckgo.com/html/?q=" + UrlEncodeComponent(searchQ)),
            cancel_flag);
        if (r.transport_ok && r.status_code >= 200 && r.status_code < 400 && !r.body.empty())
        {
            std::size_t pos = 0;
            while (static_cast<int>(res.hits.size()) < limit)
            {
                const std::size_t anchor = r.body.find("class=\"result__a\"", pos);
                if (anchor == std::string::npos) break;
                const std::size_t hrefPos = r.body.rfind("href=\"", anchor);
                const std::size_t tagGt   = r.body.find('>', anchor);
                const std::size_t tagEnd  = r.body.find("</a>", anchor);
                if (hrefPos != std::string::npos && tagGt != std::string::npos && tagEnd != std::string::npos &&
                    hrefPos < anchor && tagGt < tagEnd)
                {
                    const std::size_t hrefEnd = r.body.find('"', hrefPos + 6);
                    std::string rawHref = (hrefEnd != std::string::npos)
                                              ? r.body.substr(hrefPos + 6, hrefEnd - (hrefPos + 6))
                                              : std::string{};
                    const std::size_t uddgPos = rawHref.find("uddg=");
                    if (uddgPos != std::string::npos)
                    {
                        const std::size_t ampPos = rawHref.find('&', uddgPos + 5);
                        rawHref = UrlDecodeComponent(rawHref.substr(
                            uddgPos + 5, ampPos == std::string::npos ? std::string::npos : ampPos - (uddgPos + 5)));
                    }
                    else if (rawHref.starts_with("//"))
                    {
                        rawHref = "https:" + rawHref;
                    }
                    WebDatasheetHit hit;
                    hit.title         = StripHtmlToReadableText(r.body.substr(tagGt + 1, tagEnd - tagGt - 1));
                    hit.url           = SanitizeValidUtf8(DecodeHtmlOrXmlEntities(rawHref));
                    hit.source_engine = "duckduckgo_html";
                    const std::size_t snipAnchor = r.body.find("result__snippet", tagEnd);
                    if (snipAnchor != std::string::npos && snipAnchor - tagEnd < 1500)
                    {
                        const std::size_t sgt  = r.body.find('>', snipAnchor);
                        const std::size_t send = r.body.find("</", sgt + 1);
                        if (sgt != std::string::npos && send != std::string::npos && send > sgt)
                        {
                            hit.snippet = StripHtmlToReadableText(r.body.substr(sgt + 1, send - sgt - 1));
                        }
                    }
                    if (!hit.title.empty() && !hit.url.empty())
                    {
                        res.hits.push_back(std::move(hit));
                    }
                }
                pos = (tagEnd == std::string::npos) ? (anchor + 16) : (tagEnd + 4);
            }
        }
    }

    // Secondary supplementary fallback: Wikipedia JSON search API (helpful for standard ICs/protocols)
    if (res.hits.empty() && !(cancel_flag && cancel_flag->load()))
    {
        const AiHttpResponse r = activeTransport(
            makeGetReq("https://en.wikipedia.org/w/api.php?action=query&list=search&srsearch=" +
                       UrlEncodeComponent(res.query) + "&format=json&utf8=1"),
            cancel_flag);
        if (r.transport_ok && r.status_code >= 200 && r.status_code < 400)
        {
            const json j = json::parse(r.body.begin(), r.body.end(), nullptr, false);
            if (j.is_object() && j.contains("query") && j["query"].contains("search") &&
                j["query"]["search"].is_array())
            {
                for (const auto& item : j["query"]["search"])
                {
                    if (static_cast<int>(res.hits.size()) >= limit) break;
                    if (!item.is_object()) continue;
                    const std::string title = SanitizeValidUtf8(item.value("title", ""));
                    if (title.empty()) continue;
                    WebDatasheetHit hit;
                    hit.title         = title;
                    hit.url           = "https://en.wikipedia.org/wiki/" + UrlEncodeComponent(title);
                    hit.snippet       = StripHtmlToReadableText(item.value("snippet", ""));
                    hit.source_engine = "wikipedia_api";
                    res.hits.push_back(std::move(hit));
                }
            }
        }
    }

    res.ok = !res.hits.empty();
    if (!res.ok && res.error_message.empty())
    {
        res.error_message = "未检索到公开匹配条目或网络访问受限。";
    }
    else if (res.ok)
    {
        res.error_message.clear();
    }
    return res;
}
namespace
{

// ---- AI local file read policy (read_reference_material) ---------------------------------

std::mutex                         g_refReadMutex;
LocalReferenceReadApprover         g_refReadApprover;
std::vector<std::filesystem::path> g_refReadSessionRoots;

std::filesystem::path RefPolicyPathFromUtf8(std::string_view s)
{
#ifdef _WIN32
    return std::filesystem::path(Utf8ToWide(s));
#else
    return std::filesystem::path(std::string(s));
#endif
}

std::string RefPolicyPathToUtf8(const std::filesystem::path& p)
{
#ifdef _WIN32
    return WideToUtf8(p.wstring());
#else
    return p.string();
#endif
}

// UNC (\\server\share), \\?\UNC\ and \\.\ device paths. Detected lexically so that no SMB
// access (and thus no NTLM handshake) happens before the user approves the read.
bool RefPolicyIsNetworkOrDevicePath(const std::filesystem::path& p)
{
    const std::wstring s = p.wstring();
    auto isSep           = [](wchar_t c) { return c == L'\\' || c == L'/'; };
    if (s.size() < 2 || !isSep(s[0]) || !isSep(s[1]))
    {
        return false;
    }
    if (s.size() >= 7 && s[2] == L'?' && isSep(s[3]) && std::iswalpha(s[4]) && s[5] == L':' && isSep(s[6]))
    {
        return false;  // \\?\C:\... is a local long path
    }
    return true;
}

// Absolute + canonical form; network/device paths are only normalised lexically.
std::filesystem::path RefPolicyCanonical(const std::filesystem::path& p, bool& is_network)
{
    std::error_code       ec;
    std::filesystem::path abs = std::filesystem::absolute(p, ec);  // lexical (GetFullPathNameW)
    if (ec)
    {
        abs = p;
    }
    is_network = RefPolicyIsNetworkOrDevicePath(abs);
    if (is_network)
    {
        return abs.lexically_normal();
    }
    std::filesystem::path can = std::filesystem::weakly_canonical(abs, ec);
    return ec ? abs.lexically_normal() : can;
}

std::wstring RefPolicyKey(const std::filesystem::path& p)
{
    std::wstring s = p.wstring();
    for (auto& c : s)
    {
        c = (c == L'/') ? L'\\' : static_cast<wchar_t>(std::towlower(c));
    }
    if (s.size() >= 7 && s.compare(0, 4, L"\\\\?\\") == 0 && s[5] == L':')
    {
        s.erase(0, 4);
    }
    while (s.size() > 3 && s.back() == L'\\')
    {
        s.pop_back();
    }
    return s;
}

bool RefPolicyIsWithin(const std::wstring& child_key, const std::wstring& root_key, bool root_is_dir)
{
    if (root_key.empty())
    {
        return false;
    }
    if (child_key == root_key)
    {
        return true;
    }
    if (!root_is_dir || child_key.size() <= root_key.size() || child_key.compare(0, root_key.size(), root_key) != 0)
    {
        return false;
    }
    return root_key.back() == L'\\' || child_key[root_key.size()] == L'\\';
}

bool RefPolicyIsUrl(std::string_view s)
{
    const std::string low = ToLowerAscii(TrimAscii(s));
    return low.starts_with("http://") || low.starts_with("https://");
}
// Returns true and the canonical path to read when the model may read source_utf8.
bool AuthorizeLocalReferenceRead(const AiEndpointConfig& cfg,
                                 std::string_view        source_utf8,
                                 std::string&            out_canonical_utf8,
                                 std::string&            out_reason)
{
    bool                        isNetwork = false;
    const std::filesystem::path canon =
        RefPolicyCanonical(RefPolicyPathFromUtf8(TrimAscii(source_utf8)), isNetwork);
    out_canonical_utf8 = RefPolicyPathToUtf8(canon);
    if (IsLocalReferencePathPreApproved(cfg, source_utf8))
    {
        return true;
    }

    LocalReferenceReadApprover approver;
    {
        std::lock_guard<std::mutex> lock(g_refReadMutex);
        approver = g_refReadApprover;
    }
    if (!approver)
    {
        out_reason = "该路径不在「AI 设置 → 参考资料」列表内，且当前环境无法弹出审批窗口，已拒绝读取。"
                     "如需读取，请将其加入参考资料或在 AI 设置中将本地文件读取设为「完全信任」。";
        return false;
    }

    LocalReferenceReadRequest rq;
    rq.path_utf8       = out_canonical_utf8;
    rq.is_network_path = isNetwork;
    if (!isNetwork)
    {
        std::error_code ec;
        rq.is_directory = std::filesystem::is_directory(canon, ec) && !ec;
    }

    LocalReferenceReadDecision decision;
    try
    {
        decision = approver(rq);
    }
    catch (...)
    {
        decision = {};
    }
    if (!decision.approved)
    {
        out_reason = "用户未批准 AI 读取该本地路径: " + out_canonical_utf8;
        return false;
    }
    if (decision.remember_directory_for_session && !isNetwork)
    {
        std::lock_guard<std::mutex> lock(g_refReadMutex);
        g_refReadSessionRoots.push_back(rq.is_directory ? canon : canon.parent_path());
    }
    return true;
}

}  // namespace
void SetLocalReferenceReadApprover(LocalReferenceReadApprover approver)
{
    std::lock_guard<std::mutex> lock(g_refReadMutex);
    g_refReadApprover = std::move(approver);
}

void ClearLocalReferenceReadSessionGrants()
{
    std::lock_guard<std::mutex> lock(g_refReadMutex);
    g_refReadSessionRoots.clear();
}

bool IsPublicHttpUrlForAiFetch(std::string_view url, std::string* err_out)
{
    return IsSafePublicHttpUrl(url, err_out);
}

bool IsAllowedHttpUrlForAiFetch(
    std::string_view url,
    bool*            out_is_trusted_internal,
    std::string*     err_out)
{
    if (out_is_trusted_internal) *out_is_trusted_internal = false;
    std::string pubErr;
    if (IsSafePublicHttpUrl(url, &pubErr))
    {
        return true;
    }
    if (lixteen::workspace::IsHttpUrlInActiveTrustedPolicy(url, true))
    {
        if (out_is_trusted_internal) *out_is_trusted_internal = true;
        return true;
    }
    if (err_out)
    {
        *err_out = pubErr;
        if (pubErr.find("本机/内网") != std::string::npos)
        {
            *err_out += "（如为可信内网服务，请先在「服务器与 Git 仓库」中添加并启用 AI 读取权限）";
        }
    }
    return false;
}

bool IsNonPublicIpAddressLiteral(std::string_view ip)
{
    return IsPrivateOrLoopbackHost(ip);
}

bool IsLocalReferencePathPreApproved(const AiEndpointConfig& cfg, std::string_view path_utf8)
{
    if (cfg.ai_file_read_trust_all)
    {
        return true;
    }
    const std::string trimmed = TrimAscii(path_utf8);
    if (trimmed.empty())
    {
        return false;
    }
    if (lixteen::workspace::IsPathInActiveTrustedPolicy(trimmed, true))
    {
        return true;
    }
    bool                        isNetwork = false;
    const std::filesystem::path canon     = RefPolicyCanonical(RefPolicyPathFromUtf8(trimmed), isNetwork);
    const std::wstring          childKey  = RefPolicyKey(canon);

    for (const auto& src : cfg.reference_sources)
    {
        if (src.empty() || RefPolicyIsUrl(src))
        {
            continue;
        }
        bool                        rootNetwork = false;
        const std::filesystem::path root = RefPolicyCanonical(RefPolicyPathFromUtf8(TrimAscii(src)), rootNetwork);
        bool                        rootIsDir = rootNetwork;  // never touch SMB to classify
        if (!rootNetwork)
        {
            std::error_code ec;
            rootIsDir = std::filesystem::is_directory(root, ec) && !ec;
        }
        if (RefPolicyIsWithin(childKey, RefPolicyKey(root), rootIsDir))
        {
            return true;
        }
    }
    if (isNetwork)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_refReadMutex);
    for (const auto& root : g_refReadSessionRoots)
    {
        if (RefPolicyIsWithin(childKey, RefPolicyKey(root), true))
        {
            return true;
        }
    }
    return false;
}

AiReferenceReadResult FetchPublicWebpageText(
    std::string_view url,
    int max_chars,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag)
{
    const std::string low = ToLowerAscii(TrimAscii(url));
    if (low.starts_with("http://") || low.starts_with("https://"))
    {
        std::string urlErr;
        if (!IsAllowedHttpUrlForAiFetch(url, nullptr, &urlErr))
        {
            AiReferenceReadResult err;
            err.source        = TrimAscii(url);
            err.error_message = urlErr;
            return err;
        }
    }
    else
    {
        AiReferenceReadResult err;
        err.source        = TrimAscii(url);
        err.error_message = "仅支持读取 http:// 或 https:// 网页 URL。";
        return err;
    }
    return ReadAiReferenceMaterial(url, max_chars, 0, transport, cancel_flag);
}

std::string ExecuteReferenceOrWebToolJson(
    const AiEndpointConfig& cfg,
    std::string_view tool_name,
    std::string_view args_json,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag)
{
    const json args = json::parse(args_json.begin(), args_json.end(), nullptr, false);
    if (tool_name == "read_reference_material")
    {
        std::string src         = TrimAscii(RefPolicyJsonStr(args, "source"));
        const int   maxChars    = RefPolicyJsonInt(args, "max_chars", 14000, 200, 200000);
        const int   pageOff     = RefPolicyJsonInt(args, "page_offset", 0, 0, 1 << 30);
        const std::string kw    = RefPolicyJsonStr(args, "keyword");
        const bool  recursive   =
            (args.is_object() && args.contains("recursive") && args["recursive"].is_boolean())
                ? args["recursive"].get<bool>()
                : true;
        auto        deny        = [&](const std::string& reason) {
            return json({{"ok", false}, {"source", src}, {"error", reason}}).dump();
        };
        if (RefPolicyIsUrl(src))
        {
            if (!cfg.enable_web_search &&
                !lixteen::workspace::IsHttpUrlInActiveTrustedPolicy(src, true))
            {
                return deny("用户已在 AI 设置中关闭联网检索功能。");
            }
        }
        else if (!src.empty())
        {
            std::string canonical;
            std::string reason;
            if (!AuthorizeLocalReferenceRead(cfg, src, canonical, reason))
            {
                return deny(reason);
            }
            src = canonical;  // read exactly the path that was authorised
        }
        const auto r = ReadAiReferenceMaterial(src, maxChars, pageOff, transport, cancel_flag, kw, recursive);
        return json({
            {"ok", r.ok},
            {"source", r.source},
            {"source_type", r.source_type},
            {"title", r.title},
            {"truncated", r.truncated},
            {"content", r.content},
            {"error", r.error_message},
        }).dump();
    }
    if (tool_name == "web_search_datasheet")
    {
        if (!cfg.enable_web_search)
        {
            return json({
                {"ok", false},
                {"error", "用户已在 AI 设置中关闭联网检索功能。"},
            }).dump();
        }
        const std::string q     = RefPolicyJsonStr(args, "query");
        const int         maxR  = RefPolicyJsonInt(args, "max_results", 6, 1, 20);
        const auto        r     = SearchOnlineDatasheets(q, maxR, transport, cancel_flag);
        json              hitsJ = json::array();
        for (const auto& h : r.hits)
        {
            hitsJ.push_back({
                {"title", h.title},
                {"url", h.url},
                {"snippet", h.snippet},
                {"source_engine", h.source_engine},
            });
        }
        return json({
            {"ok", r.ok},
            {"query", r.query},
            {"hits", std::move(hitsJ)},
            {"error", r.error_message},
        }).dump();
    }
    if (tool_name == "fetch_webpage_text")
    {
        const std::string u = RefPolicyJsonStr(args, "url");
        if (!cfg.enable_web_search &&
            !lixteen::workspace::IsHttpUrlInActiveTrustedPolicy(u, true))
        {
            return json({
                {"ok", false},
                {"error", "用户已在 AI 设置中关闭联网检索功能。"},
            }).dump();
        }
        const int  maxChars = RefPolicyJsonInt(args, "max_chars", 14000, 200, 200000);
        const auto r        = FetchPublicWebpageText(u, maxChars, transport, cancel_flag);
        return json({
            {"ok", r.ok},
            {"url", r.source},
            {"source_type", r.source_type},
            {"title", r.title},
            {"truncated", r.truncated},
            {"content", r.content},
            {"error", r.error_message},
        }).dump();
    }
    return {};
}

namespace detail
{
bool IsSafePublicHttpUrl(std::string_view url, std::string* err_out)
{
    const std::string trimmed = TrimAscii(url);
    const std::string low     = ToLowerAscii(trimmed);
    if (!low.starts_with("http://") && !low.starts_with("https://"))
    {
        if (err_out) *err_out = "仅支持 http:// 或 https:// 公开网址。";
        return false;
    }
    const std::size_t schemeEnd = trimmed.find("://");
    const std::size_t hostStart = schemeEnd + 3;
    const std::size_t pathStart = trimmed.find_first_of("/?#", hostStart);
    const std::string authority = trimmed.substr(
        hostStart, (pathStart == std::string::npos) ? std::string::npos : (pathStart - hostStart));
    if (authority.empty() || authority.find('@') != std::string::npos)
    {
        if (err_out) *err_out = "URL 主机名无效或包含嵌入凭据。";
        return false;
    }
    std::string host = authority;
    if (host.front() == '[')
    {
        const std::size_t close = host.find(']');
        if (close == std::string::npos)
        {
            if (err_out) *err_out = "IPv6 主机格式无效。";
            return false;
        }
        host = host.substr(1, close - 1);
    }
    else
    {
        const std::size_t colon = host.find(':');
        if (colon != std::string::npos)
        {
            host = host.substr(0, colon);
        }
    }
    if (IsPrivateOrLoopbackHost(host))
    {
        if (err_out) *err_out = "安全策略已阻止访问本机/内网保留地址。";
        return false;
    }
    return true;
}
}  // namespace detail

}  // namespace lixteen::ai
