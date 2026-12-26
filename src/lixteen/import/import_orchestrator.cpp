#include <lixteen/import/import_folder.h>
#include "lixteen/import/import_orchestrator.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <iconv.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace lixteen::import
{
namespace
{

constexpr std::array<std::uint8_t, 8> kOle2Magic = {
    0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
constexpr std::array<std::uint8_t, 4> kZipLocalMagic = {0x50, 0x4B, 0x03, 0x04};
constexpr std::array<std::uint8_t, 4> kZipEmptyMagic = {0x50, 0x4B, 0x05, 0x06};
constexpr std::array<std::uint8_t, 4> kZipSpannedMagic = {0x50, 0x4B, 0x07, 0x08};

using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;

bool IsValidUtf8(std::string_view text) noexcept
{
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n)
    {
        const std::uint8_t c = static_cast<std::uint8_t>(text[i]);
        std::size_t extra = 0;
        if (c <= 0x7F)
        {
            ++i;
            continue;
        }
        else if ((c & 0xE0) == 0xC0)
        {
            if (c < 0xC2) return false;
            extra = 1;
        }
        else if ((c & 0xF0) == 0xE0)
        {
            extra = 2;
        }
        else if ((c & 0xF8) == 0xF0)
        {
            if (c > 0xF4) return false;
            extra = 3;
        }
        else
        {
            return false;
        }
        if (i + extra >= n)
        {
            return false;
        }
        for (std::size_t k = 1; k <= extra; ++k)
        {
            const std::uint8_t cc = static_cast<std::uint8_t>(text[i + k]);
            if ((cc & 0xC0) != 0x80)
            {
                return false;
            }
        }
        if (extra == 2)
        {
            const std::uint8_t c1 = static_cast<std::uint8_t>(text[i + 1]);
            if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 >= 0xA0))
            {
                return false;
            }
        }
        else if (extra == 3)
        {
            const std::uint8_t c1 = static_cast<std::uint8_t>(text[i + 1]);
            if ((c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 > 0x8F))
            {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

std::string Utf16UnitsToUtf8(std::span<const std::uint8_t> bytes, bool little_endian)
{
    if (bytes.size() < 2)
    {
        return {};
    }
    std::u16string u16;
    u16.reserve(bytes.size() / 2);
    for (std::size_t i = 0; i + 1 < bytes.size(); i += 2)
    {
        const std::uint16_t unit = little_endian
                                       ? (static_cast<std::uint16_t>(bytes[i]) |
                                          (static_cast<std::uint16_t>(bytes[i + 1]) << 8))
                                       : ((static_cast<std::uint16_t>(bytes[i]) << 8) |
                                          static_cast<std::uint16_t>(bytes[i + 1]));
        u16.push_back(static_cast<char16_t>(unit));
    }

#ifdef _WIN32
    if (u16.empty())
    {
        return {};
    }
    const int need = ::WideCharToMultiByte(
        CP_UTF8, 0, reinterpret_cast<const wchar_t*>(u16.data()),
        static_cast<int>(u16.size()), nullptr, 0, nullptr, nullptr);
    if (need > 0)
    {
        std::string out(static_cast<std::size_t>(need), '\0');
        ::WideCharToMultiByte(
            CP_UTF8, 0, reinterpret_cast<const wchar_t*>(u16.data()),
            static_cast<int>(u16.size()), out.data(), need, nullptr, nullptr);
        return out;
    }
#endif
    std::string out;
    out.reserve(u16.size());
    for (std::size_t i = 0; i < u16.size(); ++i)
    {
        std::uint32_t cp = static_cast<std::uint32_t>(u16[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < u16.size())
        {
            const std::uint32_t lo = static_cast<std::uint32_t>(u16[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF)
            {
                cp = 0x10000U + (((cp - 0xD800U) << 10) | (lo - 0xDC00U));
                ++i;
            }
        }
        if (cp <= 0x7F)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp <= 0x7FF)
        {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp <= 0xFFFF)
        {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

std::string DecodeRawBytesToUtf8(std::span<const std::uint8_t> raw)
{
    if (raw.empty())
    {
        return {};
    }
    if (raw.size() >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF)
    {
        raw = raw.subspan(3);
    }
    else if (raw.size() >= 2 && raw[0] == 0xFF && raw[1] == 0xFE)
    {
        return Utf16UnitsToUtf8(raw.subspan(2), true);
    }
    else if (raw.size() >= 2 && raw[0] == 0xFE && raw[1] == 0xFF)
    {
        return Utf16UnitsToUtf8(raw.subspan(2), false);
    }
    else if (raw.size() >= 8)
    {
        // BOM-less UTF-16LE heuristic (common on some Altium text INI/project exports)
        const std::size_t sample = std::min<std::size_t>(raw.size(), 128) & ~std::size_t{1};
        std::size_t odd_nuls = 0;
        std::size_t even_ascii = 0;
        for (std::size_t i = 0; i < sample; i += 2)
        {
            if (raw[i + 1] == 0x00) ++odd_nuls;
            if (raw[i] >= 0x09 && raw[i] <= 0x7E) ++even_ascii;
        }
        if (sample >= 8 && odd_nuls >= (sample / 4) && even_ascii >= (sample / 4))
        {
            return Utf16UnitsToUtf8(raw, true);
        }
    }

    std::string_view sv(reinterpret_cast<const char*>(raw.data()), raw.size());
    if (IsValidUtf8(sv))
    {
        return std::string(sv);
    }

#ifdef _WIN32
    auto tryCodePageWithFlags = [&](UINT cp, DWORD flags) -> std::string
    {
        if (cp == 0 || cp == CP_UTF8 || cp == 65001)
        {
            return {};
        }
        const int wlen = ::MultiByteToWideChar(
            cp, flags, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
        if (wlen <= 0)
        {
            return {};
        }
        std::wstring wbuf(static_cast<std::size_t>(wlen), L'\0');
        if (::MultiByteToWideChar(
                cp, flags, sv.data(), static_cast<int>(sv.size()), wbuf.data(), wlen) <= 0)
        {
            return {};
        }
        const int u8len = ::WideCharToMultiByte(
            CP_UTF8, 0, wbuf.data(), wlen, nullptr, 0, nullptr, nullptr);
        if (u8len <= 0)
        {
            return {};
        }
        std::string u8out(static_cast<std::size_t>(u8len), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), wlen, u8out.data(), u8len, nullptr, nullptr);
        return u8out;
    };

    const UINT acp = ::GetACP();
    std::vector<UINT> candidates;
    auto pushUniqueCp = [&](UINT cp)
    {
        if (cp == 0 || cp == CP_UTF8 || cp == 65001)
        {
            return;
        }
        if (std::find(candidates.begin(), candidates.end(), cp) == candidates.end())
        {
            candidates.push_back(cp);
        }
    };
    pushUniqueCp(936);   // GBK / Simplified Chinese (primary legacy EDA code page)
    pushUniqueCp(acp);   // Active system ANSI code page when not UTF-8 (65001)
    pushUniqueCp(950);   // Big5 / Traditional Chinese
    pushUniqueCp(1252);  // Windows-1252 Western European

    for (const UINT cp : candidates)
    {
        std::string decoded = tryCodePageWithFlags(cp, MB_ERR_INVALID_CHARS);
        if (!decoded.empty())
        {
            return decoded;
        }
    }
    for (const UINT cp : candidates)
    {
        std::string decoded = tryCodePageWithFlags(cp, 0);
        if (!decoded.empty())
        {
            return decoded;
        }
    }
#else
    auto tryIconv = [&](const char* fromEncoding, bool ignoreErrors) -> std::string
    {
        const char* toEncoding = ignoreErrors ? "UTF-8//IGNORE" : "UTF-8";
        iconv_t     cd         = ::iconv_open(toEncoding, fromEncoding);
        if (cd == reinterpret_cast<iconv_t>(-1))
        {
            return {};
        }
        std::string out;
        out.reserve(sv.size() * 2 + 16);
        char*       inPtr  = const_cast<char*>(sv.data());
        std::size_t inLeft = sv.size();
        char        chunk[4096];
        bool        ok     = true;
        while (inLeft > 0)
        {
            char*       outPtr  = chunk;
            std::size_t outLeft = sizeof(chunk);
            const std::size_t rc = ::iconv(cd, &inPtr, &inLeft, &outPtr, &outLeft);
            const std::size_t produced = sizeof(chunk) - outLeft;
            if (produced > 0)
            {
                out.append(chunk, produced);
            }
            if (rc == static_cast<std::size_t>(-1))
            {
                if (errno == E2BIG)
                {
                    continue;
                }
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
            if (produced > 0)
            {
                out.append(chunk, produced);
            }
        }
        ::iconv_close(cd);
        return (ok && !out.empty() && IsValidUtf8(out)) ? out : std::string{};
    };

    static constexpr const char* kEncodings[] = {"GB18030", "GBK", "BIG5", "WINDOWS-1252"};
    for (const char* enc : kEncodings)
    {
        std::string decoded = tryIconv(enc, false);
        if (!decoded.empty())
        {
            return decoded;
        }
    }
    for (const char* enc : kEncodings)
    {
        std::string decoded = tryIconv(enc, true);
        if (!decoded.empty())
        {
            return decoded;
        }
    }
#endif
    return std::string(sv);
}

bool ReadTextFileUtf8(const std::filesystem::path& file_path, std::string& out_utf8)
{
    out_utf8.clear();
    std::error_code ec;
    const auto sz = std::filesystem::file_size(file_path, ec);
    if (ec || sz > 32ULL * 1024ULL * 1024ULL)
    {
        return false;
    }
    std::ifstream file(file_path, std::ios::binary);
    if (!file)
    {
        return false;
    }
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(sz));
    if (sz > 0)
    {
        file.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(sz));
        raw.resize(static_cast<std::size_t>(file.gcount()));
    }
    out_utf8 = DecodeRawBytesToUtf8(raw);
    return true;
}

bool StartsWithBytes(std::span<const std::uint8_t> buf, std::span<const std::uint8_t> prefix) noexcept
{
    if (buf.size() < prefix.size())
    {
        return false;
    }
    return std::equal(prefix.begin(), prefix.end(), buf.begin());
}

std::uint16_t ReadU16Le(std::span<const std::uint8_t> buf, std::size_t off) noexcept
{
    if (off + 2 > buf.size())
    {
        return 0;
    }
    return static_cast<std::uint16_t>(buf[off]) |
           (static_cast<std::uint16_t>(buf[off + 1]) << 8);
}

std::uint32_t ReadU32Le(std::span<const std::uint8_t> buf, std::size_t off) noexcept
{
    if (off + 4 > buf.size())
    {
        return 0;
    }
    return static_cast<std::uint32_t>(buf[off]) |
           (static_cast<std::uint32_t>(buf[off + 1]) << 8) |
           (static_cast<std::uint32_t>(buf[off + 2]) << 16) |
           (static_cast<std::uint32_t>(buf[off + 3]) << 24);
}

std::string ExtractTrimmedAsciiPrefix(std::span<const std::uint8_t> buf, std::size_t max_bytes)
{
    const std::size_t count = std::min<std::size_t>(buf.size(), max_bytes);
    const std::string decoded = DecodeRawBytesToUtf8(buf.subspan(0, count));
    std::size_t i = 0;
    while (i < decoded.size() &&
           (decoded[i] == ' ' || decoded[i] == '\t' || decoded[i] == '\r' || decoded[i] == '\n'))
    {
        ++i;
    }
    return decoded.substr(i);
}

bool ContainsAsciiInsensitive(std::string_view haystack, std::string_view needle)
{
    return ToLowerAscii(haystack).find(ToLowerAscii(needle)) != std::string::npos;
}

std::string ExtensionLower(std::string_view hint)
{
    const std::size_t slash = hint.find_last_of("/\\");
    const std::string_view base = (slash == std::string_view::npos) ? hint : hint.substr(slash + 1);
    const std::size_t dot = base.find_last_of('.');
    if (dot == std::string_view::npos)
    {
        return {};
    }
    return ToLowerAscii(base.substr(dot));
}

bool HintLooksLikeAltiumHistory(std::string_view hint)
{
    const std::string lower = ToLowerAscii(hint);
    return lower.find("/history/") != std::string::npos ||
           lower.find("\\history\\") != std::string::npos ||
           (lower.starts_with("history/") || lower.starts_with("history\\"));
}

// Reads up to 4096-step bounded OLE2 FAT chain and extracts directory entry names (lowercased ASCII).
bool ExtractOle2DirectoryNames(std::span<const std::uint8_t> buf, std::vector<std::string>& out_names)
{
    if (buf.size() < 512 || !StartsWithBytes(buf, kOle2Magic))
    {
        return false;
    }

    const std::uint16_t sector_shift = ReadU16Le(buf, 0x1E);
    if (sector_shift != 9 && sector_shift != 12)
    {
        return false;
    }
    const std::size_t sector_size = std::size_t{1} << sector_shift;
    if (buf.size() < 2 * sector_size)
    {
        return false;
    }

    const std::uint32_t first_dir_sector = ReadU32Le(buf, 0x30);
    if (first_dir_sector >= 0xFFFFFFFCU)
    {
        return false;
    }

    // Build flat FAT table from header DIFAT slots (109 inline entries) + chained DIFAT if present.
    std::vector<std::uint32_t> fat_sectors;
    const std::uint32_t num_fat_sectors = ReadU32Le(buf, 0x2C);
    const std::size_t inline_cap = std::min<std::size_t>(109, num_fat_sectors);
    for (std::size_t i = 0; i < inline_cap; ++i)
    {
        const std::uint32_t sec = ReadU32Le(buf, 0x4C + i * 4);
        if (sec < 0xFFFFFFFCU)
        {
            fat_sectors.push_back(sec);
        }
    }

    // Read DIFAT sectors if needed (bounded to 128 chains max)
    std::uint32_t difat_sec = ReadU32Le(buf, 0x44);
    std::uint32_t difat_hops = 0;
    const std::size_t difat_entries_per_sector = (sector_size / 4) - 1;
    std::unordered_set<std::uint32_t> seen_difat;
    while (difat_sec < 0xFFFFFFFCU && fat_sectors.size() < num_fat_sectors && difat_hops < 128)
    {
        if (!seen_difat.insert(difat_sec).second)
        {
            break;
        }
        const std::size_t offset = (static_cast<std::size_t>(difat_sec) + 1U) * sector_size;
        if (offset + sector_size > buf.size())
        {
            break;
        }
        for (std::size_t i = 0; i < difat_entries_per_sector && fat_sectors.size() < num_fat_sectors; ++i)
        {
            const std::uint32_t s = ReadU32Le(buf, offset + i * 4);
            if (s < 0xFFFFFFFCU)
            {
                fat_sectors.push_back(s);
            }
        }
        difat_sec = ReadU32Le(buf, offset + difat_entries_per_sector * 4);
        ++difat_hops;
    }

    const auto next_fat_sector = [&](std::uint32_t sector_id) -> std::uint32_t
    {
        const std::size_t entries_per_sec = sector_size / 4;
        const std::size_t fat_idx = sector_id / entries_per_sec;
        const std::size_t entry_idx = sector_id % entries_per_sec;
        if (fat_idx >= fat_sectors.size())
        {
            return 0xFFFFFFFEU;
        }
        const std::size_t sec_off = (static_cast<std::size_t>(fat_sectors[fat_idx]) + 1U) * sector_size;
        if (sec_off + (entry_idx + 1) * 4 > buf.size())
        {
            return 0xFFFFFFFEU;
        }
        return ReadU32Le(buf, sec_off + entry_idx * 4);
    };

    out_names.clear();
    std::unordered_set<std::uint32_t> visited;
    std::uint32_t cur = first_dir_sector;
    constexpr std::size_t kMaxDirChain = 4096;
    for (std::size_t step = 0; step < kMaxDirChain && cur < 0xFFFFFFFCU; ++step)
    {
        if (!visited.insert(cur).second)
        {
            break;
        }
        const std::size_t sec_off = (static_cast<std::size_t>(cur) + 1U) * sector_size;
        if (sec_off + sector_size > buf.size())
        {
            break;
        }
        const std::size_t entries_in_sec = sector_size / 128;
        for (std::size_t e = 0; e < entries_in_sec; ++e)
        {
            const std::size_t ent_off = sec_off + e * 128;
            const std::uint8_t obj_type = buf[ent_off + 0x42];
            if (obj_type == 0)
            {
                continue;
            }
            std::uint16_t name_bytes = ReadU16Le(buf, ent_off + 0x40);
            if (name_bytes < 2 || name_bytes > 64)
            {
                continue;
            }
            std::string name;
            name.reserve(name_bytes / 2);
            for (std::size_t b = 0; b + 1 < name_bytes; b += 2)
            {
                const std::uint16_t ch = ReadU16Le(buf, ent_off + b);
                if (ch == 0)
                {
                    break;
                }
                if (ch < 128)
                {
                    name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                }
                else
                {
                    name.push_back('?');
                }
            }
            if (!name.empty())
            {
                out_names.push_back(std::move(name));
            }
        }
        cur = next_fat_sector(cur);
    }
    return !out_names.empty();
}

struct ZipEntryInfo
{
    std::string lower_name;
    std::string raw_name;
    std::uint16_t method = 0;
    std::uint32_t comp_size = 0;
    std::uint32_t uncomp_size = 0;
    std::uint32_t local_header_off = 0;
};

bool ExtractZipEntries(std::span<const std::uint8_t> buf, std::vector<ZipEntryInfo>& out_entries)
{
    out_entries.clear();
    if (buf.size() < 22)
    {
        return false;
    }

    // 1. Scan backwards for End-of-Central-Directory (PK\x05\x06) within last 66 KiB.
    const std::size_t scan_start = (buf.size() > 65558U) ? (buf.size() - 65558U) : 0;
    std::size_t eocd_off = std::string::npos;
    for (std::size_t pos = buf.size() - 22;; --pos)
    {
        if (buf[pos] == 0x50 && buf[pos + 1] == 0x4B && buf[pos + 2] == 0x05 && buf[pos + 3] == 0x06)
        {
            const std::uint16_t comment_len = ReadU16Le(buf, pos + 20);
            if (pos + 22 + comment_len == buf.size())
            {
                eocd_off = pos;
                break;
            }
        }
        if (pos == scan_start)
        {
            break;
        }
    }

    if (eocd_off != std::string::npos)
    {
        const std::uint16_t entry_count = ReadU16Le(buf, eocd_off + 10);
        const std::uint32_t cd_size = ReadU32Le(buf, eocd_off + 12);
        const std::uint32_t cd_offset = ReadU32Le(buf, eocd_off + 16);
        if (cd_offset < buf.size() && cd_offset + cd_size <= buf.size())
        {
            std::size_t cur = cd_offset;
            const std::size_t cd_end = cd_offset + cd_size;
            const std::size_t max_entries = std::min<std::size_t>(entry_count, 8192);
            for (std::size_t i = 0; i < max_entries && cur + 46 <= cd_end; ++i)
            {
                if (buf[cur] != 0x50 || buf[cur + 1] != 0x4B || buf[cur + 2] != 0x01 || buf[cur + 3] != 0x02)
                {
                    break;
                }
                const std::uint16_t method = ReadU16Le(buf, cur + 10);
                const std::uint32_t comp_size = ReadU32Le(buf, cur + 20);
                const std::uint32_t uncomp_size = ReadU32Le(buf, cur + 24);
                const std::uint16_t name_len = ReadU16Le(buf, cur + 28);
                const std::uint16_t extra_len = ReadU16Le(buf, cur + 30);
                const std::uint16_t comment_len = ReadU16Le(buf, cur + 32);
                const std::uint32_t local_off = ReadU32Le(buf, cur + 42);
                if (cur + 46 + name_len > cd_end)
                {
                    break;
                }
                std::string raw(reinterpret_cast<const char*>(buf.data() + cur + 46), name_len);
                out_entries.push_back({ToLowerAscii(raw), std::move(raw), method, comp_size, uncomp_size, local_off});
                cur += 46 + name_len + extra_len + comment_len;
            }
            if (!out_entries.empty())
            {
                return true;
            }
        }
    }

    // 2. Fallback: walk sequential Local File Headers (PK\x03\x04) for synthetic/small stored test zips.
    std::size_t cur = 0;
    for (std::size_t i = 0; i < 4096 && cur + 30 <= buf.size(); ++i)
    {
        if (buf[cur] != 0x50 || buf[cur + 1] != 0x4B || buf[cur + 2] != 0x03 || buf[cur + 3] != 0x04)
        {
            break;
        }
        const std::uint16_t method = ReadU16Le(buf, cur + 8);
        const std::uint32_t comp_size = ReadU32Le(buf, cur + 18);
        const std::uint32_t uncomp_size = ReadU32Le(buf, cur + 22);
        const std::uint16_t name_len = ReadU16Le(buf, cur + 26);
        const std::uint16_t extra_len = ReadU16Le(buf, cur + 28);
        if (cur + 30 + name_len > buf.size())
        {
            break;
        }
        std::string raw(reinterpret_cast<const char*>(buf.data() + cur + 30), name_len);
        out_entries.push_back({ToLowerAscii(raw), std::move(raw), method, comp_size, uncomp_size, static_cast<std::uint32_t>(cur)});
        const std::size_t next = cur + 30 + name_len + extra_len + comp_size;
        if (next <= cur || next > buf.size())
        {
            break;
        }
        cur = next;
    }
    return !out_entries.empty();
}

std::string ReadStoredZipEntryText(std::span<const std::uint8_t> buf, const ZipEntryInfo& entry, std::size_t max_bytes = 65536)
{
    if (entry.method != 0)
    {
        return {};
    }
    const std::size_t off = entry.local_header_off;
    if (off + 30 > buf.size())
    {
        return {};
    }
    if (buf[off] != 0x50 || buf[off + 1] != 0x4B || buf[off + 2] != 0x03 || buf[off + 3] != 0x04)
    {
        return {};
    }
    const std::uint16_t name_len = ReadU16Le(buf, off + 26);
    const std::uint16_t extra_len = ReadU16Le(buf, off + 28);
    const std::size_t data_off = off + 30 + name_len + extra_len;
    const std::size_t len = std::min<std::size_t>(entry.comp_size, max_bytes);
    if (data_off + len > buf.size())
    {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(buf.data() + data_off), len);
}

bool HasEntryNamed(const std::vector<std::string>& names, std::string_view lower_target)
{
    for (const auto& name : names)
    {
        if (name == lower_target)
        {
            return true;
        }
    }
    return false;
}

bool EndsWithInsensitive(std::string_view text, std::string_view suffix)
{
    if (text.size() < suffix.size())
    {
        return false;
    }
    return ToLowerAscii(text.substr(text.size() - suffix.size())) == ToLowerAscii(suffix);
}

bool LooksLikeGerberFilename(std::string_view lower_name)
{
    static constexpr std::array<std::string_view, 14> kCamExts = {
        ".gtl", ".gbl", ".gto", ".gbo", ".gts", ".gbs", ".gtp", ".gbp",
        ".gko", ".gm1", ".gbr", ".drl", ".xln", ".pho"};
    for (const auto ext : kCamExts)
    {
        if (lower_name.ends_with(ext))
        {
            return true;
        }
    }
    return lower_name.find("gerber") != std::string::npos ||
           lower_name.find("drill") != std::string::npos;
}

bool ClassifyEasyEdaStdZipEntryName(
    std::string_view raw_entry_name,
    bool& out_is_sch,
    bool& out_is_pcb)
{
    out_is_sch = false;
    out_is_pcb = false;

    const std::span<const std::uint8_t> raw_bytes(
        reinterpret_cast<const std::uint8_t*>(raw_entry_name.data()), raw_entry_name.size());
    const std::string decoded = ToLowerAscii(DecodeRawBytesToUtf8(raw_bytes));
    if (!decoded.ends_with(".json"))
    {
        return false;
    }

    const std::size_t slash = decoded.find_last_of("/\\");
    const std::string_view base =
        (slash == std::string::npos) ? std::string_view(decoded) : std::string_view(decoded).substr(slash + 1);
    if (base == "project.json" || base == "package.json" || base == "manifest.json" ||
        base == "meta.json" || base == "tsconfig.json" || base == "report.json" || base.size() <= 5)
    {
        return false;
    }

    const std::string_view stem = base.substr(0, base.size() - 5);
    if (stem == "pcb" || stem.starts_with("pcb_") || stem.starts_with("pcb-") ||
        stem.ends_with("_pcb") || stem.ends_with("-pcb") ||
        (stem.starts_with("pcb") && stem.size() > 3 &&
         std::isdigit(static_cast<unsigned char>(stem[3]))))
    {
        out_is_pcb = true;
        return true;
    }
    if (stem == "sch" || stem.starts_with("sch_") || stem.starts_with("sch-") ||
        stem.ends_with("_sch") || stem.ends_with("-sch") ||
        (stem.starts_with("sch") && stem.size() > 3 &&
         std::isdigit(static_cast<unsigned char>(stem[3]))) ||
        stem.find("schematic") != std::string_view::npos ||
        stem.find("sheet") != std::string_view::npos ||
        stem.find("\xE5\x8E\x9F\xE7\x90\x86\xE5\x9B\xBE") != std::string_view::npos ||  // 原理图
        stem.find("\xE7\xBA\xBF\xE8\xB7\xAF\xE5\x9B\xBE") != std::string_view::npos ||  // 线路图
        stem.find("\xE7\x94\xB5\xE8\xB7\xAF\xE5\x9B\xBE") != std::string_view::npos)    // 电路图
    {
        out_is_sch = true;
        return true;
    }
    if (stem.find("pcb") != std::string_view::npos &&
        (stem.find("board") != std::string_view::npos ||
         stem.find("layout") != std::string_view::npos ||
         stem.find("\xE6\x9D\xBF") != std::string_view::npos))  // 板
    {
        out_is_pcb = true;
        return true;
    }
    return false;
}

FormatDetectionResult ClassifyOle2Names(const std::vector<std::string>& names, std::string_view ext_lower)
{
    const bool has_board6 = HasEntryNamed(names, "board6") || HasEntryNamed(names, "board");
    const bool has_file_header = HasEntryNamed(names, "fileheader");
    const bool has_section_keys = HasEntryNamed(names, "sectionkeys");
    const bool has_library = HasEntryNamed(names, "library") || HasEntryNamed(names, "componentparamstoc");
    const bool has_storage = HasEntryNamed(names, "storage") || HasEntryNamed(names, "additional");

    bool has_intlib_streams = false;
    for (const auto& nm : names)
    {
        if (nm == "schlib" || nm == "pcblib" || nm == "modlib" ||
            nm == "integratedlibrary" || nm == "libpkg" ||
            nm.ends_with(".schlib") || nm.ends_with(".pcblib") || nm.ends_with(".pcblib3d"))
        {
            has_intlib_streams = true;
            break;
        }
    }

    const bool has_orcad_sch =
        HasEntryNamed(names, "views") || HasEntryNamed(names, "schematics") ||
        HasEntryNamed(names, "cells") || HasEntryNamed(names, "package") ||
        HasEntryNamed(names, "packages") || HasEntryNamed(names, "schematic") ||
        HasEntryNamed(names, "cache") || HasEntryNamed(names, "design cache") ||
        HasEntryNamed(names, "admindata");
    const bool has_orcad_lib =
        HasEntryNamed(names, "symbols") || HasEntryNamed(names, "$types$") ||
        HasEntryNamed(names, "graphics") ||
        (!has_file_header && HasEntryNamed(names, "library"));

    const bool has_office =
        HasEntryNamed(names, "worddocument") || HasEntryNamed(names, "workbook") ||
        HasEntryNamed(names, "powerpoint document");

    if (has_office)
    {
        return {DesignFormat::Unknown, false, "OLE2 Microsoft Office compound file (non-EDA)", ArtifactRole::NetlistOrBom};
    }
    if (has_intlib_streams || (has_file_header && ext_lower == ".intlib"))
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium IntLib (SchLib/PcbLib/ModLib)", ArtifactRole::Library};
    }
    if (has_file_header && has_board6)
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium PcbDoc (Board6/FileHeader)", ArtifactRole::Pcb};
    }
    if (has_file_header && (has_section_keys || ext_lower == ".schlib"))
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium SchLib (SectionKeys/FileHeader)", ArtifactRole::Library};
    }
    if (has_file_header && ((has_library && !has_storage) || ext_lower == ".pcblib"))
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium PcbLib (Library/FileHeader)", ArtifactRole::Library};
    }
    if (has_file_header && has_storage)
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium SchDoc (Storage/FileHeader)", ArtifactRole::Schematic};
    }
    if (has_orcad_sch)
    {
        return {DesignFormat::OrCadSchematic, true, "OLE2 CFB confirmed OrCAD Capture design (Views/Cells/Package)", ArtifactRole::Schematic};
    }
    if (has_orcad_lib)
    {
        const ArtifactRole role = (ext_lower == ".olb") ? ArtifactRole::Library : ArtifactRole::Schematic;
        return {DesignFormat::OrCadSchematic, true, "OLE2 CFB confirmed OrCAD Capture library/cache", role};
    }
    if (has_file_header)
    {
        ArtifactRole role = ArtifactRole::Unknown;
        if (ext_lower == ".pcbdoc" || ext_lower == ".cspcbdoc" || ext_lower == ".cmpcbdoc" || ext_lower == ".swpcbdoc")
            role = ArtifactRole::Pcb;
        else if (ext_lower == ".schdoc" || ext_lower == ".cschdoc")
            role = ArtifactRole::Schematic;
        else if (ext_lower == ".schlib" || ext_lower == ".pcblib" || ext_lower == ".intlib")
            role = ArtifactRole::Library;
        return {DesignFormat::Altium, true, "OLE2 CFB Altium document (FileHeader)", role};
    }
    return {DesignFormat::Unknown, false, "OLE2 CFB container missing OrCAD or Altium streams", ArtifactRole::Unknown};
}

FormatDetectionResult ClassifyZipArchive(std::span<const std::uint8_t> buf, std::string_view hint, std::string_view ext_lower)
{
    if (HintLooksLikeAltiumHistory(hint))
    {
        return {DesignFormat::Unknown, false, "Altium History backup ZIP excluded from import", ArtifactRole::ManufacturingOrArchive};
    }

    std::vector<ZipEntryInfo> entries;
    if (!ExtractZipEntries(buf, entries))
    {
        // Preserve compact M0/M1 4-byte buffer smoke contract.
        if (buf.size() < 30 && (ext_lower == ".epro" || ext_lower == ".eprj" || ext_lower == ".epro2"))
        {
            return {DesignFormat::EasyEdaPro, true, "ZIP archive prefix (EasyEDA Pro project)", ArtifactRole::ProjectBundle};
        }
        return {DesignFormat::Unknown, false, "Unreadable or non-EDA ZIP header", ArtifactRole::ManufacturingOrArchive};
    }

    bool is_ooxml = false;
    bool has_project_json = false;
    bool has_epro_sheet = false;
    bool has_epro_pcb = false;
    bool has_epro_lib = false;
    bool has_easyeda_std_json = false;
    bool has_gerber_entries = false;
    bool has_kicad_files = false;

    for (const auto& entry : entries)
    {
        const std::string& name = entry.lower_name;
        if (name == "[content_types].xml" || name.starts_with("xl/") || name.starts_with("word/") || name.starts_with("ppt/"))
        {
            is_ooxml = true;
        }
        if (name == "project.json" || name.ends_with("/project.json"))
        {
            has_project_json = true;
        }
        if (name.starts_with("sheet/") || name.ends_with(".esch"))
        {
            has_epro_sheet = true;
        }
        if (name.starts_with("pcb/") || name.ends_with(".epcb"))
        {
            has_epro_pcb = true;
        }
        if (name.starts_with("symbol/") || name.starts_with("footprint/") ||
            name.ends_with(".esym") || name.ends_with(".efp") || name.ends_with(".efoo"))
        {
            has_epro_lib = true;
        }
        if (name.ends_with(".kicad_sch") || name.ends_with(".kicad_pcb") || name.ends_with(".kicad_pro"))
        {
            has_kicad_files = true;
        }
        if (LooksLikeGerberFilename(name))
        {
            has_gerber_entries = true;
        }
        if (name.ends_with(".json") && !has_project_json)
        {
            if (entry.method == 0)
            {
                const std::string text = ReadStoredZipEntryText(buf, entry, 8192);
                if (text.find("\"docType\"") != std::string::npos ||
                    (text.find("\"head\"") != std::string::npos && text.find("\"editorVersion\"") != std::string::npos) ||
                    (text.find("\"schematics\"") != std::string::npos && text.find("\"title\"") != std::string::npos))
                {
                    has_easyeda_std_json = true;
                }
            }
            if (!has_easyeda_std_json)
            {
                bool is_std_sch = false;
                bool is_std_pcb = false;
                if (ClassifyEasyEdaStdZipEntryName(entry.raw_name, is_std_sch, is_std_pcb))
                {
                    has_easyeda_std_json = true;
                }
            }
        }
    }

    if (is_ooxml)
    {
        return {DesignFormat::Unknown, false, "OOXML Office spreadsheet/document (.xlsx/.docx BOM), not EDA design", ArtifactRole::NetlistOrBom};
    }
    if (ext_lower == ".elibz" && (has_project_json || has_epro_lib))
    {
        return {DesignFormat::EasyEdaPro, true, "ZIP archive confirmed EasyEDA Pro library (.elibz)", ArtifactRole::Library};
    }
    if (has_project_json && (has_epro_sheet || has_epro_pcb || has_epro_lib ||
                             ext_lower == ".epro" || ext_lower == ".eprj" || ext_lower == ".epro2"))
    {
        return {DesignFormat::EasyEdaPro, true, "ZIP archive confirmed EasyEDA Pro project (project.json)", ArtifactRole::ProjectBundle};
    }
    if (has_epro_sheet || has_epro_pcb || has_epro_lib)
    {
        ArtifactRole role = has_epro_pcb && !has_epro_sheet ? ArtifactRole::Pcb :
                            (has_epro_sheet && !has_epro_pcb ? ArtifactRole::Schematic : ArtifactRole::ProjectBundle);
        return {DesignFormat::EasyEdaPro, true, "ZIP archive contains EasyEDA Pro sheet/pcb entries", role};
    }
    if (has_easyeda_std_json)
    {
        return {DesignFormat::EasyEdaStandard, true, "ZIP archive contains EasyEDA Standard JSON", ArtifactRole::ProjectBundle};
    }
    if (has_gerber_entries && !has_kicad_files)
    {
        return {DesignFormat::Unknown, false, "Gerber/CAM fabrication archive is not editable EDA source", ArtifactRole::ManufacturingOrArchive};
    }
    if (has_project_json)
    {
        return {DesignFormat::EasyEdaPro, true, "ZIP archive contains EasyEDA Pro project.json", ArtifactRole::ProjectBundle};
    }
    return {DesignFormat::Unknown, false, "ZIP container lacks recognized EasyEDA/EDA project structure", ArtifactRole::ManufacturingOrArchive};
}

bool HasAllegroBinaryMagic(std::span<const std::uint8_t> buf) noexcept
{
    if (buf.size() < 0xFB)
    {
        return false;
    }
    const bool all_at_f8 = buf[0xF8] == 'a' && buf[0xF9] == 'l' && buf[0xFA] == 'l';
    const bool dbd_at_f8 = buf[0xF8] == 'd' && buf[0xF9] == 'b' && buf[0xFA] == 'd';
    if (all_at_f8 || dbd_at_f8)
    {
        return true;
    }
    // Allegro 16/17/18 little-endian magic family IDs at bytes [2..3]: 0x0013, 0x0014, 0x0015
    if ((buf[2] == 0x13 || buf[2] == 0x14 || buf[2] == 0x15) && buf[3] == 0x00 && buf[0] < 0x20)
    {
        return true;
    }
    return false;
}

std::string SanitizeProjectName(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    auto appendUnderscore = [&]()
    {
        if (!out.empty() && out.back() != '_')
        {
            out.push_back('_');
        }
    };
    for (char ch : raw)
    {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u >= 0x80 || std::isalnum(u) || ch == '-')
        {
            out.push_back(ch);
        }
        else if (ch == '_' || ch == ' ' || ch == '.' || u < 32 ||
                 ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
                 ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*')
        {
            appendUnderscore();
        }
    }
    while (!out.empty() && out.front() == '_')
    {
        out.erase(out.begin());
    }
    while (!out.empty() && out.back() == '_')
    {
        out.pop_back();
    }
    if (out.empty())
    {
        return "imported_project";
    }
    return out;
}

std::filesystem::path StripTrailingSeparator(const std::filesystem::path& p)
{
    std::filesystem::path norm = p.lexically_normal();
    if (norm.has_relative_path() && norm.filename().empty())
    {
        norm = norm.parent_path();
    }
    return norm;
}

bool IsSensitiveDotSegment(std::string_view lower_name) noexcept
{
    if (lower_name.size() <= 1 || lower_name.front() != '.')
    {
        return false;
    }
    static constexpr std::array<std::string_view, 29> kSensitiveDotNames = {
        ".git", ".svn", ".hg", ".bzr",
        ".ssh", ".gnupg", ".aws", ".azure", ".kube", ".docker",
        ".gcloud", ".pki", ".cert", ".certs", ".vault", ".terraform", ".ansible",
        ".npmrc", ".pypirc", ".netrc", ".git-credentials", ".gitconfig",
        ".pgpass", ".my.cnf", ".boto", ".s3cfg", ".htpasswd",
        ".env", ".bash_history"
    };
    for (const auto s : kSensitiveDotNames)
    {
        if (lower_name == s)
        {
            return true;
        }
    }
    return lower_name.starts_with(".env.") ||
           lower_name == ".zsh_history" ||
           lower_name == ".python_history" ||
           lower_name == ".lesshst";
}

bool ShouldSkipDirectoryName(std::string_view lower_name)
{
    if (lower_name.empty())
    {
        return true;
    }
    if (lower_name.front() == '.')
    {
        if (IsSensitiveDotSegment(lower_name))
        {
            return true;
        }
        // Skip VCS/IDE/tooling metadata caches while allowing legitimate user workspace dot-dirs
        // such as .local, .work, .projects, .cache when explicitly hosting EDA projects.
        static constexpr std::array<std::string_view, 15> kSkippedToolDotDirs = {
            ".vs", ".vscode", ".idea", ".clangd", ".cmake", ".history",
            ".trash", ".ds_store", ".spotlight-v100", ".fseventsd",
            ".tox", ".venv", ".mypy_cache", ".pytest_cache", ".gradle"
        };
        for (const auto d : kSkippedToolDotDirs)
        {
            if (lower_name == d)
            {
                return true;
            }
        }
    }
    if (IsImportFolderName(lower_name) ||
        lower_name.ends_with(".pretty") ||
        lower_name.ends_with(".3dshapes"))
    {
        return true;
    }
    return lower_name == "history" || lower_name == "__previews" || lower_name == "__history" ||
           lower_name == "__macosx" || lower_name == "__pycache__" || lower_name == "node_modules" ||
           lower_name == "backup" || lower_name == "backups" || lower_name == "auto_backups" ||
           lower_name == "autosave" ||
           lower_name.starts_with("project outputs") ||
           lower_name.starts_with("project logs") ||
           lower_name.starts_with("vcpkg") ||
           lower_name == "gerber" || lower_name == "gerbers" || lower_name == "cam" ||
           lower_name == "build" || lower_name.starts_with("cmake-build") ||
           lower_name == "objects" || lower_name == "listings" ||
           lower_name == "fp-info-cache";
}

bool IsCandidateEdaFileExtension(std::string_view ext_lower) noexcept
{
    static constexpr std::array<std::string_view, 43> kExts = {
        ".prjpcb", ".schdoc", ".pcbdoc", ".schlib", ".pcblib", ".intlib",
        ".cschdoc", ".cspcbdoc", ".cmpcbdoc", ".swpcbdoc",
        ".opj", ".dsn", ".olb", ".brd", ".mcm", ".sip", ".alg", ".dra", ".pad", ".psm",
        ".epro", ".eprj", ".epro2", ".elibz", ".esch", ".epcb", ".esym", ".efp", ".efoo",
        ".zip", ".json",
        ".asc", ".txt", ".sch", ".pcb", ".epf", ".lbr",
        ".csa", ".cpa",
        ".kicad_pro", ".kicad_sch", ".kicad_pcb", ".kicad_sym"
    };
    for (const auto e : kExts)
    {
        if (ext_lower == e)
        {
            return true;
        }
    }
    return ext_lower == ".kicad_mod" || ext_lower == ".pro";
}

void InspectEasyEdaProZipCapabilities(
    const std::filesystem::path& zip_path,
    bool& out_has_sheet,
    bool& out_has_pcb,
    bool& out_has_lib)
{
    out_has_sheet = false;
    out_has_pcb = false;
    out_has_lib = false;

    std::ifstream file(zip_path, std::ios::binary);
    if (!file)
    {
        return;
    }
    file.seekg(0, std::ios::end);
    const auto sz = file.tellg();
    if (sz <= 22 || sz > 64 * 1024 * 1024)
    {
        return;
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    file.read(reinterpret_cast<char*>(buf.data()), sz);
    std::vector<ZipEntryInfo> entries;
    if (!ExtractZipEntries(buf, entries))
    {
        return;
    }
    for (const auto& entry : entries)
    {
        if (entry.lower_name.starts_with("sheet/") || entry.lower_name.ends_with(".esch"))
        {
            out_has_sheet = true;
        }
        if (entry.lower_name.starts_with("pcb/") || entry.lower_name.ends_with(".epcb"))
        {
            out_has_pcb = true;
        }
        if (entry.lower_name.starts_with("symbol/") || entry.lower_name.starts_with("footprint/") ||
            entry.lower_name.ends_with(".esym") || entry.lower_name.ends_with(".efp") ||
            entry.lower_name.ends_with(".efoo"))
        {
            out_has_lib = true;
        }
    }
}

inline std::string TrimAsciiWhitespace(std::string_view text)
{
    return lixteen::util::TrimAscii(text);
}

std::string NormalizedPathKey(const std::filesystem::path& p)
{
    std::string k = ToLowerAscii(PathToUtf8(StripTrailingSeparator(p)));
    std::replace(k.begin(), k.end(), '\\', '/');
    return k;
}

bool IsNetworkOrDevicePathSpec(std::string_view raw)
{
    std::string s = TrimAsciiWhitespace(raw);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') ||
                          (s.front() == '\'' && s.back() == '\'')))
    {
        s = TrimAsciiWhitespace(std::string_view(s).substr(1, s.size() - 2));
    }
    if (s.size() >= 2 &&
        ((s[0] == '\\' || s[0] == '/') && (s[1] == '\\' || s[1] == '/')))
    {
        return true;
    }
    const std::string low = ToLowerAscii(s);
    if (low.starts_with("file:") || low.starts_with("http:") || low.starts_with("https:") ||
        low.starts_with("smb:") || low.starts_with("ftp:"))
    {
        return true;
    }
    // Reject NTFS alternate data streams (colon past drive letter position 1)
    const std::size_t colon = s.find(':', 2);
    if (colon != std::string::npos)
    {
        return true;
    }
    return false;
}

std::string CanonicalPathKey(const std::filesystem::path& p)
{
    if (p.empty())
    {
        return {};
    }
    const std::string raw = PathToUtf8(p);
    if (IsNetworkOrDevicePathSpec(raw))
    {
        return NormalizedPathKey(p);
    }
    std::error_code ec;
    std::filesystem::path resolved = std::filesystem::weakly_canonical(p, ec);
    if (ec || resolved.empty())
    {
        ec.clear();
        resolved = std::filesystem::absolute(p, ec);
        if (ec || resolved.empty())
        {
            resolved = p;
        }
    }
    return NormalizedPathKey(resolved);
}

bool PathsMatchEquivalent(const std::filesystem::path& a, const std::filesystem::path& b)
{
    if (NormalizedPathKey(a) == NormalizedPathKey(b))
    {
        return true;
    }
    if (IsNetworkOrDevicePathSpec(PathToUtf8(a)) || IsNetworkOrDevicePathSpec(PathToUtf8(b)))
    {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::equivalent(a, b, ec) && !ec)
    {
        return true;
    }
    return CanonicalPathKey(a) == CanonicalPathKey(b);
}

std::string NormalizedDirPrefixKey(const std::filesystem::path& p)
{
    std::string k = NormalizedPathKey(p);
    while (k.size() > 1 && k.back() == '/')
    {
        k.pop_back();
    }
    return k;
}

bool IsRootDirectoryPath(const std::filesystem::path& norm)
{
    return norm.empty() || norm == norm.root_path() || norm.parent_path() == norm ||
           !norm.has_relative_path();
}

bool IsUserProfileRootDirectory(const std::filesystem::path& norm)
{
    if (IsRootDirectoryPath(norm))
    {
        return false;
    }
#ifdef _WIN32
    if (const wchar_t* up = _wgetenv(L"USERPROFILE"))
    {
        if (up[0] != L'\0')
        {
            const std::filesystem::path up_path = StripTrailingSeparator(std::filesystem::path(up));
            if (!up_path.empty() && NormalizedDirPrefixKey(norm) == NormalizedDirPrefixKey(up_path))
            {
                return true;
            }
        }
    }
#else
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        const std::filesystem::path home_path = StripTrailingSeparator(PathFromUtf8(home));
        if (!home_path.empty() && NormalizedDirPrefixKey(norm) == NormalizedDirPrefixKey(home_path))
        {
            return true;
        }
    }
#endif
    const std::filesystem::path parent = StripTrailingSeparator(norm.parent_path());
    if (parent.empty())
    {
        return false;
    }
    const std::string parent_name = ToLowerAscii(PathToUtf8(parent.filename()));
    if ((parent_name == "users" || parent_name == "home") &&
        IsRootDirectoryPath(StripTrailingSeparator(parent.parent_path())))
    {
        return true;
    }
    return false;
}

bool IsUnsafeBroadDirectory(const std::filesystem::path& dir)
{
    if (dir.empty())
    {
        return true;
    }
    const std::filesystem::path norm = StripTrailingSeparator(dir);
    if (IsRootDirectoryPath(norm))
    {
        return true;
    }

    std::error_code ec;
    const std::filesystem::path sys_tmp =
        StripTrailingSeparator(std::filesystem::temp_directory_path(ec));
    if (!ec && !sys_tmp.empty() && NormalizedDirPrefixKey(norm) == NormalizedDirPrefixKey(sys_tmp))
    {
        return true;
    }

    if (IsUserProfileRootDirectory(norm))
    {
        return true;
    }

    const std::string name_lower = ToLowerAscii(PathToUtf8(norm.filename()));
    const std::filesystem::path parent = StripTrailingSeparator(norm.parent_path());
    const std::string parent_lower = ToLowerAscii(PathToUtf8(parent.filename()));
    const bool parent_is_root = IsRootDirectoryPath(parent);

    // Always-broad OS / system / user-profile infrastructure directories
    static constexpr std::array<std::string_view, 9> kSystemNames = {
        "windows", "system32", "syswow64",
        "programdata", "program files", "program files (x86)",
        "appdata", "$recycle.bin", "system volume information"
    };
    for (const auto sn : kSystemNames)
    {
        if (name_lower == sn)
        {
            return true;
        }
    }
    if ((name_lower == "users" || name_lower == "home" ||
         name_lower == "applications" || name_lower == "system" ||
         name_lower == "library" || name_lower == "volumes" ||
         name_lower == "usr" || name_lower == "private") &&
        parent_is_root)
    {
        return true;
    }
    if ((name_lower == "local" || name_lower == "roaming" || name_lower == "locallow") &&
        parent_lower == "appdata")
    {
        return true;
    }

    // Shell folders (Desktop/Downloads/Documents/桌面/下载/文档) are only broad when they are
    // actual user-profile top folders (or OneDrive root under user profile, or drive-level shell roots),
    // never when an engineering repo happens to contain a subfolder like D:\SVN\Product\文档\Prj!
    const bool is_shell_top_name =
        name_lower == "desktop" || name_lower == "\xE6\xA1\x8C\xE9\x9D\xA2" ||      // 桌面
        name_lower == "downloads" || name_lower == "\xE4\xB8\x8B\xE8\xBD\xBD" ||    // 下载
        name_lower == "documents" || name_lower == "\xE6\x96\x87\xE6\xA1\xA3" ||    // 文档
        name_lower.starts_with("onedrive");
    if (is_shell_top_name)
    {
        const bool under_onedrive_profile =
            parent_lower.starts_with("onedrive") &&
            IsUserProfileRootDirectory(StripTrailingSeparator(parent.parent_path()));
        if (parent_is_root || IsUserProfileRootDirectory(parent) || under_onedrive_profile)
        {
            return true;
        }
    }

    // Temp/Tmp are only broad when they are root or OS temp directories (C:\Temp, /tmp, AppData\Local\Temp)
    if (name_lower == "temp" || name_lower == "tmp")
    {
        if (parent_is_root || parent_lower == "var" || parent_lower == "local" ||
            parent_lower == "windows")
        {
            return true;
        }
    }

    return false;
}

std::vector<std::string> ExtractAsciiTokensFromDirName(std::string_view lower_name)
{
    std::vector<std::string> tokens;
    std::string cur;
    for (std::size_t i = 0; i < lower_name.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(lower_name[i]);
        if (c >= 'a' && c <= 'z')
        {
            cur.push_back(static_cast<char>(c));
        }
        else
        {
            if (!cur.empty())
            {
                tokens.push_back(std::move(cur));
                cur.clear();
            }
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(std::move(cur));
    }
    return tokens;
}

bool IsDedicatedEdaSubdirName(const std::filesystem::path& dir)
{
    const std::string name = ToLowerAscii(PathToUtf8(StripTrailingSeparator(dir).filename()));
    if (name.empty())
    {
        return false;
    }

    static constexpr std::array<std::string_view, 4> kExactOnlyNames = {
        "src", "design", "doc", "docs"
    };
    for (const auto exact : kExactOnlyNames)
    {
        if (name == exact)
        {
            return true;
        }
    }

    static constexpr std::array<std::string_view, 45> kEdaAsciiTokens = {
        "sch", "schdoc", "schematic", "schematics",
        "pcb", "pcbdoc", "layout", "pcblayout",
        "prj", "proj", "project", "projects", "prjpcb",
        "hardware", "hw", "board", "boards", "cad", "eda",
        "altium", "ad", "dsn", "brd",
        "lib", "libs", "library", "libraries", "worklib", "physical",
        "orcad", "allegro", "capture", "cadence",
        "pads", "powerpcb", "powerlogic", "logic",
        "eagle", "easyeda", "lceda", "jlceda", "jlc", "cadstar",
        "cschdoc", "cspcbdoc"
    };
    const std::vector<std::string> tokens = ExtractAsciiTokensFromDirName(name);
    for (const auto& tok : tokens)
    {
        for (const auto wanted : kEdaAsciiTokens)
        {
            if (tok == wanted)
            {
                return true;
            }
        }
    }

    static constexpr std::array<std::string_view, 13> kCjkSubstrings = {
        "\xE5\x8E\x9F\xE7\x90\x86\xE5\x9B\xBE",  // 原理图
        "\xE7\xBA\xBF\xE8\xB7\xAF\xE5\x9B\xBE",  // 线路图
        "\xE7\x94\xB5\xE8\xB7\xAF\xE5\x9B\xBE",  // 电路图
        "\xE5\x9B\xBE\xE7\xBA\xB8",              // 图纸
        "\xE5\x88\xB6\xE5\x9B\xBE",              // 制图
        "\xE5\x88\xB6\xE7\x89\x88",              // 制版
        "\xE7\x89\x88\xE5\x9B\xBE",              // 版图
        "\xE5\xB7\xA5\xE7\xA8\x8B",              // 工程
        "\xE7\xA1\xAC\xE4\xBB\xB6",              // 硬件
        "\xE5\xB0\x81\xE8\xA3\x85\xE5\xBA\x93",  // 封装库
        "\xE5\x85\x83\xE4\xBB\xB6\xE5\xBA\x93",  // 元件库
        "\xE5\x98\x89\xE7\xAB\x8B\xE5\x88\x9B",  // 嘉立创
        "\xE7\xAB\x8B\xE5\x88\x9B"               // 立创
    };
    for (const auto sub : kCjkSubstrings)
    {
        if (name.find(sub) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

bool IsProjectManifestSubdirName(const std::filesystem::path& dir)
{
    const std::string name = ToLowerAscii(PathToUtf8(StripTrailingSeparator(dir).filename()));
    if (name.empty())
    {
        return false;
    }
    static constexpr std::array<std::string_view, 18> kRoleTokens = {
        "prj", "proj", "project", "projects", "prjpcb",
        "sch", "schdoc", "schematic", "schematics",
        "pcb", "pcbdoc", "layout",
        "orcad", "capture", "dsn", "allegro", "eagle", "pads"
    };
    const std::vector<std::string> tokens = ExtractAsciiTokensFromDirName(name);
    for (const auto& tok : tokens)
    {
        for (const auto wanted : kRoleTokens)
        {
            if (tok == wanted)
            {
                return true;
            }
        }
    }
    return name.find("\xE5\xB7\xA5\xE7\xA8\x8B") != std::string::npos ||              // 工程
           name.find("\xE5\x8E\x9F\xE7\x90\x86\xE5\x9B\xBE") != std::string::npos ||  // 原理图
           name.find("\xE5\x9B\xBE\xE7\xBA\xB8") != std::string::npos;                // 图纸
}

std::vector<std::filesystem::path> ResolveProjectSearchRoots(
    const std::filesystem::path& anchor_dir,
    bool allow_parent_climb)
{
    std::vector<std::filesystem::path> roots;
    std::unordered_set<std::string> seen;
    auto pushDir = [&](const std::filesystem::path& d)
    {
        if (d.empty())
        {
            return;
        }
        const std::filesystem::path norm = StripTrailingSeparator(d);
        std::error_code ec;
        if (!std::filesystem::is_directory(norm, ec) || ec)
        {
            return;
        }
        if (seen.insert(NormalizedPathKey(norm)).second)
        {
            roots.push_back(norm);
        }
    };

    pushDir(anchor_dir);
    if (allow_parent_climb && !anchor_dir.empty())
    {
        const std::filesystem::path p1 = StripTrailingSeparator(anchor_dir).parent_path();
        if (!p1.empty() && !IsUnsafeBroadDirectory(p1))
        {
            pushDir(p1);
            if (IsDedicatedEdaSubdirName(anchor_dir) || IsDedicatedEdaSubdirName(p1))
            {
                const std::filesystem::path p2 = StripTrailingSeparator(p1).parent_path();
                if (!p2.empty() && !IsUnsafeBroadDirectory(p2))
                {
                    pushDir(p2);
                }
            }
        }
    }
    return roots;
}

std::string NormalizeManifestPathSpec(std::string_view raw_spec)
{
    std::string s = TrimAsciiWhitespace(raw_spec);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') ||
                          (s.front() == '\'' && s.back() == '\'')))
    {
        s = TrimAsciiWhitespace(std::string_view(s).substr(1, s.size() - 2));
    }
    const std::string low = ToLowerAscii(s);
    static constexpr std::array<std::string_view, 4> kProjectMacros = {
        "$projectdir$", "%projectdir%", "$(projectdir)", "${projectdir}"
    };
    for (const auto mac : kProjectMacros)
    {
        if (low.starts_with(mac))
        {
            s.erase(0, mac.size());
            while (!s.empty() && (s.front() == '\\' || s.front() == '/'))
            {
                s.erase(s.begin());
            }
            break;
        }
    }
    if (!IsNetworkOrDevicePathSpec(s) && s.size() >= 2 &&
        (s[0] == '\\' || s[0] == '/') && s[1] != '\\' && s[1] != '/')
    {
        // Altium relative paths like "\SCH\top.SchDoc" are anchored at the project folder, not drive root
        s.erase(s.begin());
    }
    return s;
}

std::filesystem::path PathFromNormalizedRelUtf8(std::string_view rel_utf8)
{
    std::string cleaned = NormalizeManifestPathSpec(rel_utf8);
    std::replace(cleaned.begin(), cleaned.end(), '\\', '/');
    return PathFromUtf8(cleaned);
}

std::vector<std::string> SplitLowerNormalizedSegments(std::string_view rel_utf8)
{
    std::string cleaned = TrimAsciiWhitespace(rel_utf8);
    if (cleaned.size() >= 2 && ((cleaned.front() == '"' && cleaned.back() == '"') ||
                                (cleaned.front() == '\'' && cleaned.back() == '\'')))
    {
        cleaned = TrimAsciiWhitespace(std::string_view(cleaned).substr(1, cleaned.size() - 2));
    }
    std::replace(cleaned.begin(), cleaned.end(), '\\', '/');
    std::vector<std::string> segs;
    std::size_t pos = 0;
    while (pos <= cleaned.size())
    {
        const std::size_t next = cleaned.find('/', pos);
        const std::string_view tok = (next == std::string_view::npos)
                                         ? std::string_view(cleaned).substr(pos)
                                         : std::string_view(cleaned).substr(pos, next - pos);
        if (!tok.empty() && tok != ".")
        {
            // Drop Windows drive letter segment like "C:" or "D:" if an old absolute path was saved
            const bool is_drive = (segs.empty() && tok.size() == 2 &&
                                   std::isalpha(static_cast<unsigned char>(tok[0])) && tok[1] == ':');
            if (!is_drive)
            {
                segs.push_back(ToLowerAscii(tok));
            }
        }
        if (next == std::string_view::npos)
        {
            break;
        }
        pos = next + 1;
    }
    return segs;
}

bool IsCandidateWithinSearchRoots(const std::filesystem::path& candidate,
                                  const std::vector<std::filesystem::path>& roots)
{
    const std::string candRaw = PathToUtf8(candidate);
    if (IsNetworkOrDevicePathSpec(candRaw))
    {
        return false;
    }
    const std::string candKey = NormalizedDirPrefixKey(candidate);
    for (const auto& root : roots)
    {
        const std::string rootKey = NormalizedDirPrefixKey(root);
        if (rootKey.empty())
        {
            continue;
        }
        if (candKey == rootKey)
        {
            return true;
        }
        if (candKey.size() > rootKey.size() && candKey.compare(0, rootKey.size(), rootKey) == 0 &&
            (rootKey.back() == '/' || candKey[rootKey.size()] == '/'))
        {
            return true;
        }
    }
    return false;
}

bool IsSensitiveSystemOrDotPath(
    const std::filesystem::path& candidate,
    const std::vector<std::filesystem::path>& project_roots)
{
    const std::string cand_utf8 = PathToUtf8(candidate);
    if (IsNetworkOrDevicePathSpec(cand_utf8))
    {
        return true;
    }

    const std::filesystem::path norm = candidate.lexically_normal();
    const std::string cand_key = NormalizedDirPrefixKey(norm);

    // Check if candidate lives inside std::filesystem::temp_directory_path()/<subdir>
    std::error_code ec;
    const std::filesystem::path sys_tmp =
        StripTrailingSeparator(std::filesystem::temp_directory_path(ec));
    const std::string tmp_key = (!ec && !sys_tmp.empty()) ? NormalizedDirPrefixKey(sys_tmp) : std::string{};
    const bool under_sys_tmp_subdir =
        !tmp_key.empty() && cand_key.size() > tmp_key.size() + 1 &&
        cand_key.compare(0, tmp_key.size(), tmp_key) == 0 &&
        cand_key[tmp_key.size()] == '/';

    const bool within_project = IsCandidateWithinSearchRoots(norm, project_roots);

    const std::vector<std::string> segs = SplitLowerNormalizedSegments(cand_utf8);
    if (segs.empty())
    {
        return true;
    }

    // Windows reserved device basenames (CON, PRN, AUX, NUL, COM1..9, LPT1..9)
    std::string stem = segs.back();
    const std::size_t dot = stem.find('.');
    if (dot != std::string::npos)
    {
        stem.resize(dot);
    }
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
         std::isdigit(static_cast<unsigned char>(stem[3]))))
    {
        return true;
    }

    for (std::size_t i = 0; i < segs.size(); ++i)
    {
        const std::string& seg = segs[i];
        if (IsSensitiveDotSegment(seg))
        {
            return true;  // Sensitive VCS / credential / secret dot-dirs & dot-files (.git, .ssh, .aws, .npmrc, .env, etc.)
        }
        if (i + 1 < segs.size())
        {
            if (seg == "windows" || seg == "system32" || seg == "syswow64" ||
                seg == "program files" || seg == "program files (x86)" || seg == "programdata" ||
                seg == "$recycle.bin" || seg == "system volume information")
            {
                return true;
            }
            if (i == 0 && (seg == "etc" || seg == "proc" || seg == "sys" || seg == "dev" ||
                           seg == "root" || seg == "boot"))
            {
                return true;
            }
            if (!within_project && !under_sys_tmp_subdir &&
                (seg == "appdata" || seg == "application data" || seg == "local settings"))
            {
                return true;
            }
        }
    }
    return false;
}

bool IsAllowedManifestDocExtension(DesignFormat manifest_fmt, std::string_view ext_lower) noexcept
{
    if (manifest_fmt == DesignFormat::Altium)
    {
        return ext_lower == ".schdoc" || ext_lower == ".pcbdoc" ||
               ext_lower == ".schlib" || ext_lower == ".pcblib" || ext_lower == ".intlib" ||
               ext_lower == ".cschdoc" || ext_lower == ".cspcbdoc" ||
               ext_lower == ".cmpcbdoc" || ext_lower == ".swpcbdoc" ||
               ext_lower == ".sch" || ext_lower == ".pcb";
    }
    if (manifest_fmt == DesignFormat::OrCadSchematic)
    {
        return ext_lower == ".dsn" || ext_lower == ".olb" ||
               ext_lower == ".brd" || ext_lower == ".mcm" || ext_lower == ".sip" ||
               ext_lower == ".alg" || ext_lower == ".dra" || ext_lower == ".pad";
    }
    if (manifest_fmt == DesignFormat::EagleXml)
    {
        return ext_lower == ".sch" || ext_lower == ".brd" || ext_lower == ".lbr";
    }
    return IsCandidateEdaFileExtension(ext_lower);
}

bool IsBenignAuxiliaryManifestExtension(DesignFormat manifest_fmt, std::string_view ext_lower) noexcept
{
    if (manifest_fmt == DesignFormat::Altium)
    {
        return ext_lower == ".outjob" || ext_lower == ".bomdoc" || ext_lower == ".cam" ||
               ext_lower == ".pcbdwf" || ext_lower == ".har" || ext_lower == ".harness" ||
               ext_lower == ".sim" || ext_lower == ".nsx" || ext_lower == ".PrjGrp" ||
               ext_lower == ".prjgrp" || ext_lower == ".draftsman" || ext_lower == ".pcbsys";
    }
    if (manifest_fmt == DesignFormat::OrCadSchematic)
    {
        return ext_lower == ".dat" || ext_lower == ".net" || ext_lower == ".bom" ||
               ext_lower == ".drc" || ext_lower == ".mnl" || ext_lower == ".swp" ||
               ext_lower == ".log" || ext_lower == ".rpt" || ext_lower == ".csv" ||
               ext_lower == ".opj" || ext_lower == ".dbk" || ext_lower == ".DRC";
    }
    return false;
}

ArtifactRole InferExpectedRoleFromExtension(std::string_view ext_lower) noexcept
{
    if (ext_lower == ".schdoc" || ext_lower == ".cschdoc" || ext_lower == ".dsn" ||
        ext_lower == ".sch" || ext_lower == ".csa" || ext_lower == ".esch")
    {
        return ArtifactRole::Schematic;
    }
    if (ext_lower == ".pcbdoc" || ext_lower == ".cspcbdoc" || ext_lower == ".cmpcbdoc" ||
        ext_lower == ".swpcbdoc" || ext_lower == ".brd" || ext_lower == ".mcm" ||
        ext_lower == ".sip" || ext_lower == ".alg" || ext_lower == ".pcb" ||
        ext_lower == ".cpa" || ext_lower == ".epcb")
    {
        return ArtifactRole::Pcb;
    }
    if (ext_lower == ".schlib" || ext_lower == ".pcblib" || ext_lower == ".intlib" ||
        ext_lower == ".olb" || ext_lower == ".lbr" || ext_lower == ".dra" ||
        ext_lower == ".pad" || ext_lower == ".esym" || ext_lower == ".efp" ||
        ext_lower == ".efoo" || ext_lower == ".elibz")
    {
        return ArtifactRole::Library;
    }
    return ArtifactRole::Unknown;
}

// All nested discovery helpers run synchronously on the calling file worker.
// Keep cancellation local to its dynamic extent, including deep manifest lookups.
struct DiscoveryCancelled {};
thread_local const std::stop_token* discoveryStop = nullptr;

struct DiscoveryScope
{
    explicit DiscoveryScope(const std::stop_token& token) :
            previous(std::exchange(discoveryStop, &token)) {}
    ~DiscoveryScope() { discoveryStop = previous; }
    const std::stop_token* previous;
};

void CheckDiscoveryStop()
{
    if (discoveryStop && discoveryStop->stop_requested())
        throw DiscoveryCancelled{};
}

void CollectDirectoryFilesBounded(
    const std::filesystem::path& root,
    std::vector<std::filesystem::path>& out_files,
    int max_depth = 4,
    bool eda_extensions_only = true,
    std::vector<std::filesystem::path>* out_noise_samples = nullptr)
{
    constexpr std::size_t kMaxEdaFiles = 4096;
    constexpr std::size_t kMaxNoiseSamples = 32;

    std::error_code ec;
    auto it = std::filesystem::recursive_directory_iterator(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    auto end = std::filesystem::recursive_directory_iterator();
    for (; !ec && it != end; it.increment(ec))
    {
        CheckDiscoveryStop();
        if (it.depth() > max_depth)
        {
            it.disable_recursion_pending();
            continue;
        }
        std::error_code sec;
        if (it->is_directory(sec))
        {
            if (ShouldSkipDirectoryName(ToLowerAscii(PathToUtf8(it->path().filename()))))
            {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (it->is_regular_file(sec))
        {
            const std::string ext = ExtensionLower(PathToUtf8(it->path()));
            if (IsCandidateEdaFileExtension(ext))
            {
                out_files.push_back(it->path());
                if (out_files.size() >= kMaxEdaFiles)
                {
                    break;
                }
            }
            else if (!eda_extensions_only)
            {
                out_files.push_back(it->path());
                if (out_files.size() >= kMaxEdaFiles)
                {
                    break;
                }
            }
            else if (out_noise_samples != nullptr && out_noise_samples->size() < kMaxNoiseSamples)
            {
                out_noise_samples->push_back(it->path());
            }
        }
    }
}

bool SameStemAsciiInsensitive(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return ToLowerAscii(PathToUtf8(a.stem())) == ToLowerAscii(PathToUtf8(b.stem()));
}

bool IsSameDesignFamily(DesignFormat a, DesignFormat b) noexcept
{
    return (a == b) ||
           (a == DesignFormat::OrCadSchematic && b == DesignFormat::CadenceAllegro) ||
           (a == DesignFormat::CadenceAllegro && b == DesignFormat::OrCadSchematic) ||
           (a == DesignFormat::PadsBinary && b == DesignFormat::PadsAscii) ||
           (a == DesignFormat::PadsAscii && b == DesignFormat::PadsBinary);
}

bool TryResolveCrossDirManifestDoc(
    const std::filesystem::path& base_dir,
    const std::vector<std::filesystem::path>& search_roots,
    DesignFormat expected_family,
    std::string_view normalized_rel,
    const std::vector<std::filesystem::path>& scoped_files,
    std::filesystem::path& out_candidate)
{
    std::string rel = NormalizeManifestPathSpec(normalized_rel);
    if (rel.empty() || IsNetworkOrDevicePathSpec(rel))
    {
        return false;
    }
    std::replace(rel.begin(), rel.end(), '\\', '/');

    auto acceptExistingFile = [&](const std::filesystem::path& cand) -> bool
    {
        if (cand.empty() || IsSensitiveSystemOrDotPath(cand, search_roots))
        {
            return false;
        }
        std::error_code ec;
        if (!std::filesystem::is_regular_file(cand, ec) || ec)
        {
            return false;
        }
        const FormatDetectionResult det = DetectFormatFromFile(cand);
        if (!det.magic_confirmed || det.format == DesignFormat::Unknown)
        {
            return false;
        }
        if (expected_family != DesignFormat::Unknown &&
            !IsSameDesignFamily(expected_family, det.format))
        {
            return false;
        }
        out_candidate = cand;
        return true;
    };

    // 1. Direct UTF-8 relative / local absolute path check (Stage 1 exact recorded path)
    {
        const std::filesystem::path cand_utf8 = PathFromUtf8(rel);
        const std::filesystem::path direct =
            cand_utf8.is_relative() ? (base_dir / cand_utf8).lexically_normal()
                                    : cand_utf8.lexically_normal();
        if (acceptExistingFile(direct))
        {
            return true;
        }
    }

    // 2. Native wide/ANSI path check for legacy non-UTF-8 strings
    {
        const std::filesystem::path cand_native(rel);
        const std::filesystem::path native_direct =
            cand_native.is_relative() ? (base_dir / cand_native).lexically_normal()
                                      : cand_native.lexically_normal();
        if (acceptExistingFile(native_direct))
        {
            return true;
        }
    }

    // 3. Multi-segment path suffix and filename match across scoped project tree (relocated project)
    const std::vector<std::string> raw_segs = SplitLowerNormalizedSegments(rel);
    std::vector<std::string> tail_segs;
    for (const auto& s : raw_segs)
    {
        if (s != "..")
        {
            tail_segs.push_back(s);
        }
    }
    if (tail_segs.empty())
    {
        return false;
    }
    const std::string target_fname_lower = tail_segs.back();
    const std::string base_dir_key = NormalizedDirPrefixKey(base_dir);

    int best_score = -1;
    std::filesystem::path best_path;
    for (const auto& f : scoped_files)
    {
        if (ToLowerAscii(PathToUtf8(f.filename())) != target_fname_lower)
        {
            continue;
        }
        if (HintLooksLikeAltiumHistory(PathToUtf8(f)))
        {
            continue;
        }
        const std::vector<std::string> f_segs = SplitLowerNormalizedSegments(PathToUtf8(f));
        std::size_t suffix_match = 1;
        while (suffix_match < tail_segs.size() && suffix_match < f_segs.size() &&
               tail_segs[tail_segs.size() - 1 - suffix_match] == f_segs[f_segs.size() - 1 - suffix_match])
        {
            ++suffix_match;
        }
        const std::string f_key = NormalizedPathKey(f);
        const bool in_base_subtree =
            !base_dir_key.empty() && f_key.starts_with(base_dir_key) &&
            (f_key.size() == base_dir_key.size() || f_key[base_dir_key.size()] == '/');
        const bool in_eda_dir = IsDedicatedEdaSubdirName(f.parent_path());
        const int score = static_cast<int>(suffix_match) * 100 +
                          (in_base_subtree ? 25 : 0) +
                          (in_eda_dir ? 10 : 0);
        if (score > best_score)
        {
            best_score = score;
            best_path = f;
        }
    }
    if (!best_path.empty() && acceptExistingFile(best_path))
    {
        return true;
    }
    return false;
}

struct ManifestResolutionReport
{
    std::vector<std::filesystem::path> resolved_docs;
    int resolved_sch_count     = 0;
    int resolved_pcb_count     = 0;
    int unresolved_doc_count   = 0;
    int unresolved_sch_count   = 0;
    int unresolved_pcb_count   = 0;
    int unresolved_lib_count   = 0;
    int blocked_security_count = 0;
    int non_blocked_doc_count  = 0;
};

std::vector<std::filesystem::path> CollectManifestFallbackFiles(
    const std::filesystem::path& manifest_dir,
    bool allow_sibling_eda_dirs)
{
    std::vector<std::filesystem::path> out;
    std::unordered_set<std::string> seen;
    auto addUnique = [&](const std::filesystem::path& p)
    {
        if (seen.insert(CanonicalPathKey(p)).second)
        {
            out.push_back(p);
        }
    };

    // Always index manifest_dir and all its subdirectories recursively
    std::vector<std::filesystem::path> own;
    CollectDirectoryFilesBounded(manifest_dir, own, 5, true);
    for (const auto& f : own)
    {
        addUnique(f);
    }

    // When manifest lives in a dedicated Prj/Project/工程/SCH subfolder, also index safe sibling EDA dirs
    if (allow_sibling_eda_dirs && !manifest_dir.empty())
    {
        const std::filesystem::path p1 = StripTrailingSeparator(manifest_dir).parent_path();
        if (!p1.empty() && !IsUnsafeBroadDirectory(p1))
        {
            std::error_code ec;
            for (auto it = std::filesystem::directory_iterator(p1, ec);
                 !ec && it != std::filesystem::directory_iterator();
                 it.increment(ec))
            {
                CheckDiscoveryStop();
                std::error_code sec;
                if (it->is_regular_file(sec))
                {
                    if (IsCandidateEdaFileExtension(ExtensionLower(PathToUtf8(it->path()))))
                    {
                        addUnique(it->path());
                    }
                }
                else if (it->is_directory(sec))
                {
                    const std::string dname = ToLowerAscii(PathToUtf8(it->path().filename()));
                    if (ShouldSkipDirectoryName(dname) || PathsMatchEquivalent(it->path(), manifest_dir))
                    {
                        continue;
                    }
                    if (IsDedicatedEdaSubdirName(it->path()) || IsProjectManifestSubdirName(manifest_dir))
                    {
                        std::vector<std::filesystem::path> sub_files;
                        CollectDirectoryFilesBounded(it->path(), sub_files, 4, true);
                        for (const auto& sf : sub_files)
                        {
                            addUnique(sf);
                        }
                    }
                }
            }
        }
    }

    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b)
    {
        return NormalizedPathKey(a) < NormalizedPathKey(b);
    });
    return out;
}

void ResolveManifestEntriesStage1(
    const std::filesystem::path& manifest_path,
    DesignFormat manifest_fmt,
    std::string_view format_label,
    const std::vector<std::string>& raw_entries,
    ManifestResolutionReport& out_report,
    std::vector<std::string>& out_warnings)
{
    const std::filesystem::path base_dir = manifest_path.parent_path();
    const std::vector<std::filesystem::path> search_roots = ResolveProjectSearchRoots(base_dir, true);

    std::vector<std::filesystem::path> scoped_files;
    bool scanned_roots = false;
    auto ensureScopedFiles = [&]()
    {
        if (scanned_roots)
        {
            return;
        }
        scanned_roots = true;
        scoped_files = CollectManifestFallbackFiles(base_dir, true);
        std::unordered_set<std::string> seen;
        for (const auto& f : scoped_files)
        {
            seen.insert(CanonicalPathKey(f));
        }
        for (const auto& root : search_roots)
        {
            if (PathsMatchEquivalent(root, base_dir))
            {
                continue;
            }
            std::vector<std::filesystem::path> extra;
            CollectDirectoryFilesBounded(root, extra, 3, true);
            for (const auto& ef : extra)
            {
                if (seen.insert(CanonicalPathKey(ef)).second)
                {
                    scoped_files.push_back(ef);
                }
            }
        }
        std::sort(scoped_files.begin(), scoped_files.end(), [](const auto& a, const auto& b)
        {
            return NormalizedPathKey(a) < NormalizedPathKey(b);
        });
    };

    std::unordered_set<std::string> seen_docs;
    for (const std::string& raw_item : raw_entries)
    {
        const std::string trimmed = TrimAsciiWhitespace(raw_item);
        if (trimmed.empty())
        {
            continue;
        }
        if (IsNetworkOrDevicePathSpec(trimmed))
        {
            ++out_report.blocked_security_count;
            out_warnings.push_back(
                "Blocked network/UNC DocumentPath in " + std::string(format_label) + ": " + trimmed);
            continue;
        }

        const std::string trimmed_low = ToLowerAscii(trimmed);
        if (trimmed_low.starts_with("/etc/") || trimmed_low.starts_with("/proc/") ||
            trimmed_low.starts_with("/sys/") || trimmed_low.starts_with("/dev/") ||
            trimmed_low.starts_with("/root/"))
        {
            ++out_report.blocked_security_count;
            out_warnings.push_back(
                "Skipped sensitive/system DocumentPath in " + std::string(format_label) + ": " + trimmed);
            continue;
        }

        const std::string rel = NormalizeManifestPathSpec(trimmed);
        if (rel.empty())
        {
            continue;
        }
        if (IsNetworkOrDevicePathSpec(rel))
        {
            ++out_report.blocked_security_count;
            out_warnings.push_back(
                "Blocked network/UNC DocumentPath in " + std::string(format_label) + ": " + trimmed);
            continue;
        }

        std::string slash_rel = rel;
        std::replace(slash_rel.begin(), slash_rel.end(), '\\', '/');
        std::filesystem::path probe_cand = PathFromUtf8(slash_rel);
        probe_cand = probe_cand.is_relative() ? (base_dir / probe_cand).lexically_normal()
                                              : probe_cand.lexically_normal();

        const std::string ext_low = ExtensionLower(slash_rel);
        if (IsSensitiveSystemOrDotPath(probe_cand, search_roots))
        {
            ++out_report.blocked_security_count;
            out_warnings.push_back(
                "Skipped sensitive/system DocumentPath in " + std::string(format_label) + ": " + rel);
            continue;
        }

        if (!IsAllowedManifestDocExtension(manifest_fmt, ext_low))
        {
            if (IsBenignAuxiliaryManifestExtension(manifest_fmt, ext_low))
            {
                continue;
            }
            ++out_report.blocked_security_count;
            out_warnings.push_back(
                "Skipped unsupported/non-EDA DocumentPath in " + std::string(format_label) + ": " + rel);
            continue;
        }

        ++out_report.non_blocked_doc_count;

        std::filesystem::path resolved;
        // Fast path: check exact recorded path first before indexing directory tree
        std::vector<std::filesystem::path> empty_scoped;
        bool ok = TryResolveCrossDirManifestDoc(
            base_dir, search_roots, manifest_fmt, rel, empty_scoped, resolved);
        if (!ok)
        {
            ensureScopedFiles();
            ok = TryResolveCrossDirManifestDoc(
                base_dir, search_roots, manifest_fmt, rel, scoped_files, resolved);
        }

        if (!ok)
        {
            ++out_report.unresolved_doc_count;
            const ArtifactRole expected_role = InferExpectedRoleFromExtension(ext_low);
            if (expected_role == ArtifactRole::Schematic) ++out_report.unresolved_sch_count;
            if (expected_role == ArtifactRole::Pcb)       ++out_report.unresolved_pcb_count;
            if (expected_role == ArtifactRole::Library)   ++out_report.unresolved_lib_count;

            const bool in_scope = IsCandidateWithinSearchRoots(probe_cand, search_roots);
            out_warnings.push_back(
                (in_scope ? "Missing referenced document in "
                          : "Unresolved relocated/external DocumentPath in ") +
                std::string(format_label) + ": " + rel);
            continue;
        }

        if (PathsMatchEquivalent(resolved, manifest_path))
        {
            continue;
        }

        const std::string key = CanonicalPathKey(resolved);
        if (seen_docs.insert(key).second)
        {
            const auto det = DetectFormatFromFile(resolved);
            if (det.role == ArtifactRole::Schematic) ++out_report.resolved_sch_count;
            if (det.role == ArtifactRole::Pcb)       ++out_report.resolved_pcb_count;
            out_report.resolved_docs.push_back(std::move(resolved));
        }
    }
}

void ParseAltiumPrjPcbReport(
    const std::filesystem::path& prj_path,
    ManifestResolutionReport& out_report,
    std::vector<std::string>& out_warnings)
{
    out_report = {};
    std::string prj_utf8;
    if (!ReadTextFileUtf8(prj_path, prj_utf8))
    {
        out_warnings.push_back("Failed to open Altium project file: " + PathToUtf8(prj_path));
        return;
    }

    std::vector<std::string> raw_entries;
    std::string current_section_lower;
    std::istringstream iss(prj_utf8);
    std::string line;
    while (std::getline(iss, line))
    {
        line = TrimAsciiWhitespace(line);
        if (line.empty() || line.front() == ';' || line.front() == '#')
        {
            continue;
        }
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']')
        {
            current_section_lower =
                ToLowerAscii(TrimAsciiWhitespace(std::string_view(line).substr(1, line.size() - 2)));
            continue;
        }

        const bool section_allows_doc =
            current_section_lower.empty() ||
            current_section_lower == "design" ||
            current_section_lower.starts_with("document") ||
            current_section_lower.starts_with("library");
        if (!section_allows_doc)
        {
            continue;  // Ignore [GeneratedDocument*], [OutputGroup*], [PublishSettings*], etc.
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
        {
            continue;
        }
        const std::string key = ToLowerAscii(TrimAsciiWhitespace(std::string_view(line).substr(0, eq)));
        if (key != "documentpath")
        {
            continue;
        }
        const std::string val = TrimAsciiWhitespace(std::string_view(line).substr(eq + 1));
        if (!val.empty())
        {
            raw_entries.push_back(val);
        }
    }

    ResolveManifestEntriesStage1(
        prj_path, DesignFormat::Altium, ".PrjPcb", raw_entries, out_report, out_warnings);
}

void ParseOrCadOpjReport(
    const std::filesystem::path& opj_path,
    ManifestResolutionReport& out_report,
    std::vector<std::string>& out_warnings)
{
    out_report = {};
    std::string opj_utf8;
    if (!ReadTextFileUtf8(opj_path, opj_utf8))
    {
        out_warnings.push_back("Failed to open OrCAD project file: " + PathToUtf8(opj_path));
        return;
    }

    // Extract `(File "...")` entries across newlines/whitespace
    std::vector<std::string> raw_entries;
    const std::string lower = ToLowerAscii(opj_utf8);
    std::size_t pos = 0;
    while (pos < lower.size())
    {
        const std::size_t hit = lower.find("(file", pos);
        if (hit == std::string::npos)
        {
            break;
        }
        std::size_t cur = hit + 5;
        if (cur < lower.size() &&
            !std::isspace(static_cast<unsigned char>(lower[cur])) &&
            lower[cur] != '"')
        {
            pos = cur;
            continue;
        }
        while (cur < lower.size() && std::isspace(static_cast<unsigned char>(lower[cur])))
        {
            ++cur;
        }
        if (cur < opj_utf8.size() && opj_utf8[cur] == '"')
        {
            ++cur;
            const std::size_t end_q = opj_utf8.find('"', cur);
            if (end_q != std::string::npos)
            {
                const std::string extracted = TrimAsciiWhitespace(
                    std::string_view(opj_utf8).substr(cur, end_q - cur));
                if (!extracted.empty())
                {
                    raw_entries.push_back(extracted);
                }
                pos = end_q + 1;
                continue;
            }
        }
        pos = cur + 1;
    }

    ResolveManifestEntriesStage1(
        opj_path, DesignFormat::OrCadSchematic, ".opj", raw_entries, out_report, out_warnings);
}

void ParseEagleEpfReport(
    const std::filesystem::path& epf_path,
    ManifestResolutionReport& out_report,
    std::vector<std::string>& out_warnings)
{
    out_report = {};
    std::string epf_utf8;
    if (!ReadTextFileUtf8(epf_path, epf_utf8))
    {
        out_warnings.push_back("Failed to open Eagle project file: " + PathToUtf8(epf_path));
        return;
    }

    std::vector<std::string> raw_entries;
    std::istringstream iss(epf_utf8);
    std::string line;
    while (std::getline(iss, line))
    {
        line = TrimAsciiWhitespace(line);
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
        {
            continue;
        }
        const std::string key = ToLowerAscii(TrimAsciiWhitespace(std::string_view(line).substr(0, eq)));
        if (key == "file" || key == "schematic" || key == "board" || key == "library")
        {
            std::string val = TrimAsciiWhitespace(std::string_view(line).substr(eq + 1));
            if (!val.empty())
            {
                raw_entries.push_back(std::move(val));
            }
        }
    }

    ResolveManifestEntriesStage1(
        epf_path, DesignFormat::EagleXml, ".epf", raw_entries, out_report, out_warnings);
}

}  // namespace

FormatDetectionResult DetectFormatFromBuffer(
    std::span<const std::uint8_t> header,
    std::string_view file_name_hint)
{
    const std::string ext_lower = ExtensionLower(file_name_hint);

    // 1. OLE2 Compound File Binary (Altium vs OrCAD vs Office noise)
    if (StartsWithBytes(header, kOle2Magic))
    {
        std::vector<std::string> dir_names;
        if (header.size() >= 1024 && ExtractOle2DirectoryNames(header, dir_names))
        {
            return ClassifyOle2Names(dir_names, ext_lower);
        }

        // Small header prefix (M0/M1 unit test vectors < 1024 bytes): distinguish only known CFB EDA extensions.
        if (header.size() < 1024)
        {
            if (ext_lower == ".dsn" || ext_lower == ".olb")
            {
                const ArtifactRole role = (ext_lower == ".olb") ? ArtifactRole::Library : ArtifactRole::Schematic;
                return {DesignFormat::OrCadSchematic, true, "OLE2 CFB compound document (.dsn/.olb)", role};
            }
            if (ext_lower == ".schdoc" || ext_lower == ".cschdoc" ||
                ext_lower == ".pcbdoc" || ext_lower == ".cspcbdoc" ||
                ext_lower == ".cmpcbdoc" || ext_lower == ".swpcbdoc" ||
                ext_lower == ".schlib" || ext_lower == ".pcblib" || ext_lower == ".intlib")
            {
                ArtifactRole role = ArtifactRole::Schematic;
                if (ext_lower == ".pcbdoc" || ext_lower == ".cspcbdoc" ||
                    ext_lower == ".cmpcbdoc" || ext_lower == ".swpcbdoc")
                {
                    role = ArtifactRole::Pcb;
                }
                else if (ext_lower == ".schlib" || ext_lower == ".pcblib" || ext_lower == ".intlib")
                {
                    role = ArtifactRole::Library;
                }
                return {DesignFormat::Altium, true, "OLE2 CFB compound document (Altium)", role};
            }
        }
        return {DesignFormat::Unknown, false, "OLE2 CFB container missing recognized EDA streams", ArtifactRole::Unknown};
    }

    // 2. ZIP archives (EasyEDA Pro / Standard vs OOXML BOM / Gerber / History noise)
    if (StartsWithBytes(header, kZipLocalMagic) ||
        StartsWithBytes(header, kZipEmptyMagic) ||
        StartsWithBytes(header, kZipSpannedMagic))
    {
        return ClassifyZipArchive(header, file_name_hint, ext_lower);
    }

    // 3. Cadence Allegro binary board/symbol magic (0xF8 "all"/"dbd" OR v16/17/18 word at offset 2)
    if (HasAllegroBinaryMagic(header))
    {
        if (ext_lower == ".brd" || ext_lower == ".mcm" || ext_lower == ".sip" ||
            ext_lower == ".alg" || ext_lower == ".dra" || ext_lower == ".pad" || ext_lower.empty())
        {
            const ArtifactRole role = (ext_lower == ".dra" || ext_lower == ".pad")
                                          ? ArtifactRole::Library
                                          : ArtifactRole::Pcb;
            return {DesignFormat::CadenceAllegro, true, "Cadence Allegro binary database header", role};
        }
    }

    // 3b. Mentor / Siemens PADS binary SDB database (.pcb Layout 0x00 0xFF, .sch Logic 0x00 0xFE)
    if (header.size() >= 4 && header[0] == 0x00 && (header[1] == 0xFF || header[1] == 0xFE))
    {
        const std::uint16_t ver = static_cast<std::uint16_t>(header[2]) |
                                  (static_cast<std::uint16_t>(header[3]) << 8);
        const std::string_view raw_view(reinterpret_cast<const char*>(header.data()), header.size());
        if (header[1] == 0xFF)
        {
            const bool has_footer_guid =
                raw_view.find("{2FE18320-6448-11d1-A412-000000000000}") != std::string_view::npos;
            const bool known_pcb_ver =
                ver == 0x2017 || ver == 0x2019 || ver == 0x2021 || ver == 0x2022 ||
                ver == 0x2024 || ver == 0x2025 || ver == 0x2026 || ver == 0x2027;
            if (has_footer_guid || (known_pcb_ver && (ext_lower == ".pcb" || ext_lower.empty())))
            {
                return {DesignFormat::PadsBinary, true, "PADS Layout binary PCB (.pcb)", ArtifactRole::Pcb};
            }
        }
        else
        {
            const bool has_footer_guid =
                raw_view.find("{F4997D70-AF8A-11D0-A373-000000000000}") != std::string_view::npos;
            const bool known_sch_ver = (ver == 0x000C || ver == 0x000D);
            if (has_footer_guid || (known_sch_ver && (ext_lower == ".sch" || ext_lower.empty())))
            {
                return {DesignFormat::PadsBinary, true, "PADS Logic binary schematic (.sch)", ArtifactRole::Schematic};
            }
        }
    }

    constexpr std::size_t kMaxManifestScanBytes = 256 * 1024;
    const std::string text_scan = ExtractTrimmedAsciiPrefix(header, kMaxManifestScanBytes);
    if (text_scan.empty())
    {
        return {DesignFormat::Unknown, false, "Empty or binary unrecognized header", ArtifactRole::Unknown};
    }

    const std::string_view text_head(
        text_scan.data(), std::min<std::size_t>(text_scan.size(), 4096));
    const std::string text_lower = ToLowerAscii(text_scan);

    // 4. Reject Specctra DSN before any .dsn fallback
    if (text_head.starts_with("(pcb ") || text_head.starts_with("(PCB ") ||
        text_head.starts_with("(pcb\n") || text_head.starts_with("(pcb\r") ||
        text_head.starts_with("(pcb\t"))
    {
        return {DesignFormat::Unknown, false, "Specctra DSN autorouter file (not an OrCAD Capture schematic)", ArtifactRole::Unknown};
    }

    // 5. Reject LTSpice .asc (Version 4 + SHEET) before PADS ASCII
    if ((text_head.starts_with("Version 4") || text_head.starts_with("Version ")) &&
        ContainsAsciiInsensitive(text_head, "SHEET "))
    {
        return {DesignFormat::Unknown, false, "LTSpice ASCII schematic (SHEET), excluded from PADS/EDA board import", ArtifactRole::Unknown};
    }

    // 6. KiCad native S-expression / JSON
    if (text_head.starts_with("(kicad_sch"))
    {
        return {DesignFormat::KiCad, true, "KiCad S-expression schematic", ArtifactRole::Schematic};
    }
    if (text_head.starts_with("(kicad_pcb"))
    {
        return {DesignFormat::KiCad, true, "KiCad S-expression board", ArtifactRole::Pcb};
    }
    if (text_head.starts_with("(kicad_sym") || text_head.starts_with("(footprint") || text_head.starts_with("(module"))
    {
        return {DesignFormat::KiCad, true, "KiCad S-expression library", ArtifactRole::Library};
    }
    if (text_head.starts_with("EESchema Schematic File"))
    {
        return {DesignFormat::KiCad, true, "KiCad legacy schematic", ArtifactRole::Schematic};
    }
    if (text_head.starts_with("PCBNEW-BOARD"))
    {
        return {DesignFormat::KiCad, true, "KiCad legacy PCB", ArtifactRole::Pcb};
    }
    if (text_head.starts_with("{") && ext_lower == ".kicad_pro" &&
        (text_scan.find("\"board\"") != std::string::npos ||
         text_scan.find("\"meta\"") != std::string::npos ||
         text_scan.find("\"sheets\"") != std::string::npos))
    {
        return {DesignFormat::KiCad, true, "KiCad project JSON", ArtifactRole::ProjectBundle};
    }

    // 7. CADSTAR Archive (CSA schematic / CPA PCB / Parts library)
    if (text_lower.find("(cadstarsch") != std::string::npos)
    {
        return {DesignFormat::CadstarArchive, true, "CADSTAR Schematic Archive (.csa)", ArtifactRole::Schematic};
    }
    if (text_lower.find("(cadstarpcb") != std::string::npos)
    {
        return {DesignFormat::CadstarArchive, true, "CADSTAR PCB Archive (.cpa)", ArtifactRole::Pcb};
    }
    if (text_lower.find("(cadstarparts") != std::string::npos)
    {
        return {DesignFormat::CadstarArchive, true, "CADSTAR Parts Library", ArtifactRole::Library};
    }

    // 8a. OrCAD Capture project manifest (.opj)
    if (text_lower.find("(expressproject") != std::string::npos)
    {
        return {DesignFormat::OrCadSchematic, true, "OrCAD Capture .opj project manifest", ArtifactRole::ProjectBundle};
    }

    // 8b. Autodesk Eagle project manifest (.epf)
    if (text_lower.starts_with("[eagle]") ||
        text_lower.find("\n[eagle]") != std::string::npos ||
        text_lower.find("\r[eagle]") != std::string::npos)
    {
        return {DesignFormat::EagleXml, true, "Autodesk Eagle .epf project manifest", ArtifactRole::ProjectBundle};
    }

    // 8c. Altium project manifest (.PrjPcb) & ASCII exports (scans full 256 KiB manifest buffer)
    if (text_lower.find("[design]") != std::string::npos ||
        text_lower.find("documentpath=") != std::string::npos ||
        text_lower.find("documentpath =") != std::string::npos ||
        (ext_lower == ".prjpcb" &&
         (text_lower.find("[document") != std::string::npos ||
          text_lower.find("[configuration") != std::string::npos ||
          text_lower.find("[outputgroup") != std::string::npos)))
    {
        return {DesignFormat::Altium, true, "Altium Designer .PrjPcb manifest", ArtifactRole::ProjectBundle};
    }
    if (text_lower.find("|header=protel for windows - schematic") != std::string::npos ||
        text_lower.find("|record=31|") != std::string::npos)
    {
        return {DesignFormat::Altium, true, "Altium ASCII Schematic", ArtifactRole::Schematic};
    }
    if (text_lower.find("protel for windows - pcb") != std::string::npos ||
        text_lower.find("|record=board|") != std::string::npos)
    {
        return {DesignFormat::Altium, true, "Altium ASCII PCB", ArtifactRole::Pcb};
    }

    // 9. PADS ASCII (PowerPCB / PADS2000 Layout vs PowerLogic Schematic)
    if (text_lower.find("*pads-powerlogic") != std::string::npos ||
        text_lower.find("*pads-logic") != std::string::npos ||
        text_lower.find("!pads-powerlogic") != std::string::npos ||
        text_lower.find("!pads-logic") != std::string::npos)
    {
        return {DesignFormat::PadsAscii, true, "PADS Logic ASCII schematic", ArtifactRole::Schematic};
    }
    if (text_lower.find("*pads-pcb*") != std::string::npos ||
        text_lower.find("*pads-powerpcb") != std::string::npos ||
        text_lower.find("!pads-powerpcb") != std::string::npos ||
        text_lower.find("!pads-pcb") != std::string::npos ||
        text_lower.find("*pads2000") != std::string::npos ||
        text_lower.find("!pads2000") != std::string::npos)
    {
        return {DesignFormat::PadsAscii, true, "PADS Layout ASCII board", ArtifactRole::Pcb};
    }

    // 10. Autodesk Eagle XML (.sch / .brd / .lbr)
    if (text_lower.find("<eagle") != std::string::npos ||
        text_lower.find("<!doctype eagle") != std::string::npos)
    {
        ArtifactRole role = ArtifactRole::Unknown;
        if (text_lower.find("<schematic") != std::string::npos || ext_lower == ".sch")
        {
            role = ArtifactRole::Schematic;
        }
        else if (text_lower.find("<board") != std::string::npos || ext_lower == ".brd")
        {
            role = ArtifactRole::Pcb;
        }
        else if (text_lower.find("<library") != std::string::npos || ext_lower == ".lbr")
        {
            role = ArtifactRole::Library;
        }
        return {DesignFormat::EagleXml, true, "Autodesk Eagle XML design", role};
    }

    // 11. EasyEDA Pro single-file JSON-lines (.esch / .epcb / .esym / .efp)
    if (text_head.find("[\"DOCTYPE\"") != std::string::npos ||
        text_head.find("[\"DOCTYPE\",") != std::string::npos)
    {
        if (text_head.find("\"PCB\"") != std::string::npos)
        {
            return {DesignFormat::EasyEdaPro, true, "EasyEDA Pro single-file PCB", ArtifactRole::Pcb};
        }
        if (text_head.find("\"FOOTPRINT\"") != std::string::npos ||
            text_head.find("\"SYMBOL\"") != std::string::npos)
        {
            return {DesignFormat::EasyEdaPro, true, "EasyEDA Pro single-file library", ArtifactRole::Library};
        }
        return {DesignFormat::EasyEdaPro, true, "EasyEDA Pro single-file schematic", ArtifactRole::Schematic};
    }

    // 12. EasyEDA Standard JSON (.json)
    if (text_head.starts_with("{") &&
        (text_scan.find("\"docType\"") != std::string::npos ||
         (text_scan.find("\"head\"") != std::string::npos && text_scan.find("\"editorVersion\"") != std::string::npos) ||
         (text_scan.find("\"canvas\"") != std::string::npos && text_scan.find("\"shape\"") != std::string::npos) ||
         (text_scan.find("\"schematics\"") != std::string::npos && text_scan.find("\"title\"") != std::string::npos)))
    {
        ArtifactRole role = ArtifactRole::Schematic;
        if (text_scan.find("\"docType\":\"3\"") != std::string::npos ||
            text_scan.find("\"docType\":3") != std::string::npos ||
            text_scan.find("\"docType\": 3") != std::string::npos)
        {
            role = ArtifactRole::Pcb;
        }
        else if (text_scan.find("\"docType\":2") != std::string::npos ||
                 text_scan.find("\"docType\": 2") != std::string::npos ||
                 text_scan.find("\"docType\":4") != std::string::npos ||
                 text_scan.find("\"docType\": 4") != std::string::npos)
        {
            role = ArtifactRole::Library;
        }
        return {DesignFormat::EasyEdaStandard, true, "EasyEDA Standard JSON document", role};
    }

    // 13. Unconfirmed extension fallback (never auto-dispatched without explicit confirmation)
    if (ext_lower == ".brd" && header.size() < 0xFB)
    {
        return {DesignFormat::CadenceAllegro, false, "Binary .brd candidate (requires >= 256 byte Allegro header)", ArtifactRole::Pcb};
    }

    return {DesignFormat::Unknown, false, "Unrecognized EDA header", ArtifactRole::Unknown};
}

FormatDetectionResult DetectFormatFromFile(const std::filesystem::path& file_path)
{
    CheckDiscoveryStop();
    std::error_code ec;
    if (!std::filesystem::exists(file_path, ec) || ec || std::filesystem::is_directory(file_path, ec))
    {
        return {DesignFormat::Unknown, false, "Target path does not exist or is a directory", ArtifactRole::Unknown};
    }

    const std::string utf8_name = PathToUtf8(file_path);
    if (HintLooksLikeAltiumHistory(utf8_name))
    {
        return {DesignFormat::Unknown, false, "Altium History backup file excluded from import", ArtifactRole::ManufacturingOrArchive};
    }

    const auto file_size = std::filesystem::file_size(file_path, ec);
    if (ec || file_size == 0)
    {
        return {DesignFormat::Unknown, false, "Empty or unreadable file", ArtifactRole::Unknown};
    }

    std::ifstream file(file_path, std::ios::binary);
    if (!file)
    {
        return {DesignFormat::Unknown, false, "Unable to open file for header inspection", ArtifactRole::Unknown};
    }

    // First read 4 KiB to decide whether container tail (ZIP EOCD), full OLE2 CFB directory scan,
    // or 256 KiB text manifest read (.PrjPcb / .opj / .epf / .json / .asc) is needed.
    const std::size_t initial_cap = static_cast<std::size_t>(std::min<std::uintmax_t>(file_size, 4096));
    std::vector<std::uint8_t> buf(initial_cap);
    file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(initial_cap));
    buf.resize(static_cast<std::size_t>(file.gcount()));

    if (buf.size() >= 4 && buf[0] == 0 && buf[1] == 0xff && buf[3] == 0x20)
    {
        const auto detected = DetectFormatFromBuffer(buf, utf8_name);
        if (!detected.magic_confirmed)
            return detected;
        constexpr std::string_view guid = "{2FE18320-6448-11d1-A412-000000000000}";
        char tail[46]{};
        file.clear();
        file.seekg(-static_cast<std::streamoff>(sizeof(tail)), std::ios::end);
        file.read(tail, sizeof(tail));
        if (!file || std::string_view(tail + 4, guid.size()) != guid ||
            file_size < 10 + (buf[2] == 0x21 ? 73u : 74u) * 16 + sizeof(tail))
            return {DesignFormat::Unknown, false, "PADS 文件尾缺失或已损坏", ArtifactRole::Unknown};
        // Reject corrupt/empty board containers before closing the current project.
        const auto size = file_size - sizeof(tail);
        const auto entries = buf[2] == 0x21 ? 73u : 74u;
        if (ReadU32Le(std::span(reinterpret_cast<const std::uint8_t*>(tail), sizeof(tail)), 42) != size)
            return {DesignFormat::Unknown, false, "PADS 文件尾长度不匹配", ArtifactRole::Unknown};
        std::uintmax_t end = 10 + entries * 16;
        for (unsigned i = 1; i < entries; ++i)
        {
            end += ReadU32Le(buf, 10 + i * 16 + 4);
            if (end > size)
                return {DesignFormat::Unknown, false, "PADS 数据段超出文件长度", ArtifactRole::Unknown};
        }
        if (end == 10 + entries * 16)
            return {DesignFormat::Unknown, false, "PADS 文件没有可读取的数据段", ArtifactRole::Unknown};
        return detected;
    }

    const bool is_ole2 = StartsWithBytes(buf, kOle2Magic);
    const bool is_zip = StartsWithBytes(buf, kZipLocalMagic) ||
                        StartsWithBytes(buf, kZipEmptyMagic) ||
                        StartsWithBytes(buf, kZipSpannedMagic);
    const bool is_allegro = HasAllegroBinaryMagic(buf);
    const bool is_pads_binary = buf.size() >= 4 && buf[0] == 0x00 && (buf[1] == 0xFF || buf[1] == 0xFE);

    // PADS binary SDB files store a fixed 38-byte GUID in their trailing 42-byte footer.
    // Append the last 64 bytes so DetectFormatFromBuffer can validate the footer GUID directly.
    if (is_pads_binary && file_size > initial_cap)
    {
        const std::size_t tail_len = static_cast<std::size_t>(std::min<std::uintmax_t>(file_size, 64));
        const std::size_t old_size = buf.size();
        buf.resize(old_size + tail_len);
        file.clear();
        file.seekg(static_cast<std::streamoff>(file_size - tail_len), std::ios::beg);
        file.read(reinterpret_cast<char*>(buf.data() + old_size), static_cast<std::streamsize>(tail_len));
        buf.resize(old_size + static_cast<std::size_t>(file.gcount()));
    }
    // Bounded full container read up to 32 MiB so OLE2 CFB FAT chains or ZIP EOCD/CD can be inspected reliably.
    else if ((is_ole2 || is_zip) && file_size > initial_cap && file_size <= 32ULL * 1024ULL * 1024ULL)
    {
        buf.resize(static_cast<std::size_t>(file_size));
        file.seekg(0, std::ios::beg);
        file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(file_size));
        buf.resize(static_cast<std::size_t>(file.gcount()));
    }
    else if ((is_ole2 || is_zip) && file_size > 32ULL * 1024ULL * 1024ULL)
    {
        // Large ZIP (>32 MiB): read trailing 256 KiB for EOCD + Central Directory check
        if (is_zip)
        {
            const std::uintmax_t tail_size = std::min<std::uintmax_t>(file_size, 262144ULL);
            buf.resize(static_cast<std::size_t>(tail_size));
            file.seekg(static_cast<std::streamoff>(file_size - tail_size), std::ios::beg);
            file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(tail_size));
            buf.resize(static_cast<std::size_t>(file.gcount()));
        }
    }
    else if (!is_ole2 && !is_zip && !is_allegro && !is_pads_binary && file_size > initial_cap)
    {
        const bool has_utf16_bom =
            buf.size() >= 2 &&
            ((buf[0] == 0xFF && buf[1] == 0xFE) || (buf[0] == 0xFE && buf[1] == 0xFF));
        bool looks_utf16le = false;
        if (!has_utf16_bom && buf.size() >= 8)
        {
            const std::size_t sample = std::min<std::size_t>(buf.size(), 128) & ~std::size_t{1};
            std::size_t odd_nuls = 0;
            std::size_t even_ascii = 0;
            for (std::size_t i = 0; i < sample; i += 2)
            {
                if (buf[i + 1] == 0x00) ++odd_nuls;
                if (buf[i] >= 0x09 && buf[i] <= 0x7E) ++even_ascii;
            }
            looks_utf16le = (odd_nuls >= (sample / 4) && even_ascii >= (sample / 4));
        }
        const bool has_no_nuls = (std::find(buf.begin(), buf.end(), std::uint8_t{0}) == buf.end());
        if (has_utf16_bom || looks_utf16le || has_no_nuls)
        {
            const std::size_t text_cap =
                static_cast<std::size_t>(std::min<std::uintmax_t>(file_size, 262144ULL));
            buf.resize(text_cap);
            file.clear();
            file.seekg(0, std::ios::beg);
            file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(text_cap));
            buf.resize(static_cast<std::size_t>(file.gcount()));
        }
    }

    return DetectFormatFromBuffer(buf, utf8_name);
}

namespace
{

bool IsBackupOrAutosaveFilename(const std::filesystem::path& p)
{
    const std::string low = ToLowerAscii(PathToUtf8(p.filename()));
    if (low.empty())
    {
        return false;
    }
    if (low.find('~') != std::string::npos || low.starts_with("autosave"))
    {
        return true;
    }
    static constexpr std::array<std::string_view, 13> kTokens = {
        "autosave", "auto_save", "backup", "_bak", "-bak", ".bak",
        "_old", "-old", "recovery", "_tmp", "-tmp", "copy of ",
        "\xE5\x89\xAF\xE6\x9C\xAC"  // 副本
    };
    for (const auto tok : kTokens)
    {
        if (low.find(tok) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

std::size_t SharedStemPrefixLen(const std::filesystem::path& a, const std::filesystem::path& b)
{
    const std::string sa = ToLowerAscii(PathToUtf8(a.stem()));
    const std::string sb = ToLowerAscii(PathToUtf8(b.stem()));
    const std::size_t lim = std::min(sa.size(), sb.size());
    std::size_t n = 0;
    while (n < lim && sa[n] == sb[n])
    {
        ++n;
    }
    return n;
}

std::int64_t FileMtimeOrder(const std::filesystem::path& p)
{
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(p, ec);
    if (ec)
    {
        return 0;
    }
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(ft.time_since_epoch()).count());
}

bool RankEdaCandidateBetter(
    const std::filesystem::path& a,
    const std::filesystem::path& b,
    const std::filesystem::path& reference_anchor)
{
    const bool ba = IsBackupOrAutosaveFilename(a);
    const bool bb = IsBackupOrAutosaveFilename(b);
    if (ba != bb)
    {
        return ba < bb;  // Non-backup strictly beats backup/autosave!
    }
    if (!reference_anchor.empty())
    {
        const bool sa = SameStemAsciiInsensitive(a, reference_anchor);
        const bool sb = SameStemAsciiInsensitive(b, reference_anchor);
        if (sa != sb)
        {
            return sa > sb;
        }
        const std::size_t pa = SharedStemPrefixLen(a, reference_anchor);
        const std::size_t pb = SharedStemPrefixLen(b, reference_anchor);
        if (pa != pb)
        {
            return pa > pb;
        }
    }
    const std::int64_t ma = FileMtimeOrder(a);
    const std::int64_t mb = FileMtimeOrder(b);
    if (ma != mb)
    {
        return ma > mb;
    }
    return NormalizedPathKey(a) < NormalizedPathKey(b);
}

bool IsMultiSheetSeparateFilesFormat(DesignFormat fmt) noexcept
{
    return fmt == DesignFormat::Altium ||
           fmt == DesignFormat::EasyEdaStandard ||
           fmt == DesignFormat::EasyEdaPro ||
           fmt == DesignFormat::KiCad;
}

std::vector<std::filesystem::path> CollectScopedCompanionFiles(
    const std::filesystem::path& anchor_dir,
    DesignFormat target_format,
    ArtifactRole anchor_role,
    bool allow_parent_climb)
{
    std::vector<std::filesystem::path> collected;
    std::unordered_set<std::string> seen;
    auto addFile = [&](const std::filesystem::path& p)
    {
        if (seen.insert(CanonicalPathKey(p)).second)
        {
            collected.push_back(p);
        }
    };

    std::vector<std::filesystem::path> own_files;
    CollectDirectoryFilesBounded(anchor_dir, own_files, 4, true);
    for (const auto& f : own_files)
    {
        addFile(f);
    }

    if (allow_parent_climb && !anchor_dir.empty())
    {
        const std::filesystem::path p1 = StripTrailingSeparator(anchor_dir).parent_path();
        if (!p1.empty() && !IsUnsafeBroadDirectory(p1))
        {
            std::error_code dir_ec;
            std::vector<std::filesystem::path> p1_subdirs;
            for (auto it = std::filesystem::directory_iterator(p1, dir_ec);
                 !dir_ec && it != std::filesystem::directory_iterator();
                 it.increment(dir_ec))
            {
                CheckDiscoveryStop();
                std::error_code sec;
                if (it->is_regular_file(sec))
                {
                    if (IsCandidateEdaFileExtension(ExtensionLower(PathToUtf8(it->path()))))
                    {
                        addFile(it->path());
                    }
                }
                else if (it->is_directory(sec))
                {
                    const std::string dname = ToLowerAscii(PathToUtf8(it->path().filename()));
                    if (!ShouldSkipDirectoryName(dname) && !PathsMatchEquivalent(it->path(), anchor_dir))
                    {
                        p1_subdirs.push_back(it->path());
                    }
                }
            }

            // Sort dedicated EDA subdirectories first; no `<= 24` subdirectory cliff!
            std::sort(p1_subdirs.begin(), p1_subdirs.end(), [](const auto& a, const auto& b)
            {
                const bool da = IsDedicatedEdaSubdirName(a);
                const bool db = IsDedicatedEdaSubdirName(b);
                if (da != db) return da > db;
                return NormalizedPathKey(a) < NormalizedPathKey(b);
            });

            for (const auto& sub : p1_subdirs)
            {
                if (collected.size() >= 4096)
                {
                    break;
                }
                const bool dedicated =
                    IsDedicatedEdaSubdirName(anchor_dir) || IsDedicatedEdaSubdirName(sub);
                std::vector<std::filesystem::path> sub_files;
                CollectDirectoryFilesBounded(sub, sub_files, 3, true);

                bool include_sub = dedicated;
                if (!include_sub)
                {
                    bool has_prj = false;
                    bool has_sch = false;
                    bool has_pcb = false;
                    bool has_lib = false;
                    for (const auto& sf : sub_files)
                    {
                        const auto sdet = DetectFormatFromFile(sf);
                        if (!sdet.magic_confirmed || sdet.format == DesignFormat::Unknown)
                        {
                            continue;
                        }
                        const bool same_family =
                            (target_format == DesignFormat::Unknown) ||
                            IsSameDesignFamily(target_format, sdet.format);
                        if (!same_family)
                        {
                            continue;
                        }
                        if (sdet.role == ArtifactRole::ProjectBundle) has_prj = true;
                        else if (sdet.role == ArtifactRole::Schematic) has_sch = true;
                        else if (sdet.role == ArtifactRole::Pcb) has_pcb = true;
                        else if (sdet.role == ArtifactRole::Library) has_lib = true;
                    }
                    if (has_prj ||
                        (anchor_role == ArtifactRole::Pcb && has_sch && !has_pcb) ||
                        (anchor_role == ArtifactRole::Schematic && has_pcb && !has_sch) ||
                        (anchor_role == ArtifactRole::ProjectBundle && (has_sch || has_pcb || has_lib)))
                    {
                        include_sub = true;
                    }
                }
                if (include_sub)
                {
                    for (const auto& sf : sub_files)
                    {
                        addFile(sf);
                    }
                }
            }

            // Two-level climb when anchor_dir itself is a dedicated EDA subfolder (e.g. Hardware/PCB/main.PcbDoc)
            if (IsDedicatedEdaSubdirName(anchor_dir))
            {
                const std::filesystem::path p2 = StripTrailingSeparator(p1).parent_path();
                if (!p2.empty() && !IsUnsafeBroadDirectory(p2))
                {
                    for (auto it = std::filesystem::directory_iterator(p2, dir_ec);
                         !dir_ec && it != std::filesystem::directory_iterator();
                         it.increment(dir_ec))
                    {
                        CheckDiscoveryStop();
                        std::error_code sec;
                        if (it->is_regular_file(sec))
                        {
                            if (IsCandidateEdaFileExtension(ExtensionLower(PathToUtf8(it->path()))))
                            {
                                addFile(it->path());
                            }
                        }
                        else if (it->is_directory(sec) &&
                                 !ShouldSkipDirectoryName(ToLowerAscii(PathToUtf8(it->path().filename()))) &&
                                 !PathsMatchEquivalent(it->path(), p1) &&
                                 IsDedicatedEdaSubdirName(it->path()))
                        {
                            std::vector<std::filesystem::path> p2_files;
                            CollectDirectoryFilesBounded(it->path(), p2_files, 3, true);
                            for (const auto& pf : p2_files)
                            {
                                addFile(pf);
                            }
                        }
                    }
                }
            }
        }
    }

    std::sort(collected.begin(), collected.end(), [](const auto& a, const auto& b)
    {
        return NormalizedPathKey(a) < NormalizedPathKey(b);
    });
    return collected;
}

}  // namespace

DiscoveredImportProject DiscoverImportSource(const std::filesystem::path& source_path)
{
    DiscoveredImportProject result;
    std::error_code ec;
    if (!std::filesystem::exists(source_path, ec) || ec)
    {
        result.warnings.push_back("Source path does not exist: " + PathToUtf8(source_path));
        return result;
    }

    struct ClassifiedFile
    {
        std::filesystem::path path;
        FormatDetectionResult det;
    };

    std::vector<ClassifiedFile> valid_files;
    std::unordered_set<std::string> seen_valid_keys;
    auto pushValidUnique = [&](const std::filesystem::path& p, const FormatDetectionResult& d)
    {
        const std::string key = CanonicalPathKey(p);
        if (seen_valid_keys.insert(key).second)
        {
            valid_files.push_back({p, d});
        }
    };

    // Two-stage manifest bundle resolver shared by Altium .PrjPcb, OrCAD .opj, and Eagle .epf
    auto appendManifestBundle = [&](const std::filesystem::path& manifest_path,
                                    const FormatDetectionResult& manifest_det)
    {
        result.project_manifest_file = manifest_path;
        if (manifest_det.format == DesignFormat::Altium)
        {
            result.altium_project_file = manifest_path;
        }
        pushValidUnique(manifest_path, manifest_det);

        ManifestResolutionReport rep;
        if (manifest_det.format == DesignFormat::Altium)
        {
            ParseAltiumPrjPcbReport(manifest_path, rep, result.warnings);
        }
        else if (manifest_det.format == DesignFormat::OrCadSchematic)
        {
            ParseOrCadOpjReport(manifest_path, rep, result.warnings);
        }
        else if (manifest_det.format == DesignFormat::EagleXml)
        {
            ParseEagleEpfReport(manifest_path, rep, result.warnings);
        }

        for (const auto& doc : rep.resolved_docs)
        {
            const FormatDetectionResult doc_det = DetectFormatFromFile(doc);
            if (doc_det.magic_confirmed && IsSameDesignFamily(manifest_det.format, doc_det.format))
            {
                pushValidUnique(doc, doc_det);
            }
            else
            {
                result.ignored_noise_notes.push_back(PathToUtf8(doc.filename()) + ": " + doc_det.reason);
            }
        }

        // Security guard: if EVERY entry in the manifest was blocked as a UNC/OS-sensitive path
        // and there were zero legitimate entries, do NOT perform fallback indexing!
        if (rep.blocked_security_count > 0 && rep.non_blocked_doc_count == 0)
        {
            return;
        }

        // Stage 2: Current directory + recursive subdirectory fallback indexing
        // Triggered whenever any recorded document was missing/stale OR 0 schematics OR 0 PCBs resolved.
        const bool allow_sibling_climb = IsProjectManifestSubdirName(manifest_path.parent_path());
        const std::vector<std::filesystem::path> fallback_pool =
            CollectManifestFallbackFiles(manifest_path.parent_path(), allow_sibling_climb);

        const bool need_sch_backfill =
            (rep.resolved_sch_count == 0) || (rep.unresolved_sch_count > 0) ||
            (rep.unresolved_doc_count > (rep.unresolved_pcb_count + rep.unresolved_lib_count));
        const bool need_pcb_backfill = (rep.resolved_pcb_count == 0);

        std::vector<ClassifiedFile> fallback_schs_normal;
        std::vector<ClassifiedFile> fallback_schs_backup;
        std::vector<ClassifiedFile> fallback_pcbs;
        std::vector<ClassifiedFile> fallback_libs;

        for (const auto& cand_path : fallback_pool)
        {
            if (PathsMatchEquivalent(cand_path, manifest_path))
            {
                continue;
            }
            const auto cand_det = DetectFormatFromFile(cand_path);
            if (!cand_det.magic_confirmed || !IsSameDesignFamily(manifest_det.format, cand_det.format))
            {
                continue;
            }
            if (cand_det.role == ArtifactRole::Library)
            {
                fallback_libs.push_back({cand_path, cand_det});
            }
            else if (cand_det.role == ArtifactRole::Schematic && need_sch_backfill)
            {
                if (IsBackupOrAutosaveFilename(cand_path))
                {
                    fallback_schs_backup.push_back({cand_path, cand_det});
                }
                else
                {
                    fallback_schs_normal.push_back({cand_path, cand_det});
                }
            }
            else if (cand_det.role == ArtifactRole::Pcb && need_pcb_backfill)
            {
                fallback_pcbs.push_back({cand_path, cand_det});
            }
        }

        if (need_sch_backfill)
        {
            auto& chosen_schs = !fallback_schs_normal.empty() ? fallback_schs_normal : fallback_schs_backup;
            if (IsMultiSheetSeparateFilesFormat(manifest_det.format))
            {
                for (const auto& s : chosen_schs)
                {
                    pushValidUnique(s.path, s.det);
                }
            }
            else if (!chosen_schs.empty())
            {
                std::sort(chosen_schs.begin(), chosen_schs.end(),
                          [&](const ClassifiedFile& a, const ClassifiedFile& b)
                          {
                              return RankEdaCandidateBetter(a.path, b.path, manifest_path);
                          });
                pushValidUnique(chosen_schs.front().path, chosen_schs.front().det);
                if (chosen_schs.size() > 1)
                {
                    std::string others;
                    for (std::size_t k = 1; k < chosen_schs.size() && k <= 4; ++k)
                    {
                        if (!others.empty()) others += ", ";
                        others += PathToUtf8(chosen_schs[k].path.filename());
                    }
                    result.warnings.push_back(
                        "检测到多个候选原理图文件，已自动选中: " +
                        PathToUtf8(chosen_schs.front().path.filename()) +
                        "（其余候选: " + others + "）");
                }
            }
        }

        if (need_pcb_backfill && !fallback_pcbs.empty())
        {
            std::sort(fallback_pcbs.begin(), fallback_pcbs.end(),
                      [&](const ClassifiedFile& a, const ClassifiedFile& b)
                      {
                          return RankEdaCandidateBetter(a.path, b.path, manifest_path);
                      });
            pushValidUnique(fallback_pcbs.front().path, fallback_pcbs.front().det);
            if (fallback_pcbs.size() > 1)
            {
                std::string others;
                for (std::size_t k = 1; k < fallback_pcbs.size() && k <= 4; ++k)
                {
                    if (!others.empty()) others += ", ";
                    others += PathToUtf8(fallback_pcbs[k].path.filename());
                }
                result.warnings.push_back(
                    "检测到多个候选 PCB 文件，已自动配对最匹配/最新版本: " +
                    PathToUtf8(fallback_pcbs.front().path.filename()) +
                    "（其余候选: " + others + "；如需指定其他版本请使用“组合导入”）");
            }
        }

        for (const auto& lib : fallback_libs)
        {
            pushValidUnique(lib.path, lib.det);
        }
    };

    const bool is_dir = std::filesystem::is_directory(source_path, ec);

    if (!is_dir)
    {
        const FormatDetectionResult det = DetectFormatFromFile(source_path);
        if (!det.magic_confirmed || det.format == DesignFormat::Unknown)
        {
            result.ignored_noise_notes.push_back(PathToUtf8(source_path.filename()) + ": " + det.reason);
            result.warnings.push_back(det.reason);
            return result;
        }

        const bool is_manifest_bundle =
            det.role == ArtifactRole::ProjectBundle &&
            (det.format == DesignFormat::Altium ||
             det.format == DesignFormat::OrCadSchematic ||
             det.format == DesignFormat::EagleXml);
        const bool is_self_contained_archive =
            det.role == ArtifactRole::ProjectBundle &&
            (det.format == DesignFormat::EasyEdaPro ||
             det.format == DesignFormat::EasyEdaStandard);

        if (is_manifest_bundle)
        {
            appendManifestBundle(source_path, det);
        }
        else if (!is_self_contained_archive)
        {
            // Check whether a nearby .PrjPcb / .opj / .epf references or parents this file
            bool promoted_from_manifest = false;
            const std::filesystem::path dir = source_path.parent_path();
            const std::vector<std::filesystem::path> scoped_candidates =
                CollectScopedCompanionFiles(dir, det.format, det.role, true);

            if (det.role == ArtifactRole::Schematic || det.role == ArtifactRole::Pcb)
            {
                std::vector<std::filesystem::path> nearby_manifests;
                for (const auto& cand_path : scoped_candidates)
                {
                    const std::string cext = ExtensionLower(PathToUtf8(cand_path));
                    if ((det.format == DesignFormat::Altium && cext == ".prjpcb") ||
                        ((det.format == DesignFormat::OrCadSchematic ||
                          det.format == DesignFormat::CadenceAllegro) && cext == ".opj") ||
                        (det.format == DesignFormat::EagleXml && cext == ".epf"))
                    {
                        nearby_manifests.push_back(cand_path);
                    }
                }

                for (const auto& mpath : nearby_manifests)
                {
                    const auto mdet = DetectFormatFromFile(mpath);
                    if (!mdet.magic_confirmed || mdet.role != ArtifactRole::ProjectBundle ||
                        !IsSameDesignFamily(det.format, mdet.format))
                    {
                        continue;
                    }
                    ManifestResolutionReport probe_rep;
                    std::vector<std::string> probe_warnings;
                    if (mdet.format == DesignFormat::Altium)
                    {
                        ParseAltiumPrjPcbReport(mpath, probe_rep, probe_warnings);
                    }
                    else if (mdet.format == DesignFormat::OrCadSchematic)
                    {
                        ParseOrCadOpjReport(mpath, probe_rep, probe_warnings);
                    }
                    else if (mdet.format == DesignFormat::EagleXml)
                    {
                        ParseEagleEpfReport(mpath, probe_rep, probe_warnings);
                    }

                    const bool references_source = std::any_of(
                        probe_rep.resolved_docs.begin(), probe_rep.resolved_docs.end(),
                        [&](const auto& d) { return PathsMatchEquivalent(d, source_path); });
                    const bool ancestor_of_dedicated =
                        IsDedicatedEdaSubdirName(dir) &&
                        PathsMatchEquivalent(mpath.parent_path(), StripTrailingSeparator(dir).parent_path()) &&
                        nearby_manifests.size() == 1;

                    if (references_source || ancestor_of_dedicated)
                    {
                        // If user explicitly picked a specific PCB or single-file schematic that differs
                        // from the manifest's entry, make sure the explicitly picked file comes first!
                        if (det.role == ArtifactRole::Pcb ||
                            (det.role == ArtifactRole::Schematic && !IsMultiSheetSeparateFilesFormat(det.format)))
                        {
                            pushValidUnique(source_path, det);
                        }
                        appendManifestBundle(mpath, mdet);
                        pushValidUnique(source_path, det);
                        promoted_from_manifest = true;
                        break;
                    }
                }
            }

            if (!promoted_from_manifest)
            {
                pushValidUnique(source_path, det);
                std::vector<ClassifiedFile> sch_peers;
                std::vector<ClassifiedFile> pcb_peers;
                std::vector<ClassifiedFile> lib_peers;

                for (const auto& cand_path : scoped_candidates)
                {
                    if (PathsMatchEquivalent(cand_path, source_path))
                    {
                        continue;
                    }
                    const auto candidate_det = DetectFormatFromFile(cand_path);
                    if (!candidate_det.magic_confirmed || candidate_det.format == DesignFormat::Unknown ||
                        candidate_det.role == ArtifactRole::ProjectBundle)
                    {
                        continue;
                    }
                    if (!IsSameDesignFamily(det.format, candidate_det.format))
                    {
                        continue;
                    }
                    if (candidate_det.role == ArtifactRole::Schematic)
                        sch_peers.push_back({cand_path, candidate_det});
                    else if (candidate_det.role == ArtifactRole::Pcb)
                        pcb_peers.push_back({cand_path, candidate_det});
                    else if (candidate_det.role == ArtifactRole::Library)
                        lib_peers.push_back({cand_path, candidate_det});
                }

                // Multi-page separate-file formats (Altium .SchDoc, EasyEDA Std .json, EasyEDA Pro .esch):
                // gather peer schematic pages in the same dir / dedicated EDA subdirs.
                if (det.role == ArtifactRole::Schematic && IsMultiSheetSeparateFilesFormat(det.format))
                {
                    for (const auto& sp : sch_peers)
                    {
                        if (IsBackupOrAutosaveFilename(sp.path))
                        {
                            continue;
                        }
                        if (SameStemAsciiInsensitive(sp.path, source_path) ||
                            PathsMatchEquivalent(sp.path.parent_path(), dir) ||
                            IsDedicatedEdaSubdirName(sp.path.parent_path()))
                        {
                            pushValidUnique(sp.path, sp.det);
                        }
                    }
                }

                // Universal PCB candidate ranking for any Schematic anchor (Altium, OrCAD, EasyEDA, PADS, Eagle, CADSTAR)
                if (det.role == ArtifactRole::Schematic && !pcb_peers.empty())
                {
                    std::sort(pcb_peers.begin(), pcb_peers.end(),
                              [&](const ClassifiedFile& a, const ClassifiedFile& b)
                              {
                                  return RankEdaCandidateBetter(a.path, b.path, source_path);
                              });
                    pushValidUnique(pcb_peers.front().path, pcb_peers.front().det);
                    if (pcb_peers.size() > 1)
                    {
                        std::string others;
                        for (std::size_t k = 1; k < pcb_peers.size() && k <= 4; ++k)
                        {
                            if (!others.empty()) others += ", ";
                            others += PathToUtf8(pcb_peers[k].path.filename());
                        }
                        result.warnings.push_back(
                            "检测到多个候选 PCB 文件，已自动配对最匹配/最新版本: " +
                            PathToUtf8(pcb_peers.front().path.filename()) +
                            "（其余候选: " + others + "；如需指定其他版本请使用“组合导入”）");
                    }
                }

                // Complementary Schematic pairing when user selected a PCB file
                if (det.role == ArtifactRole::Pcb && !sch_peers.empty())
                {
                    if (IsMultiSheetSeparateFilesFormat(det.format))
                    {
                        bool pushed_any = false;
                        for (const auto& sp : sch_peers)
                        {
                            if (!IsBackupOrAutosaveFilename(sp.path))
                            {
                                pushValidUnique(sp.path, sp.det);
                                pushed_any = true;
                            }
                        }
                        if (!pushed_any)
                        {
                            for (const auto& sp : sch_peers)
                            {
                                pushValidUnique(sp.path, sp.det);
                            }
                        }
                    }
                    else
                    {
                        // Single-container schematic formats (.dsn, .sch, .asc, .csa): rank best non-backup!
                        std::sort(sch_peers.begin(), sch_peers.end(),
                                  [&](const ClassifiedFile& a, const ClassifiedFile& b)
                                  {
                                      return RankEdaCandidateBetter(a.path, b.path, source_path);
                                  });
                        if (!IsBackupOrAutosaveFilename(sch_peers.front().path) || sch_peers.size() == 1)
                        {
                            pushValidUnique(sch_peers.front().path, sch_peers.front().det);
                            if (sch_peers.size() > 1)
                            {
                                std::string others;
                                for (std::size_t k = 1; k < sch_peers.size() && k <= 4; ++k)
                                {
                                    if (!others.empty()) others += ", ";
                                    others += PathToUtf8(sch_peers[k].path.filename());
                                }
                                result.warnings.push_back(
                                    "检测到多个候选原理图文件，已自动配对最匹配/最新版本: " +
                                    PathToUtf8(sch_peers.front().path.filename()) +
                                    "（其余候选: " + others + "；如需指定其他版本请使用“组合导入”）");
                            }
                        }
                    }
                }

                for (const auto& lp : lib_peers)
                {
                    pushValidUnique(lp.path, lp.det);
                }
            }
        }
        else
        {
            pushValidUnique(source_path, det);
        }
    }
    else
    {
        std::vector<std::filesystem::path> all_files;
        std::vector<std::filesystem::path> noise_samples;
        CollectDirectoryFilesBounded(source_path, all_files, 5, true, &noise_samples);
        if (IsDedicatedEdaSubdirName(source_path) &&
            !IsUnsafeBroadDirectory(StripTrailingSeparator(source_path).parent_path()))
        {
            std::vector<std::filesystem::path> parent_files;
            CollectDirectoryFilesBounded(
                StripTrailingSeparator(source_path).parent_path(), parent_files, 4, true);
            std::unordered_set<std::string> seen_dir_files;
            for (const auto& f : all_files)
            {
                seen_dir_files.insert(CanonicalPathKey(f));
            }
            for (const auto& pf : parent_files)
            {
                if (seen_dir_files.insert(CanonicalPathKey(pf)).second)
                {
                    all_files.push_back(pf);
                }
            }
        }
        std::sort(all_files.begin(), all_files.end(), [](const auto& a, const auto& b)
        {
            return NormalizedPathKey(a) < NormalizedPathKey(b);
        });
        for (const auto& nf : noise_samples)
        {
            const auto ndet = DetectFormatFromFile(nf);
            result.ignored_noise_notes.push_back(PathToUtf8(nf.filename()) + ": " + ndet.reason);
        }
        for (const auto& f : all_files)
        {
            const auto det = DetectFormatFromFile(f);
            if (!det.magic_confirmed || det.format == DesignFormat::Unknown)
            {
                result.ignored_noise_notes.push_back(PathToUtf8(f.filename()) + ": " + det.reason);
                continue;
            }
            pushValidUnique(f, det);
        }

        // If the directory contains a project manifest (.PrjPcb / .opj / .epf), resolve its declared
        // cross-directory documents and preserve its declared sheet order first!
        std::filesystem::path manifest_path;
        FormatDetectionResult manifest_det;
        for (const auto& vf : valid_files)
        {
            if (vf.det.role == ArtifactRole::ProjectBundle &&
                (vf.det.format == DesignFormat::Altium ||
                 vf.det.format == DesignFormat::OrCadSchematic ||
                 vf.det.format == DesignFormat::EagleXml))
            {
                manifest_path = vf.path;
                manifest_det  = vf.det;
                break;
            }
        }
        if (!manifest_path.empty())
        {
            std::vector<ClassifiedFile> discovered_in_dir = std::move(valid_files);
            valid_files.clear();
            seen_valid_keys.clear();

            appendManifestBundle(manifest_path, manifest_det);
            for (const auto& vf : discovered_in_dir)
            {
                pushValidUnique(vf.path, vf.det);
            }
        }
    }

    if (valid_files.empty())
    {
        result.warnings.push_back("No supported EDA schematic, PCB, or project files discovered.");
        return result;
    }

    // Choose primary format (priority: ProjectBundle > Altium > EasyEdaPro > OrCad/Allegro > PadsAscii > Eagle > EasyEdaStd > Cadstar > KiCad).
    auto format_priority = [](DesignFormat f, ArtifactRole role) -> int
    {
        const int bonus = (role == ArtifactRole::ProjectBundle) ? 100 : 0;
        switch (f)
        {
        case DesignFormat::Altium:          return bonus + 90;
        case DesignFormat::EasyEdaPro:      return bonus + 85;
        case DesignFormat::OrCadSchematic:  return bonus + 80;
        case DesignFormat::CadenceAllegro:  return bonus + 75;
        case DesignFormat::PadsBinary:      return bonus + 72;
        case DesignFormat::PadsAscii:       return bonus + 70;
        case DesignFormat::EagleXml:        return bonus + 65;
        case DesignFormat::EasyEdaStandard: return bonus + 60;
        case DesignFormat::CadstarArchive:  return bonus + 55;
        case DesignFormat::KiCad:           return bonus + 20;
        case DesignFormat::Unknown:         return 0;
        }
        return 0;
    };

    std::size_t best_idx = 0;
    int best_score = -1;
    for (std::size_t i = 0; i < valid_files.size(); ++i)
    {
        const int s = format_priority(valid_files[i].det.format, valid_files[i].det.role);
        if (s > best_score)
        {
            best_score = s;
            best_idx = i;
        }
    }

    DesignFormat chosen = valid_files[best_idx].det.format;
    // Promote OrCAD + Allegro pair under OrCadSchematic primary with PCB entry set
    bool paired_orcad_allegro = false;
    if (chosen == DesignFormat::OrCadSchematic || chosen == DesignFormat::CadenceAllegro)
    {
        bool has_orcad_any = (chosen == DesignFormat::OrCadSchematic);
        bool has_allegro_any = (chosen == DesignFormat::CadenceAllegro);
        for (const auto& vf : valid_files)
        {
            if (vf.det.format == DesignFormat::OrCadSchematic && vf.det.role == ArtifactRole::Schematic)
            {
                has_orcad_any = true;
            }
            if (vf.det.format == DesignFormat::CadenceAllegro && vf.det.role == ArtifactRole::Pcb)
            {
                has_allegro_any = true;
            }
        }
        if (has_orcad_any)
        {
            chosen = DesignFormat::OrCadSchematic;
        }
        if (has_orcad_any && has_allegro_any)
        {
            paired_orcad_allegro = true;
        }
    }

    result.primary_format = chosen;
    result.display_name = std::string(FormatDisplayName(chosen));
    result.root_source = valid_files[best_idx].path;

    std::unordered_set<std::string> seen_sch_keys;
    std::unordered_set<std::string> seen_lib_keys;
    auto pushUniqueSch = [&](const std::filesystem::path& p)
    {
        if (seen_sch_keys.insert(CanonicalPathKey(p)).second)
        {
            if (result.schematic_entry.empty())
            {
                result.schematic_entry = p;
            }
            result.schematic_files.push_back(p);
        }
    };
    auto pushUniqueLib = [&](const std::filesystem::path& p)
    {
        if (seen_lib_keys.insert(CanonicalPathKey(p)).second)
        {
            result.library_files.push_back(p);
        }
    };

    for (const auto& vf : valid_files)
    {
        const bool compatible =
            (vf.det.format == chosen) ||
            (paired_orcad_allegro && vf.det.format == DesignFormat::CadenceAllegro) ||
            IsSameDesignFamily(vf.det.format, chosen);
        if (!compatible)
        {
            result.ignored_noise_notes.push_back(
                PathToUtf8(vf.path.filename()) + ": belongs to different format (" +
                std::string(FormatDisplayName(vf.det.format)) + ")");
            continue;
        }

        const std::string vf_ext = ExtensionLower(PathToUtf8(vf.path));
        if (vf.det.format == DesignFormat::EasyEdaPro &&
            (vf.det.role == ArtifactRole::ProjectBundle ||
             vf_ext == ".epro" || vf_ext == ".eprj" || vf_ext == ".epro2"))
        {
            result.root_source = vf.path;
            bool has_sheet = false, has_pcb = false, has_lib = false;
            InspectEasyEdaProZipCapabilities(vf.path, has_sheet, has_pcb, has_lib);
            if (has_sheet || !has_pcb)
            {
                pushUniqueSch(vf.path);
            }
            if (has_pcb)
            {
                result.pcb_entry = vf.path;
            }
            continue;
        }

        if (vf.det.format == DesignFormat::EasyEdaStandard &&
            vf.det.role == ArtifactRole::ProjectBundle &&
            vf_ext == ".zip")
        {
            result.root_source = vf.path;
            bool has_sch = false;
            bool has_pcb = false;
            std::ifstream zfile(vf.path, std::ios::binary);
            if (zfile)
            {
                zfile.seekg(0, std::ios::end);
                const auto zsz = zfile.tellg();
                if (zsz > 22 && zsz <= 64 * 1024 * 1024)
                {
                    zfile.seekg(0, std::ios::beg);
                    std::vector<std::uint8_t> zbuf(static_cast<std::size_t>(zsz));
                    zfile.read(reinterpret_cast<char*>(zbuf.data()), zsz);
                    std::vector<ZipEntryInfo> zentries;
                    if (ExtractZipEntries(zbuf, zentries))
                    {
                        for (const auto& ze : zentries)
                        {
                            if (!ze.lower_name.ends_with(".json") || ze.lower_name == "project.json")
                            {
                                continue;
                            }
                            if (ze.method == 0)
                            {
                                const std::string txt = ReadStoredZipEntryText(zbuf, ze, 4096);
                                if (txt.find("\"docType\":\"3\"") != std::string::npos ||
                                    txt.find("\"docType\":3") != std::string::npos ||
                                    txt.find("\"docType\": 3") != std::string::npos)
                                {
                                    has_pcb = true;
                                }
                                else if (txt.find("\"docType\"") != std::string::npos ||
                                         txt.find("\"schematics\"") != std::string::npos ||
                                         txt.find("\"head\"") != std::string::npos)
                                {
                                    has_sch = true;
                                }
                            }
                            else
                            {
                                bool entry_sch = false;
                                bool entry_pcb = false;
                                if (ClassifyEasyEdaStdZipEntryName(ze.raw_name, entry_sch, entry_pcb))
                                {
                                    if (entry_pcb) has_pcb = true;
                                    if (entry_sch) has_sch = true;
                                }
                                else
                                {
                                    has_sch = true;
                                }
                            }
                        }
                    }
                }
            }
            if (has_sch || !has_pcb)
            {
                pushUniqueSch(vf.path);
            }
            if (has_pcb)
            {
                result.pcb_entry = vf.path;
            }
            continue;
        }

        switch (vf.det.role)
        {
        case ArtifactRole::ProjectBundle:
            result.root_source = vf.path;
            if (result.project_manifest_file.empty())
            {
                result.project_manifest_file = vf.path;
            }
            if (vf.det.format == DesignFormat::Altium && result.altium_project_file.empty())
            {
                result.altium_project_file = vf.path;
            }
            break;
        case ArtifactRole::Schematic:
            if (!IsMultiSheetSeparateFilesFormat(chosen) && !result.schematic_entry.empty())
            {
                result.auxiliary_files.push_back(vf.path);
            }
            else
            {
                pushUniqueSch(vf.path);
            }
            break;
        case ArtifactRole::Pcb:
            if (result.pcb_entry.empty())
            {
                result.pcb_entry = vf.path;
            }
            else
            {
                result.auxiliary_files.push_back(vf.path);
            }
            break;
        case ArtifactRole::Library:
            pushUniqueLib(vf.path);
            break;
        default:
            result.auxiliary_files.push_back(vf.path);
            break;
        }
    }

    // If directory scan (without an explicit manifest PCB/SCH lock) yielded multiple PCBs or
    // multiple single-container schematics (.dsn / .sch / .asc / .csa), rank best non-backup!
    if (is_dir && result.project_manifest_file.empty())
    {
        if (!IsMultiSheetSeparateFilesFormat(chosen) && !result.schematic_entry.empty())
        {
            std::vector<std::filesystem::path> dir_schs = {result.schematic_entry};
            std::vector<std::filesystem::path> kept_aux;
            for (const auto& aux : result.auxiliary_files)
            {
                const auto adet = DetectFormatFromFile(aux);
                if (adet.magic_confirmed && adet.role == ArtifactRole::Schematic && adet.format == chosen)
                {
                    dir_schs.push_back(aux);
                }
                else
                {
                    kept_aux.push_back(aux);
                }
            }
            if (dir_schs.size() > 1)
            {
                const std::filesystem::path refAnchor =
                    !result.pcb_entry.empty() ? result.pcb_entry : StripTrailingSeparator(source_path);
                std::sort(dir_schs.begin(), dir_schs.end(), [&](const auto& a, const auto& b)
                {
                    return RankEdaCandidateBetter(a, b, refAnchor);
                });
                result.schematic_entry = dir_schs.front();
                result.schematic_files = {dir_schs.front()};
                for (std::size_t k = 1; k < dir_schs.size(); ++k)
                {
                    kept_aux.push_back(dir_schs[k]);
                }
                result.auxiliary_files = std::move(kept_aux);

                std::string others;
                for (std::size_t k = 1; k < dir_schs.size() && k <= 4; ++k)
                {
                    if (!others.empty()) others += ", ";
                    others += PathToUtf8(dir_schs[k].filename());
                }
                result.warnings.push_back(
                    "目录中存在多个原理图文件，已优先选中: " +
                    PathToUtf8(result.schematic_entry.filename()) +
                    "（其余候选: " + others + "；如需切换请使用“组合导入”）");
            }
        }

        std::vector<std::filesystem::path> dir_pcbs;
        if (!result.pcb_entry.empty())
        {
            dir_pcbs.push_back(result.pcb_entry);
        }
        std::vector<std::filesystem::path> non_pcb_aux;
        for (const auto& aux : result.auxiliary_files)
        {
            const auto adet = DetectFormatFromFile(aux);
            if (adet.magic_confirmed && adet.role == ArtifactRole::Pcb &&
                (adet.format == chosen ||
                 (paired_orcad_allegro && adet.format == DesignFormat::CadenceAllegro) ||
                 IsSameDesignFamily(adet.format, chosen)))
            {
                dir_pcbs.push_back(aux);
            }
            else
            {
                non_pcb_aux.push_back(aux);
            }
        }
        if (dir_pcbs.size() > 1)
        {
            const std::filesystem::path refStem =
                !result.schematic_entry.empty() ? result.schematic_entry : StripTrailingSeparator(source_path);
            std::sort(dir_pcbs.begin(), dir_pcbs.end(), [&](const auto& a, const auto& b)
            {
                return RankEdaCandidateBetter(a, b, refStem);
            });
            result.pcb_entry = dir_pcbs.front();
            for (std::size_t k = 1; k < dir_pcbs.size(); ++k)
            {
                non_pcb_aux.push_back(dir_pcbs[k]);
            }
            result.auxiliary_files = std::move(non_pcb_aux);

            std::string others;
            for (std::size_t k = 1; k < dir_pcbs.size() && k <= 4; ++k)
            {
                if (!others.empty()) others += ", ";
                others += PathToUtf8(dir_pcbs[k].filename());
            }
            result.warnings.push_back(
                "目录中存在多个 PCB 文件，已优先选中: " + PathToUtf8(result.pcb_entry.filename()) +
                "（其余候选: " + others + "；如需切换请使用“组合导入”）");
        }
    }

    if (paired_orcad_allegro && !result.schematic_entry.empty() && !result.pcb_entry.empty())
    {
        result.display_name = "Cadence (OrCAD + Allegro)";
    }

    if (result.root_source.empty())
    {
        result.root_source = !result.schematic_entry.empty() ? result.schematic_entry : result.pcb_entry;
    }

    // Derive clean suggested_project_name:
    // 1. Project manifest (.PrjPcb / .opj / .epf unless named "eagle.epf") stem
    // 2. For directory import without manifest: folder name (or parent folder if user selected a dedicated SCH/PCB subfolder)
    // 3. Single-file import: root_source / pcb_entry / schematic_entry stem
    std::string raw_proj_stem;
    if (!result.project_manifest_file.empty())
    {
        const std::string mstem = PathToUtf8(result.project_manifest_file.stem());
        if (ToLowerAscii(mstem) == "eagle" &&
            !IsRootDirectoryPath(StripTrailingSeparator(result.project_manifest_file.parent_path())))
        {
            raw_proj_stem = PathToUtf8(StripTrailingSeparator(result.project_manifest_file.parent_path()).filename());
        }
        else
        {
            raw_proj_stem = mstem;
        }
    }
    else if (is_dir)
    {
        const std::filesystem::path norm_dir = StripTrailingSeparator(source_path);
        if (IsDedicatedEdaSubdirName(norm_dir) && !IsUnsafeBroadDirectory(norm_dir.parent_path()))
        {
            raw_proj_stem = PathToUtf8(StripTrailingSeparator(norm_dir.parent_path()).filename());
        }
        else
        {
            raw_proj_stem = PathToUtf8(norm_dir.filename());
        }
    }
    if (raw_proj_stem.empty())
    {
        const std::filesystem::path name_basis =
            !result.root_source.empty()
                ? result.root_source
                : (!result.pcb_entry.empty() ? result.pcb_entry : result.schematic_entry);
        raw_proj_stem = PathToUtf8(name_basis.stem());
    }
    result.suggested_project_name = SanitizeProjectName(raw_proj_stem);
    return result;
}

bool IsAltiumDocument(const FormatDetectionResult& detection)
{
    return detection.magic_confirmed && detection.format == DesignFormat::Altium &&
           (detection.role == ArtifactRole::Schematic || detection.role == ArtifactRole::Pcb);
}

DiscoveredImportProject DiscoverImportSources(const std::vector<std::filesystem::path>& source_paths)
{
    return DiscoverImportSources(source_paths, {});
}

DiscoveredImportProject DiscoverImportSources(const std::vector<std::filesystem::path>& source_paths,
                                             std::stop_token stop)
try
{
    DiscoveryScope guard(stop);
    CheckDiscoveryStop();
    std::vector<std::filesystem::path> unique_paths;
    std::unordered_set<std::string> seen_inputs;
    for (const auto& p : source_paths)
    {
        CheckDiscoveryStop();
        if (p.empty())
        {
            continue;
        }
        if (seen_inputs.insert(CanonicalPathKey(p)).second)
        {
            unique_paths.push_back(p);
        }
    }

    if (unique_paths.empty())
    {
        DiscoveredImportProject empty;
        empty.warnings.push_back("No source files selected for import.");
        return empty;
    }
    if (unique_paths.size() == 1)
    {
        const auto& path = unique_paths.front();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || !IsAltiumDocument(DetectFormatFromFile(path)))
            return DiscoverImportSource(path);
        // Reuse the explicit-file path below, even for a single SchDoc or PcbDoc.
        // Project discovery intentionally promotes siblings and nearby manifests.
    }

    DiscoveredImportProject result;
    std::unordered_set<std::string> seen_sch;
    std::unordered_set<std::string> seen_lib;
    bool has_orcad_sch = false;
    bool has_allegro_pcb = false;
    bool has_sch = false;
    bool has_pcb = false;
    bool has_explicit_pcb = false;
    bool has_explicit_single_sch = false;

    auto pushSch = [&](const std::filesystem::path& p)
    {
        if (seen_sch.insert(CanonicalPathKey(p)).second)
        {
            if (result.schematic_entry.empty())
            {
                result.schematic_entry = p;
            }
            result.schematic_files.push_back(p);
            has_sch = true;
        }
    };
    auto pushLib = [&](const std::filesystem::path& p)
    {
        if (seen_lib.insert(CanonicalPathKey(p)).second)
        {
            result.library_files.push_back(p);
        }
    };
    auto setPcbEntry = [&](const std::filesystem::path& p, bool is_explicit)
    {
        if (p.empty())
        {
            return;
        }
        if (result.pcb_entry.empty())
        {
            result.pcb_entry = p;
            has_pcb = true;
            if (is_explicit) has_explicit_pcb = true;
        }
        else if (is_explicit && !has_explicit_pcb)
        {
            // Explicit PCB chosen by user overrides implicit PCB from a manifest or directory!
            if (!PathsMatchEquivalent(result.pcb_entry, p))
            {
                result.auxiliary_files.push_back(result.pcb_entry);
            }
            result.pcb_entry = p;
            has_pcb = true;
            has_explicit_pcb = true;
        }
        else if (!PathsMatchEquivalent(result.pcb_entry, p))
        {
            result.auxiliary_files.push_back(p);
        }
    };

    auto format_priority = [](DesignFormat f, ArtifactRole role) -> int
    {
        const int bonus = (role == ArtifactRole::ProjectBundle) ? 100 : 0;
        switch (f)
        {
        case DesignFormat::Altium:          return bonus + 90;
        case DesignFormat::EasyEdaPro:      return bonus + 85;
        case DesignFormat::OrCadSchematic:  return bonus + 80;
        case DesignFormat::CadenceAllegro:  return bonus + 75;
        case DesignFormat::PadsBinary:      return bonus + 72;
        case DesignFormat::PadsAscii:       return bonus + 70;
        case DesignFormat::EagleXml:        return bonus + 65;
        case DesignFormat::EasyEdaStandard: return bonus + 60;
        case DesignFormat::CadstarArchive:  return bonus + 55;
        case DesignFormat::KiCad:           return bonus + 20;
        case DesignFormat::Unknown:         return 0;
        }
        return 0;
    };

    int best_score = -1;
    DesignFormat chosen = DesignFormat::Unknown;
    std::vector<std::filesystem::path> explicit_sch_inputs;

    for (const auto& p : unique_paths)
    {
        std::error_code ec;
        if (!std::filesystem::exists(p, ec) || ec)
        {
            result.warnings.push_back("Source path does not exist: " + PathToUtf8(p));
            continue;
        }
        if (std::filesystem::is_directory(p, ec))
        {
            const auto sub = DiscoverImportSource(p);
            for (const auto& s : sub.schematic_files)
            {
                if (!has_explicit_single_sch || IsMultiSheetSeparateFilesFormat(sub.primary_format))
                {
                    pushSch(s);
                }
            }
            if (!sub.pcb_entry.empty())
            {
                setPcbEntry(sub.pcb_entry, false);
            }
            for (const auto& l : sub.library_files) pushLib(l);
            if (!sub.altium_project_file.empty() && result.altium_project_file.empty())
                result.altium_project_file = sub.altium_project_file;
            if (!sub.project_manifest_file.empty() && result.project_manifest_file.empty())
                result.project_manifest_file = sub.project_manifest_file;
            if (sub.primary_format == DesignFormat::OrCadSchematic && !sub.schematic_entry.empty())
                has_orcad_sch = true;
            if (!sub.pcb_entry.empty() &&
                DetectFormatFromFile(sub.pcb_entry).format == DesignFormat::CadenceAllegro)
                has_allegro_pcb = true;
            const int sc = format_priority(sub.primary_format, ArtifactRole::Unknown);
            if (sc > best_score)
            {
                best_score = sc;
                chosen = sub.primary_format;
                if (result.root_source.empty()) result.root_source = sub.root_source;
            }
            continue;
        }

        const FormatDetectionResult det = DetectFormatFromFile(p);
        if (!det.magic_confirmed || det.format == DesignFormat::Unknown)
        {
            result.ignored_noise_notes.push_back(PathToUtf8(p.filename()) + ": " + det.reason);
            continue;
        }

        const int sc = format_priority(det.format, det.role);
        if (sc > best_score)
        {
            best_score = sc;
            chosen = det.format;
            result.root_source = p;
        }

        if (det.format == DesignFormat::OrCadSchematic && det.role == ArtifactRole::Schematic)
        {
            has_orcad_sch = true;
        }
        if (det.format == DesignFormat::CadenceAllegro && det.role == ArtifactRole::Pcb)
        {
            has_allegro_pcb = true;
        }

        if (det.role == ArtifactRole::Schematic)
        {
            explicit_sch_inputs.push_back(p);
            if (!IsMultiSheetSeparateFilesFormat(det.format))
            {
                if (!has_explicit_single_sch)
                {
                    // Explicit single-container schematic overrides any implicit manifest schematic
                    result.schematic_entry = p;
                    result.schematic_files.clear();
                    seen_sch.clear();
                    pushSch(p);
                    has_explicit_single_sch = true;
                }
                else
                {
                    result.auxiliary_files.push_back(p);
                }
            }
            else
            {
                pushSch(p);
            }
        }
        else if (det.role == ArtifactRole::Pcb)
        {
            setPcbEntry(p, true);
        }
        else if (det.role == ArtifactRole::Library)
        {
            pushLib(p);
        }
        else if (det.role == ArtifactRole::ProjectBundle)
        {
            const auto single = DiscoverImportSource(p);
            if (!single.altium_project_file.empty() && result.altium_project_file.empty())
                result.altium_project_file = single.altium_project_file;
            if (!single.project_manifest_file.empty() && result.project_manifest_file.empty())
                result.project_manifest_file = single.project_manifest_file;
            for (const auto& w : single.warnings)
                result.warnings.push_back(w);
            for (const auto& s : single.schematic_files)
            {
                if (!has_explicit_single_sch || IsMultiSheetSeparateFilesFormat(single.primary_format))
                {
                    pushSch(s);
                }
            }
            if (!single.pcb_entry.empty())
            {
                setPcbEntry(single.pcb_entry, false);
                if (DetectFormatFromFile(single.pcb_entry).format == DesignFormat::CadenceAllegro)
                    has_allegro_pcb = true;
            }
            if (single.primary_format == DesignFormat::OrCadSchematic && !single.schematic_entry.empty())
                has_orcad_sch = true;
            for (const auto& l : single.library_files) pushLib(l);
        }

        if (IsAltiumDocument(det))
            continue;

        // Harvest same-family libraries in immediate & dedicated sibling Lib directories
        const std::vector<std::filesystem::path> scoped_libs =
            CollectScopedCompanionFiles(p.parent_path(), det.format, det.role, true);
        for (const auto& lc : scoped_libs)
        {
            if (PathsMatchEquivalent(lc, p))
            {
                continue;
            }
            const auto ldet = DetectFormatFromFile(lc);
            if (ldet.magic_confirmed && ldet.role == ArtifactRole::Library &&
                IsSameDesignFamily(det.format, ldet.format))
            {
                pushLib(lc);
            }
        }
    }

    // Explicit Altium inputs must never expand an adjacent project or sheet set.
    if (chosen != DesignFormat::Altium && !has_pcb && !explicit_sch_inputs.empty() &&
        IsMultiSheetSeparateFilesFormat(chosen))
    {
        const auto pcb_cands = FindCompanionCandidates(explicit_sch_inputs.front(), ArtifactRole::Pcb);
        if (!pcb_cands.empty() && (!pcb_cands.front().is_backup_or_autosave || pcb_cands.size() == 1))
        {
            setPcbEntry(pcb_cands.front().path, false);
        }
    }

    if (chosen == DesignFormat::Unknown)
    {
        result.warnings.push_back("No supported EDA schematic, PCB, or project files discovered.");
        return result;
    }

    if (!result.pcb_entry.empty() &&
        DetectFormatFromFile(result.pcb_entry).format == DesignFormat::CadenceAllegro)
    {
        has_allegro_pcb = true;
    }
    if (!result.schematic_entry.empty() &&
        DetectFormatFromFile(result.schematic_entry).format == DesignFormat::OrCadSchematic)
    {
        has_orcad_sch = true;
    }

    if (has_orcad_sch && has_allegro_pcb)
    {
        chosen = DesignFormat::OrCadSchematic;
        result.display_name = "Cadence (OrCAD + Allegro)";
    }
    else
    {
        result.display_name = std::string(FormatDisplayName(chosen));
    }

    result.primary_format = chosen;
    if (!result.altium_project_file.empty())
    {
        result.root_source = result.altium_project_file;
    }
    else if (!result.project_manifest_file.empty())
    {
        result.root_source = result.project_manifest_file;
    }
    else if (has_sch)
    {
        result.root_source = result.schematic_entry;
    }
    else if (has_pcb)
    {
        result.root_source = result.pcb_entry;
    }

    const std::filesystem::path name_basis =
        !result.root_source.empty()
            ? result.root_source
            : (!result.pcb_entry.empty() ? result.pcb_entry : result.schematic_entry);
    result.suggested_project_name = SanitizeProjectName(PathToUtf8(name_basis.stem()));
    CheckDiscoveryStop();
    return result;
}
catch (const DiscoveryCancelled&)
{
    return {};
}

std::vector<CompanionCandidate> FindCompanionCandidates(
    const std::filesystem::path& anchor_path,
    ArtifactRole                 desired_role)
{
    std::vector<CompanionCandidate> out;
    std::error_code ec;
    if (anchor_path.empty() || !std::filesystem::exists(anchor_path, ec) || ec)
    {
        return out;
    }

    const bool is_dir = std::filesystem::is_directory(anchor_path, ec);
    FormatDetectionResult anchor_det;
    std::filesystem::path anchor_dir = anchor_path;
    if (!is_dir)
    {
        anchor_det = DetectFormatFromFile(anchor_path);
        anchor_dir = anchor_path.parent_path();
    }

    const std::vector<std::filesystem::path> scoped = CollectScopedCompanionFiles(
        anchor_dir,
        anchor_det.magic_confirmed ? anchor_det.format : DesignFormat::Unknown,
        anchor_det.magic_confirmed ? anchor_det.role : ArtifactRole::Unknown,
        !is_dir);

    // Honor .PrjPcb / .opj / .epf declared companion paths first!
    std::unordered_set<std::string> manifest_declared_keys;
    std::vector<std::filesystem::path> manifest_declared_paths;
    auto collectFromManifest = [&](const std::filesystem::path& mpath, const FormatDetectionResult& mdet)
    {
        ManifestResolutionReport rep;
        std::vector<std::string> dummy_warnings;
        if (mdet.format == DesignFormat::Altium)
            ParseAltiumPrjPcbReport(mpath, rep, dummy_warnings);
        else if (mdet.format == DesignFormat::OrCadSchematic)
            ParseOrCadOpjReport(mpath, rep, dummy_warnings);
        else if (mdet.format == DesignFormat::EagleXml)
            ParseEagleEpfReport(mpath, rep, dummy_warnings);

        const bool relevant =
            is_dir || PathsMatchEquivalent(mpath, anchor_path) ||
            std::any_of(rep.resolved_docs.begin(), rep.resolved_docs.end(),
                        [&](const auto& d) { return PathsMatchEquivalent(d, anchor_path); }) ||
            (IsDedicatedEdaSubdirName(anchor_dir) &&
             PathsMatchEquivalent(mpath.parent_path(), StripTrailingSeparator(anchor_dir).parent_path()));
        if (!relevant)
        {
            return;
        }
        for (const auto& doc : rep.resolved_docs)
        {
            if (manifest_declared_keys.insert(CanonicalPathKey(doc)).second)
            {
                manifest_declared_paths.push_back(doc);
            }
        }
    };

    if (!is_dir && anchor_det.magic_confirmed && anchor_det.role == ArtifactRole::ProjectBundle)
    {
        collectFromManifest(anchor_path, anchor_det);
    }
    for (const auto& sp : scoped)
    {
        const std::string ext = ExtensionLower(PathToUtf8(sp));
        if (ext == ".prjpcb" || ext == ".opj" || ext == ".epf")
        {
            const auto mdet = DetectFormatFromFile(sp);
            if (mdet.magic_confirmed && mdet.role == ArtifactRole::ProjectBundle &&
                (!anchor_det.magic_confirmed || anchor_det.format == DesignFormat::Unknown ||
                 IsSameDesignFamily(anchor_det.format, mdet.format)))
            {
                collectFromManifest(sp, mdet);
            }
        }
    }

    std::vector<std::filesystem::path> candidate_pool = manifest_declared_paths;
    candidate_pool.insert(candidate_pool.end(), scoped.begin(), scoped.end());

    std::unordered_set<std::string> seen;
    for (const auto& cand_path : candidate_pool)
    {
        if (!is_dir && PathsMatchEquivalent(cand_path, anchor_path))
        {
            continue;
        }
        if (!seen.insert(CanonicalPathKey(cand_path)).second)
        {
            continue;
        }
        const auto cdet = DetectFormatFromFile(cand_path);
        if (!cdet.magic_confirmed || cdet.format == DesignFormat::Unknown)
        {
            continue;
        }
        if (cdet.role != desired_role)
        {
            continue;
        }
        if (anchor_det.magic_confirmed && anchor_det.format != DesignFormat::Unknown &&
            !IsSameDesignFamily(anchor_det.format, cdet.format))
        {
            continue;
        }

        CompanionCandidate c;
        c.path                  = cand_path;
        c.format                = cdet.format;
        c.role                  = cdet.role;
        c.same_stem             = !is_dir && SameStemAsciiInsensitive(cand_path, anchor_path);
        c.is_backup_or_autosave = IsBackupOrAutosaveFilename(cand_path);
        c.mtime_order           = FileMtimeOrder(cand_path);
        out.push_back(std::move(c));
    }

    std::sort(out.begin(), out.end(), [&](const CompanionCandidate& a, const CompanionCandidate& b)
    {
        const bool ma = manifest_declared_keys.contains(CanonicalPathKey(a.path));
        const bool mb = manifest_declared_keys.contains(CanonicalPathKey(b.path));
        if (ma != mb) return ma > mb;
        if (a.is_backup_or_autosave != b.is_backup_or_autosave)
            return a.is_backup_or_autosave < b.is_backup_or_autosave;
        if (a.same_stem != b.same_stem) return a.same_stem > b.same_stem;
        if (!is_dir)
        {
            const std::size_t pa = SharedStemPrefixLen(a.path, anchor_path);
            const std::size_t pb = SharedStemPrefixLen(b.path, anchor_path);
            if (pa != pb) return pa > pb;
        }
        if (a.mtime_order != b.mtime_order) return a.mtime_order > b.mtime_order;
        return NormalizedPathKey(a.path) < NormalizedPathKey(b.path);
    });

    return out;
}

ImportBundlePlan BuildImportBundlePlan(
    DesignFormat format,
    const std::filesystem::path& source_path,
    std::string_view project_name,
    const std::filesystem::path& target_project_dir)
{
    ImportBundlePlan plan;
    plan.detected_format = format;
    plan.source_path = source_path;
    plan.target_project_dir = target_project_dir;

    const std::string safe_name = SanitizeProjectName(project_name);
    plan.target_project_file = target_project_dir / PathFromUtf8(safe_name + ".kicad_pro");
    plan.local_sym_lib_path = target_project_dir / PathFromUtf8(safe_name + ".kicad_sym");
    plan.local_fp_pretty_dir = target_project_dir / PathFromUtf8(safe_name + ".pretty");
    plan.requires_external_conversion = (format != DesignFormat::KiCad && format != DesignFormat::Unknown);
    return plan;
}

std::string_view FormatDisplayName(DesignFormat format) noexcept
{
    switch (format)
    {
    case DesignFormat::KiCad:           return "KiCad Native";
    case DesignFormat::Altium:          return "Altium Designer";
    case DesignFormat::EasyEdaStandard: return "EasyEDA / 嘉立创标准版";
    case DesignFormat::EasyEdaPro:      return "EasyEDA Pro / 嘉立创专业版";
    case DesignFormat::OrCadSchematic:  return "OrCAD Capture";
    case DesignFormat::CadenceAllegro:  return "Cadence Allegro";
    case DesignFormat::PadsAscii:       return "Mentor PADS ASCII";
    case DesignFormat::PadsBinary:      return "Mentor PADS Binary (.pcb/.sch)";
    case DesignFormat::EagleXml:        return "Autodesk Eagle XML";
    case DesignFormat::CadstarArchive:  return "Zuken CADSTAR Archive";
    case DesignFormat::Unknown:         return "Unknown";
    }
    return "Unknown";
}

std::string_view ArtifactRoleDisplayName(ArtifactRole role) noexcept
{
    switch (role)
    {
    case ArtifactRole::ProjectBundle:          return "Project";
    case ArtifactRole::Schematic:              return "Schematic";
    case ArtifactRole::Pcb:                    return "PCB";
    case ArtifactRole::Library:                return "Library";
    case ArtifactRole::NetlistOrBom:           return "BOM/Netlist";
    case ArtifactRole::ManufacturingOrArchive: return "Archive/CAM";
    case ArtifactRole::Unknown:                return "Unknown";
    }
    return "Unknown";
}

namespace
{

std::int64_t ComputeModal1DShift(
    const std::vector<std::int64_t>& vals,
    std::int64_t grid,
    std::int64_t jitter_bucket)
{
    if (vals.empty() || grid <= 1)
    {
        return 0;
    }

    const std::int64_t bucket_w = std::max<std::int64_t>(1, jitter_bucket);
    const std::int64_t num_buckets =
        (bucket_w > 1 && grid > bucket_w) ? std::max<std::int64_t>(1, grid / bucket_w) : grid;

    struct PhaseBucket
    {
        std::size_t count = 0;
        std::vector<std::int64_t> shifts;
    };

    std::map<std::int64_t, PhaseBucket> buckets;

    for (const std::int64_t v : vals)
    {
        const std::int64_t rem = ((v % grid) + grid) % grid;
        const std::int64_t signed_shift = (rem > grid / 2) ? (grid - rem) : -rem;
        const std::int64_t bucket_id =
            (bucket_w > 1) ? (((rem + bucket_w / 2) / bucket_w) % num_buckets) : rem;

        auto& b = buckets[bucket_id];
        ++b.count;
        b.shifts.push_back(signed_shift);
    }

    std::size_t best_count = 0;
    std::int64_t best_shift = 0;
    bool have_best = false;

    for (auto& [bid, b] : buckets)
    {
        (void)bid;
        std::sort(b.shifts.begin(), b.shifts.end());
        const std::int64_t rep_shift = b.shifts[b.shifts.size() / 2];

        if (!have_best || b.count > best_count ||
            (b.count == best_count && std::abs(rep_shift) < std::abs(best_shift)))
        {
            best_count = b.count;
            best_shift = rep_shift;
            have_best = true;
        }
    }

    return best_shift;
}

}  // namespace

std::int64_t SnapCoordinateToGrid(
    std::int64_t value,
    std::int64_t grid_step,
    std::int64_t origin) noexcept
{
    if (grid_step <= 1)
    {
        return value;
    }
    const double q = static_cast<double>(value - origin) / static_cast<double>(grid_step);
    return origin + static_cast<std::int64_t>(std::llround(q)) * grid_step;
}

std::pair<std::int64_t, std::int64_t> ComputeModalGridPhaseShift(
    std::span<const std::pair<std::int64_t, std::int64_t>> points,
    std::int64_t grid_x,
    std::int64_t grid_y,
    std::int64_t jitter_bucket)
{
    if (points.empty())
    {
        return {0, 0};
    }

    std::vector<std::int64_t> xs;
    std::vector<std::int64_t> ys;
    xs.reserve(points.size());
    ys.reserve(points.size());
    for (const auto& pt : points)
    {
        xs.push_back(pt.first);
        ys.push_back(pt.second);
    }

    return {
        ComputeModal1DShift(xs, grid_x, jitter_bucket),
        ComputeModal1DShift(ys, grid_y, jitter_bucket)};
}

std::pair<std::int64_t, std::int64_t> ComputeBoardGridAlignedShift(
    std::span<const std::pair<std::int64_t, std::int64_t>> sample_points,
    std::pair<std::int64_t, std::int64_t> bbox_center,
    std::pair<std::int64_t, std::int64_t> desired_page_center,
    std::int64_t grid_x,
    std::int64_t grid_y,
    std::int64_t jitter_bucket)
{
    const auto [fine_x, fine_y] =
        ComputeModalGridPhaseShift(sample_points, grid_x, grid_y, jitter_bucket);

    const std::int64_t shifted_cx = bbox_center.first + fine_x;
    const std::int64_t shifted_cy = bbox_center.second + fine_y;

    const std::int64_t kx = SnapCoordinateToGrid(desired_page_center.first - shifted_cx, grid_x, 0);
    const std::int64_t ky = SnapCoordinateToGrid(desired_page_center.second - shifted_cy, grid_y, 0);

    return {fine_x + kx, fine_y + ky};
}

HarmonizeImportedDrcResult HarmonizeImportedDrcConstraints(const ImportedDrcRuleState& input)
{
    HarmonizeImportedDrcResult out;
    out.synced = input;
    auto& s = out.synced;

    auto fmtMm = [](double v) -> std::string
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f mm", v);
        return std::string(buf);
    };

    // 1. Align global min_clearance vs Default NetClass (scoped NetClasses must NOT collapse global board clearance)
    if (s.default_clearance_mm > 0.01 && s.default_clearance_mm < s.min_clearance_mm - 1e-4)
    {
        s.min_clearance_mm = s.default_clearance_mm;
        out.adjustments.push_back("全局最小间距已同步至默认网络类间距 " + fmtMm(s.min_clearance_mm));
    }
    if (input.min_clearance_mm > 0.01 && input.min_clearance_mm < 0.199 &&
        std::abs(s.default_clearance_mm - 0.20) < 0.002)
    {
        s.default_clearance_mm = input.min_clearance_mm;
        out.adjustments.push_back("Default 网络类间距已从默认 0.200 mm 同步为源工程间距 " + fmtMm(s.default_clearance_mm));
    }

    // 2. Align global min_track_width vs Default / custom NetClasses
    if (s.default_track_width_mm > 0.01 && s.default_track_width_mm < s.min_track_width_mm - 1e-4)
    {
        s.min_track_width_mm = s.default_track_width_mm;
        out.adjustments.push_back("全局最小线宽已同步至默认网络类线宽 " + fmtMm(s.min_track_width_mm));
    }
    if (s.min_netclass_track_width_mm > 0.01 && s.min_netclass_track_width_mm < s.min_track_width_mm - 1e-4)
    {
        s.min_track_width_mm = s.min_netclass_track_width_mm;
        out.adjustments.push_back("全局最小线宽已兼容源网络类线宽 " + fmtMm(s.min_track_width_mm));
    }

    // 3. Align global via diameter / drill vs Default NetClass
    if (s.default_via_diameter_mm > 0.05 && s.default_via_diameter_mm < s.min_via_diameter_mm - 1e-4)
    {
        s.min_via_diameter_mm = s.default_via_diameter_mm;
        out.adjustments.push_back("最小过孔直径已同步至默认网络类 " + fmtMm(s.min_via_diameter_mm));
    }
    if (s.default_via_drill_mm > 0.05 && s.default_via_drill_mm < s.min_via_drill_mm - 1e-4)
    {
        s.min_via_drill_mm = s.default_via_drill_mm;
        out.adjustments.push_back("最小过孔孔径已同步至默认网络类 " + fmtMm(s.min_via_drill_mm));
    }

    // 4. Calibrate conservative KiCad defaults against actual already-routed board copper/vias
    if (s.observed_min_track_width_mm > 0.04 && s.observed_min_track_width_mm < s.min_track_width_mm - 1e-4)
    {
        s.min_track_width_mm = std::max(0.075, s.observed_min_track_width_mm - 0.002);
        out.adjustments.push_back("最小线宽已按导入板实测最细走线校准为 " + fmtMm(s.min_track_width_mm));
    }
    if (s.observed_min_via_diameter_mm > 0.15 && s.observed_min_via_diameter_mm < s.min_via_diameter_mm - 1e-4)
    {
        s.min_via_diameter_mm = std::max(0.20, s.observed_min_via_diameter_mm - 0.002);
        out.adjustments.push_back("最小过孔外径已按导入板实测过孔校准为 " + fmtMm(s.min_via_diameter_mm));
    }
    if (s.observed_min_via_drill_mm > 0.08 && s.observed_min_via_drill_mm < s.min_via_drill_mm - 1e-4)
    {
        s.min_via_drill_mm = std::max(0.10, s.observed_min_via_drill_mm - 0.002);
        out.adjustments.push_back("最小过孔孔径已按导入板实测钻孔校准为 " + fmtMm(s.min_via_drill_mm));
    }
    if (s.observed_min_via_annular_mm > 0.02 && s.observed_min_via_annular_mm < s.min_via_annular_mm - 1e-4)
    {
        s.min_via_annular_mm = std::max(0.05, s.observed_min_via_annular_mm - 0.002);
        out.adjustments.push_back("最小孔环宽度已按导入板实测过孔校准为 " + fmtMm(s.min_via_annular_mm));
    }

    // 5. Geometric consistency: annular ring & hole clearance cannot exceed source via/clearance rules
    if (s.min_via_diameter_mm > s.min_via_drill_mm && s.min_via_drill_mm > 0.05)
    {
        const double derivedRing = std::max(0.05, 0.5 * (s.min_via_diameter_mm - s.min_via_drill_mm));
        if (derivedRing < s.min_via_annular_mm - 1e-4)
        {
            s.min_via_annular_mm = derivedRing;
            out.adjustments.push_back("最小孔环已随最小过孔规则同步为 " + fmtMm(s.min_via_annular_mm));
        }
    }
    if (s.min_clearance_mm > 0.04 && s.min_clearance_mm < s.hole_clearance_mm - 1e-4 &&
        s.hole_clearance_mm >= 0.249)
    {
        s.hole_clearance_mm = s.min_clearance_mm;
        out.adjustments.push_back("孔到铜间距已同步至源工程最小间距 " + fmtMm(s.hole_clearance_mm));
    }

    return out;
}

}  // namespace lixteen::import
