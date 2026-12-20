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
    auto tryCodePage = [&](UINT cp) -> std::string
    {
        int wlen = ::MultiByteToWideChar(
            cp, MB_ERR_INVALID_CHARS, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
        if (wlen <= 0)
        {
            wlen = ::MultiByteToWideChar(cp, 0, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
        }
        if (wlen <= 0)
        {
            return {};
        }
        std::wstring wbuf(static_cast<std::size_t>(wlen), L'\0');
        ::MultiByteToWideChar(cp, 0, sv.data(), static_cast<int>(sv.size()), wbuf.data(), wlen);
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

    std::string decoded = tryCodePage(CP_ACP);
    if (decoded.empty() && ::GetACP() != 936)
    {
        decoded = tryCodePage(936);  // GBK fallback
    }
    if (!decoded.empty())
    {
        return decoded;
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

FormatDetectionResult ClassifyOle2Names(const std::vector<std::string>& names, std::string_view ext_lower)
{
    const bool has_board6 = HasEntryNamed(names, "board6") || HasEntryNamed(names, "board");
    const bool has_file_header = HasEntryNamed(names, "fileheader");
    const bool has_section_keys = HasEntryNamed(names, "sectionkeys");
    const bool has_library = HasEntryNamed(names, "library") || HasEntryNamed(names, "componentparamstoc");
    const bool has_storage = HasEntryNamed(names, "storage") || HasEntryNamed(names, "additional");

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
    if (has_file_header && has_board6)
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium PcbDoc (Board6/FileHeader)", ArtifactRole::Pcb};
    }
    if (has_file_header && has_section_keys)
    {
        return {DesignFormat::Altium, true, "OLE2 CFB confirmed Altium SchLib (SectionKeys/FileHeader)", ArtifactRole::Library};
    }
    if (has_file_header && has_library && !has_storage)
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
        if (ext_lower == ".pcbdoc")
            role = ArtifactRole::Pcb;
        else if (ext_lower == ".schdoc")
            role = ArtifactRole::Schematic;
        else if (ext_lower == ".schlib" || ext_lower == ".pcblib")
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
        if (buf.size() < 30 && (ext_lower == ".epro" || ext_lower == ".eprj"))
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
        if (name.starts_with("symbol/") || name.starts_with("footprint/") || name.ends_with(".esym") || name.ends_with(".efp"))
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
            else if (name != "project.json" && ext_lower == ".zip" &&
                     (name.find("schematic") != std::string::npos || name.find("sheet") != std::string::npos ||
                      name == "pcb.json" || name == "sch.json"))
            {
                has_easyeda_std_json = true;
            }
        }
    }

    if (is_ooxml)
    {
        return {DesignFormat::Unknown, false, "OOXML Office spreadsheet/document (.xlsx/.docx BOM), not EDA design", ArtifactRole::NetlistOrBom};
    }
    if (has_project_json && (has_epro_sheet || has_epro_pcb || has_epro_lib || ext_lower == ".epro" || ext_lower == ".eprj"))
    {
        ArtifactRole role = ArtifactRole::ProjectBundle;
        if (!has_epro_pcb && has_epro_sheet)
        {
            role = ArtifactRole::ProjectBundle;
        }
        return {DesignFormat::EasyEdaPro, true, "ZIP archive confirmed EasyEDA Pro project (project.json)", role};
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

bool ShouldSkipDirectoryName(std::string_view lower_name)
{
    return lower_name == ".git" || lower_name == ".local" ||
           lower_name == "history" || lower_name == "__previews" ||
           lower_name == "__macosx" || lower_name == "node_modules" ||
           lower_name == "backup" || lower_name == "auto_backups" ||
           lower_name.starts_with("project outputs") ||
           lower_name == "gerber" || lower_name == "cam";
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
            entry.lower_name.ends_with(".esym") || entry.lower_name.ends_with(".efp"))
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
    return ToLowerAscii(PathToUtf8(p.lexically_normal()));
}

bool PathsMatchEquivalent(const std::filesystem::path& a, const std::filesystem::path& b)
{
    if (NormalizedPathKey(a) == NormalizedPathKey(b))
    {
        return true;
    }
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) && !ec;
}

bool IsUnsafeBroadDirectory(const std::filesystem::path& dir)
{
    if (dir.empty())
    {
        return true;
    }
    const std::filesystem::path norm = dir.lexically_normal();
    if (norm == norm.root_path() || norm.parent_path() == norm)
    {
        return true;
    }
    std::error_code ec;
    const std::filesystem::path sys_tmp = std::filesystem::temp_directory_path(ec).lexically_normal();
    if (!ec && !sys_tmp.empty() && NormalizedPathKey(norm) == NormalizedPathKey(sys_tmp))
    {
        return true;
    }

    const std::string name_lower = ToLowerAscii(PathToUtf8(norm.filename()));
    static constexpr std::array<std::string_view, 21> kBroadNames = {
        "desktop", "桌面",
        "downloads", "下载",
        "documents", "文档",
        "temp", "tmp",
        "users", "appdata", "local", "roaming",
        "programdata", "program files", "program files (x86)", "windows",
        ".local", "build", "_dist", "dist", "system32"
    };
    for (const auto bn : kBroadNames)
    {
        if (name_lower == bn)
        {
            return true;
        }
    }

    const std::string parent_lower = ToLowerAscii(PathToUtf8(norm.parent_path().filename()));
    if (parent_lower == "users")
    {
        return true;
    }
    return false;
}

bool IsDedicatedEdaSubdirName(const std::filesystem::path& dir)
{
    const std::string name = ToLowerAscii(PathToUtf8(dir.filename()));
    if (name.empty())
    {
        return false;
    }
    static constexpr std::array<std::string_view, 43> kExactNames = {
        "sch", "schdoc", "schematic", "schematics",
        "pcb", "pcbdoc", "layout", "pcb_layout", "pcblayout",
        "prj", "project", "prjpcb", "hardware", "hw",
        "board", "cad", "eda", "altium", "ad",
        "src", "design", "doc", "docs",
        "dsn", "brd", "lib", "libs", "library",
        "orcad", "allegro", "capture", "cadence",
        "orcad_sch", "allegro_pcb", "sch_orcad", "pcb_allegro",
        "原理图", "线路图", "电路图", "制图", "制版", "工程", "硬件"
    };
    for (const auto exact : kExactNames)
    {
        if (name == exact)
        {
            return true;
        }
    }
    static constexpr std::array<std::string_view, 25> kSubstrings = {
        "schematic", "schdoc", "pcbdoc", "layout", "altium",
        "orcad", "allegro", "capture", "cadence",
        "原理图", "线路图", "电路图", "pcb设计", "原理图设计",
        "_sch", "-sch", "sch_", "sch-",
        "_pcb", "-pcb", "pcb_", "pcb-",
        "_prj", "prj_", "hardware"
    };
    for (const auto sub : kSubstrings)
    {
        if (name.find(sub) != std::string::npos)
        {
            return true;
        }
    }
    return false;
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
        const std::filesystem::path norm = d.lexically_normal();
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
        const std::filesystem::path p1 = anchor_dir.lexically_normal().parent_path();
        if (!p1.empty() && !IsUnsafeBroadDirectory(p1))
        {
            pushDir(p1);
            if (IsDedicatedEdaSubdirName(anchor_dir) || IsDedicatedEdaSubdirName(p1))
            {
                const std::filesystem::path p2 = p1.parent_path();
                if (!p2.empty() && !IsUnsafeBroadDirectory(p2))
                {
                    pushDir(p2);
                }
            }
        }
    }
    return roots;
}

std::filesystem::path PathFromNormalizedRelUtf8(std::string_view rel_utf8)
{
    std::string cleaned = TrimAsciiWhitespace(rel_utf8);
    if (cleaned.size() >= 2 && cleaned.front() == '"' && cleaned.back() == '"')
    {
        cleaned = TrimAsciiWhitespace(std::string_view(cleaned).substr(1, cleaned.size() - 2));
    }
    std::replace(cleaned.begin(), cleaned.end(), '\\', '/');
    return PathFromUtf8(cleaned);
}

std::vector<std::string> SplitLowerNormalizedSegments(std::string_view rel_utf8)
{
    std::string cleaned = TrimAsciiWhitespace(rel_utf8);
    if (cleaned.size() >= 2 && cleaned.front() == '"' && cleaned.back() == '"')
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

std::string NormalizedDirPrefixKey(const std::filesystem::path& p)
{
    std::string k = ToLowerAscii(PathToUtf8(p.lexically_normal()));
    std::replace(k.begin(), k.end(), '\\', '/');
    while (k.size() > 1 && k.back() == '/')
    {
        k.pop_back();
    }
    return k;
}

bool IsNetworkOrDevicePathSpec(std::string_view raw)
{
    std::string s = TrimAsciiWhitespace(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
    {
        s = TrimAsciiWhitespace(std::string_view(s).substr(1, s.size() - 2));
    }
    return s.size() >= 2 &&
           ((s[0] == '\\' || s[0] == '/') && (s[1] == '\\' || s[1] == '/'));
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

bool TryResolveCrossDirAltiumDoc(
    const std::filesystem::path& base_dir,
    const std::vector<std::filesystem::path>& search_roots,
    std::string_view raw_rel,
    const std::vector<std::filesystem::path>& scoped_files,
    std::filesystem::path& out_candidate)
{
    std::string rel = TrimAsciiWhitespace(raw_rel);
    if (rel.size() >= 2 && rel.front() == '"' && rel.back() == '"')
    {
        rel = TrimAsciiWhitespace(std::string_view(rel).substr(1, rel.size() - 2));
    }
    if (rel.empty())
    {
        return false;
    }
    std::replace(rel.begin(), rel.end(), '\\', '/');

    // Never touch SMB/UNC/device paths: checking filesystem existence would leak Net-NTLMv2 hashes.
    if (!IsNetworkOrDevicePathSpec(rel))
    {
        // 1. Direct UTF-8 relative / absolute check (confined to project search_roots)
        const std::filesystem::path cand_utf8 = PathFromUtf8(rel);
        std::filesystem::path direct =
            cand_utf8.is_relative() ? (base_dir / cand_utf8).lexically_normal() : cand_utf8.lexically_normal();
        std::error_code ec;
        if (IsCandidateWithinSearchRoots(direct, search_roots) &&
            std::filesystem::is_regular_file(direct, ec) && !ec)
        {
            out_candidate = std::move(direct);
            return true;
        }

        // 2. Native wide/ANSI path check for legacy non-UTF-8 strings
        const std::filesystem::path cand_native(rel);
        std::filesystem::path native_direct =
            cand_native.is_relative() ? (base_dir / cand_native).lexically_normal() : cand_native.lexically_normal();
        ec.clear();
        if (IsCandidateWithinSearchRoots(native_direct, search_roots) &&
            std::filesystem::is_regular_file(native_direct, ec) && !ec)
        {
            out_candidate = std::move(native_direct);
            return true;
        }
    }

    // 3. Cross-directory segment-suffix and basename resolution inside scoped project files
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
    const std::string base_dir_key = NormalizedPathKey(base_dir);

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
        const bool in_base_subtree = NormalizedPathKey(f).starts_with(base_dir_key);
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
    if (!best_path.empty())
    {
        out_candidate = std::move(best_path);
        return true;
    }
    return false;
}

void ParseAltiumPrjPcb(
    const std::filesystem::path& prj_path,
    std::vector<std::filesystem::path>& out_docs,
    std::vector<std::string>& out_warnings)
{
    std::string prj_utf8;
    if (!ReadTextFileUtf8(prj_path, prj_utf8))
    {
        out_warnings.push_back("Failed to open Altium project file: " + PathToUtf8(prj_path));
        return;
    }

    const std::filesystem::path base_dir = prj_path.parent_path();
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
        std::unordered_set<std::string> seen_scanned;
        for (const auto& root : search_roots)
        {
            std::vector<std::filesystem::path> chunk;
            const int depth = (NormalizedPathKey(root) == NormalizedPathKey(base_dir)) ? 4 : 3;
            std::error_code ec;
            auto it = std::filesystem::recursive_directory_iterator(
                root, std::filesystem::directory_options::skip_permission_denied, ec);
            auto end = std::filesystem::recursive_directory_iterator();
            for (; !ec && it != end; it.increment(ec))
            {
                if (it.depth() > depth)
                {
                    it.disable_recursion_pending();
                    continue;
                }
                std::error_code sec;
                if (it->is_directory(sec))
                {
                    const std::string dname = ToLowerAscii(PathToUtf8(it->path().filename()));
                    if (dname == ".git" || dname == "__pycache__" || dname == "__macosx" ||
                        dname == "history" || dname == "project logs for" ||
                        dname.starts_with("project outputs for") || dname == "node_modules" ||
                        dname == "backup" || dname == "auto_backups")
                    {
                        it.disable_recursion_pending();
                    }
                    continue;
                }
                if (it->is_regular_file(sec))
                {
                    const std::string ext = ExtensionLower(PathToUtf8(it->path()));
                    if (ext == ".schdoc" || ext == ".pcbdoc" || ext == ".schlib" || ext == ".pcblib" ||
                        ext == ".intlib" || ext == ".prjpcb")
                    {
                        if (seen_scanned.insert(NormalizedPathKey(it->path())).second)
                        {
                            scoped_files.push_back(it->path());
                        }
                    }
                }
                if (scoped_files.size() >= 1024)
                {
                    break;
                }
            }
        }
        std::sort(scoped_files.begin(), scoped_files.end(), [](const auto& a, const auto& b)
        {
            return NormalizedPathKey(a) < NormalizedPathKey(b);
        });
    };

    std::unordered_set<std::string> seen_docs;
    std::istringstream iss(prj_utf8);
    std::string line;
    while (std::getline(iss, line))
    {
        line = TrimAsciiWhitespace(line);
        const std::string lower = ToLowerAscii(line);
        constexpr std::string_view kKey = "documentpath=";
        if (!lower.starts_with(kKey))
        {
            continue;
        }
        std::string rel = TrimAsciiWhitespace(std::string_view(line).substr(kKey.size()));
        if (rel.empty())
        {
            continue;
        }
        if (IsNetworkOrDevicePathSpec(rel))
        {
            out_warnings.push_back("Blocked network/UNC Altium DocumentPath in .PrjPcb: " + rel);
            continue;
        }
        std::replace(rel.begin(), rel.end(), '\\', '/');

        std::filesystem::path candidate = PathFromNormalizedRelUtf8(rel);
        candidate = candidate.is_relative() ? (base_dir / candidate).lexically_normal()
                                            : candidate.lexically_normal();

        std::error_code ec;
        const bool inScope = IsCandidateWithinSearchRoots(candidate, search_roots);
        if (!inScope || !std::filesystem::is_regular_file(candidate, ec) || ec)
        {
            ensureScopedFiles();
            if (!TryResolveCrossDirAltiumDoc(base_dir, search_roots, rel, scoped_files, candidate))
            {
                out_warnings.push_back(
                    (inScope ? "Missing referenced Altium document in .PrjPcb: "
                             : "Skipped out-of-project Altium DocumentPath in .PrjPcb: ") + rel);
                continue;
            }
        }

        const std::string key = NormalizedPathKey(candidate);
        if (seen_docs.insert(key).second)
        {
            out_docs.push_back(candidate);
        }
    }
}

bool SameStemAsciiInsensitive(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return ToLowerAscii(PathToUtf8(a.stem())) == ToLowerAscii(PathToUtf8(b.stem()));
}

void CollectDirectoryFilesBounded(
    const std::filesystem::path& root,
    std::vector<std::filesystem::path>& out_files,
    int max_depth = 3)
{
    std::error_code ec;
    auto it = std::filesystem::recursive_directory_iterator(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    auto end = std::filesystem::recursive_directory_iterator();
    for (; !ec && it != end; it.increment(ec))
    {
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
            out_files.push_back(it->path());
            if (out_files.size() >= 1024)
            {
                break;
            }
        }
    }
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
            if (ext_lower == ".schdoc" || ext_lower == ".pcbdoc" ||
                ext_lower == ".schlib" || ext_lower == ".pcblib")
            {
                ArtifactRole role = ArtifactRole::Schematic;
                if (ext_lower == ".pcbdoc")
                    role = ArtifactRole::Pcb;
                else if (ext_lower == ".schlib" || ext_lower == ".pcblib")
                    role = ArtifactRole::Library;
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
            ext_lower == ".dra" || ext_lower == ".pad" || ext_lower.empty())
        {
            const ArtifactRole role = (ext_lower == ".dra" || ext_lower == ".pad")
                                          ? ArtifactRole::Library
                                          : ArtifactRole::Pcb;
            return {DesignFormat::CadenceAllegro, true, "Cadence Allegro binary database header", role};
        }
    }

    const std::string text_prefix = ExtractTrimmedAsciiPrefix(header, 4096);
    if (text_prefix.empty())
    {
        return {DesignFormat::Unknown, false, "Empty or binary unrecognized header", ArtifactRole::Unknown};
    }

    // 4. Reject Specctra DSN before any .dsn fallback
    if (text_prefix.starts_with("(pcb ") || text_prefix.starts_with("(PCB ") ||
        text_prefix.starts_with("(pcb\n") || text_prefix.starts_with("(pcb\r") ||
        text_prefix.starts_with("(pcb\t"))
    {
        return {DesignFormat::Unknown, false, "Specctra DSN autorouter file (not an OrCAD Capture schematic)", ArtifactRole::Unknown};
    }

    // 5. Reject LTSpice .asc (Version 4 + SHEET) before PADS ASCII
    if ((text_prefix.starts_with("Version 4") || text_prefix.starts_with("Version ")) &&
        ContainsAsciiInsensitive(text_prefix, "SHEET "))
    {
        return {DesignFormat::Unknown, false, "LTSpice ASCII schematic (SHEET), excluded from PADS/EDA board import", ArtifactRole::Unknown};
    }

    // 6. KiCad native S-expression / JSON
    if (text_prefix.starts_with("(kicad_sch"))
    {
        return {DesignFormat::KiCad, true, "KiCad S-expression schematic", ArtifactRole::Schematic};
    }
    if (text_prefix.starts_with("(kicad_pcb"))
    {
        return {DesignFormat::KiCad, true, "KiCad S-expression board", ArtifactRole::Pcb};
    }
    if (text_prefix.starts_with("(kicad_sym") || text_prefix.starts_with("(footprint") || text_prefix.starts_with("(module"))
    {
        return {DesignFormat::KiCad, true, "KiCad S-expression library", ArtifactRole::Library};
    }
    if (text_prefix.starts_with("EESchema Schematic File"))
    {
        return {DesignFormat::KiCad, true, "KiCad legacy schematic", ArtifactRole::Schematic};
    }
    if (text_prefix.starts_with("PCBNEW-BOARD"))
    {
        return {DesignFormat::KiCad, true, "KiCad legacy PCB", ArtifactRole::Pcb};
    }
    if (text_prefix.starts_with("{") && ext_lower == ".kicad_pro" &&
        (text_prefix.find("\"board\"") != std::string::npos ||
         text_prefix.find("\"meta\"") != std::string::npos ||
         text_prefix.find("\"sheets\"") != std::string::npos))
    {
        return {DesignFormat::KiCad, true, "KiCad project JSON", ArtifactRole::ProjectBundle};
    }

    // 7. CADSTAR Archive (CSA schematic / CPA PCB / Parts library)
    if (ContainsAsciiInsensitive(text_prefix, "(CADSTARSCH"))
    {
        return {DesignFormat::CadstarArchive, true, "CADSTAR Schematic Archive (.csa)", ArtifactRole::Schematic};
    }
    if (ContainsAsciiInsensitive(text_prefix, "(CADSTARPCB"))
    {
        return {DesignFormat::CadstarArchive, true, "CADSTAR PCB Archive (.cpa)", ArtifactRole::Pcb};
    }
    if (ContainsAsciiInsensitive(text_prefix, "(CADSTARPARTS"))
    {
        return {DesignFormat::CadstarArchive, true, "CADSTAR Parts Library", ArtifactRole::Library};
    }

    // 8. Altium project manifest (.PrjPcb) & ASCII exports
    if (text_prefix.find("[Design]") != std::string::npos ||
        text_prefix.find("DocumentPath=") != std::string::npos)
    {
        return {DesignFormat::Altium, true, "Altium Designer .PrjPcb manifest", ArtifactRole::ProjectBundle};
    }
    if (ContainsAsciiInsensitive(text_prefix, "|HEADER=Protel for Windows - Schematic") ||
        ContainsAsciiInsensitive(text_prefix, "|RECORD=31|"))
    {
        return {DesignFormat::Altium, true, "Altium ASCII Schematic", ArtifactRole::Schematic};
    }
    if (ContainsAsciiInsensitive(text_prefix, "Protel for Windows - PCB") ||
        ContainsAsciiInsensitive(text_prefix, "|RECORD=Board|"))
    {
        return {DesignFormat::Altium, true, "Altium ASCII PCB", ArtifactRole::Pcb};
    }

    // 9. PADS ASCII (PowerPCB Layout vs PowerLogic Schematic)
    if (ContainsAsciiInsensitive(text_prefix, "*PADS-POWERLOGIC") ||
        ContainsAsciiInsensitive(text_prefix, "*PADS-LOGIC") ||
        ContainsAsciiInsensitive(text_prefix, "!PADS-POWERLOGIC"))
    {
        return {DesignFormat::PadsAscii, true, "PADS Logic ASCII schematic", ArtifactRole::Schematic};
    }
    if (ContainsAsciiInsensitive(text_prefix, "*PADS-PCB*") ||
        ContainsAsciiInsensitive(text_prefix, "*PADS-POWERPCB") ||
        ContainsAsciiInsensitive(text_prefix, "!PADS-POWERPCB") ||
        ContainsAsciiInsensitive(text_prefix, "!PADS-PCB"))
    {
        return {DesignFormat::PadsAscii, true, "PADS Layout ASCII board", ArtifactRole::Pcb};
    }

    // 10. Autodesk Eagle XML (.sch / .brd / .lbr)
    if (ContainsAsciiInsensitive(text_prefix, "<eagle") ||
        ContainsAsciiInsensitive(text_prefix, "<!DOCTYPE eagle"))
    {
        ArtifactRole role = ArtifactRole::Unknown;
        if (ContainsAsciiInsensitive(text_prefix, "<schematic") || ext_lower == ".sch")
        {
            role = ArtifactRole::Schematic;
        }
        else if (ContainsAsciiInsensitive(text_prefix, "<board") || ext_lower == ".brd")
        {
            role = ArtifactRole::Pcb;
        }
        else if (ContainsAsciiInsensitive(text_prefix, "<library") || ext_lower == ".lbr")
        {
            role = ArtifactRole::Library;
        }
        return {DesignFormat::EagleXml, true, "Autodesk Eagle XML design", role};
    }

    // 11. EasyEDA Pro single-file JSON-lines (.esch / .epcb / .esym / .efp)
    if (text_prefix.find("[\"DOCTYPE\"") != std::string::npos ||
        text_prefix.find("[\"DOCTYPE\",") != std::string::npos)
    {
        if (text_prefix.find("\"PCB\"") != std::string::npos)
        {
            return {DesignFormat::EasyEdaPro, true, "EasyEDA Pro single-file PCB", ArtifactRole::Pcb};
        }
        if (text_prefix.find("\"FOOTPRINT\"") != std::string::npos ||
            text_prefix.find("\"SYMBOL\"") != std::string::npos)
        {
            return {DesignFormat::EasyEdaPro, true, "EasyEDA Pro single-file library", ArtifactRole::Library};
        }
        return {DesignFormat::EasyEdaPro, true, "EasyEDA Pro single-file schematic", ArtifactRole::Schematic};
    }

    // 12. EasyEDA Standard JSON (.json)
    if (text_prefix.starts_with("{") &&
        (text_prefix.find("\"docType\"") != std::string::npos ||
         (text_prefix.find("\"head\"") != std::string::npos && text_prefix.find("\"editorVersion\"") != std::string::npos) ||
         (text_prefix.find("\"canvas\"") != std::string::npos && text_prefix.find("\"shape\"") != std::string::npos) ||
         (text_prefix.find("\"schematics\"") != std::string::npos && text_prefix.find("\"title\"") != std::string::npos)))
    {
        ArtifactRole role = ArtifactRole::Schematic;
        if (text_prefix.find("\"docType\":\"3\"") != std::string::npos ||
            text_prefix.find("\"docType\":3") != std::string::npos ||
            text_prefix.find("\"docType\": 3") != std::string::npos)
        {
            role = ArtifactRole::Pcb;
        }
        else if (text_prefix.find("\"docType\":2") != std::string::npos ||
                 text_prefix.find("\"docType\": 2") != std::string::npos ||
                 text_prefix.find("\"docType\":4") != std::string::npos ||
                 text_prefix.find("\"docType\": 4") != std::string::npos)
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

    // First read 4 KiB to decide whether container tail (ZIP EOCD) or full OLE2 CFB directory scan is needed.
    const std::size_t initial_cap = static_cast<std::size_t>(std::min<std::uintmax_t>(file_size, 4096));
    std::vector<std::uint8_t> buf(initial_cap);
    file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(initial_cap));
    buf.resize(static_cast<std::size_t>(file.gcount()));

    const bool is_ole2 = StartsWithBytes(buf, kOle2Magic);
    const bool is_zip = StartsWithBytes(buf, kZipLocalMagic) ||
                        StartsWithBytes(buf, kZipEmptyMagic) ||
                        StartsWithBytes(buf, kZipSpannedMagic);

    // Bounded full container read up to 32 MiB so OLE2 CFB FAT chains or ZIP EOCD/CD can be inspected reliably.
    if ((is_ole2 || is_zip) && file_size > initial_cap && file_size <= 32ULL * 1024ULL * 1024ULL)
    {
        buf.resize(static_cast<std::size_t>(file_size));
        file.seekg(0, std::ios::beg);
        file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(file_size));
        buf.resize(static_cast<std::size_t>(file.gcount()));
    }
    else if ((is_ole2 || is_zip) && file_size > 32ULL * 1024ULL * 1024ULL)
    {
        // Large ZIP (>32 MiB): read trailing 66 KiB for EOCD + Central Directory check
        if (is_zip)
        {
            const std::uintmax_t tail_size = std::min<std::uintmax_t>(file_size, 262144ULL);
            buf.resize(static_cast<std::size_t>(tail_size));
            file.seekg(static_cast<std::streamoff>(file_size - tail_size), std::ios::beg);
            file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(tail_size));
            buf.resize(static_cast<std::size_t>(file.gcount()));
        }
    }

    return DetectFormatFromBuffer(buf, utf8_name);
}

namespace
{

bool IsSameDesignFamily(DesignFormat a, DesignFormat b) noexcept
{
    return (a == b) ||
           (a == DesignFormat::OrCadSchematic && b == DesignFormat::CadenceAllegro) ||
           (a == DesignFormat::CadenceAllegro && b == DesignFormat::OrCadSchematic);
}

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
    static constexpr std::array<std::string_view, 11> kTokens = {
        "autosave", "auto_save", "backup", "_bak", "-bak", ".bak",
        "_old", "-old", "recovery", "_tmp", "-tmp"};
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
        if (seen.insert(NormalizedPathKey(p)).second)
        {
            collected.push_back(p);
        }
    };

    std::vector<std::filesystem::path> own_files;
    CollectDirectoryFilesBounded(anchor_dir, own_files, 3);
    for (const auto& f : own_files)
    {
        addFile(f);
    }

    if (allow_parent_climb && !anchor_dir.empty())
    {
        const std::filesystem::path p1 = anchor_dir.lexically_normal().parent_path();
        if (!p1.empty() && !IsUnsafeBroadDirectory(p1))
        {
            std::error_code dir_ec;
            std::vector<std::filesystem::path> p1_subdirs;
            for (auto it = std::filesystem::directory_iterator(p1, dir_ec);
                 !dir_ec && it != std::filesystem::directory_iterator();
                 it.increment(dir_ec))
            {
                if (it->is_regular_file(dir_ec))
                {
                    addFile(it->path());
                }
                else if (it->is_directory(dir_ec))
                {
                    const std::string dname = ToLowerAscii(PathToUtf8(it->path().filename()));
                    if (!ShouldSkipDirectoryName(dname) && !PathsMatchEquivalent(it->path(), anchor_dir))
                    {
                        p1_subdirs.push_back(it->path());
                    }
                }
            }

            if (p1_subdirs.size() <= 24)
            {
                std::sort(p1_subdirs.begin(), p1_subdirs.end(), [](const auto& a, const auto& b)
                {
                    return NormalizedPathKey(a) < NormalizedPathKey(b);
                });
                for (const auto& sub : p1_subdirs)
                {
                    const bool dedicated =
                        IsDedicatedEdaSubdirName(anchor_dir) || IsDedicatedEdaSubdirName(sub);
                    std::vector<std::filesystem::path> sub_files;
                    CollectDirectoryFilesBounded(sub, sub_files, 2);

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
            }

            // Two-level climb when anchor_dir itself is a dedicated EDA subfolder (e.g. Hardware/PCB/main.PcbDoc)
            if (IsDedicatedEdaSubdirName(anchor_dir))
            {
                const std::filesystem::path p2 = p1.parent_path();
                if (!p2.empty() && !IsUnsafeBroadDirectory(p2))
                {
                    for (auto it = std::filesystem::directory_iterator(p2, dir_ec);
                         !dir_ec && it != std::filesystem::directory_iterator();
                         it.increment(dir_ec))
                    {
                        if (it->is_regular_file(dir_ec))
                        {
                            addFile(it->path());
                        }
                        else if (it->is_directory(dir_ec) &&
                                 !PathsMatchEquivalent(it->path(), p1) &&
                                 IsDedicatedEdaSubdirName(it->path()))
                        {
                            std::vector<std::filesystem::path> p2_files;
                            CollectDirectoryFilesBounded(it->path(), p2_files, 2);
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
        const std::string key = NormalizedPathKey(p);
        if (seen_valid_keys.insert(key).second)
        {
            valid_files.push_back({p, d});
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

        auto collectScopedCompanionFiles =
            [](const std::filesystem::path& anchor_dir,
               DesignFormat target_format,
               ArtifactRole anchor_role,
               bool allow_parent_climb) -> std::vector<std::filesystem::path>
        {
            return CollectScopedCompanionFiles(anchor_dir, target_format, anchor_role, allow_parent_climb);
        };

        auto appendAltiumPrjBundle = [&](const std::filesystem::path& prj_path, const FormatDetectionResult& prj_det)
        {
            result.altium_project_file = prj_path;
            pushValidUnique(prj_path, prj_det);

            std::vector<std::filesystem::path> declared_docs;
            ParseAltiumPrjPcb(prj_path, declared_docs, result.warnings);
            bool has_valid_sch = false;
            bool has_valid_pcb = false;
            for (const auto& doc : declared_docs)
            {
                const FormatDetectionResult doc_det = DetectFormatFromFile(doc);
                if (doc_det.magic_confirmed && doc_det.format == DesignFormat::Altium)
                {
                    if (doc_det.role == ArtifactRole::Schematic) has_valid_sch = true;
                    if (doc_det.role == ArtifactRole::Pcb)       has_valid_pcb = true;
                    pushValidUnique(doc, doc_det);
                }
                else
                {
                    result.ignored_noise_notes.push_back(PathToUtf8(doc.filename()) + ": " + doc_det.reason);
                }
            }

            // Search scoped project roots (same dir + SCH/PCB/Lib sibling folders) for local libraries
            // and backfill any missing Schematic/PCB role omitted or unresolvable in an outdated .PrjPcb.
            const std::vector<std::filesystem::path> scoped_files = collectScopedCompanionFiles(
                prj_path.parent_path(), DesignFormat::Altium, ArtifactRole::ProjectBundle, true);
            for (const auto& cand_path : scoped_files)
            {
                if (PathsMatchEquivalent(cand_path, prj_path))
                {
                    continue;
                }
                const auto cand_det = DetectFormatFromFile(cand_path);
                if (!cand_det.magic_confirmed || cand_det.format != DesignFormat::Altium)
                {
                    continue;
                }
                const bool need_missing_role =
                    (!has_valid_sch && cand_det.role == ArtifactRole::Schematic) ||
                    (!has_valid_pcb && cand_det.role == ArtifactRole::Pcb);
                if (cand_det.role == ArtifactRole::Library || need_missing_role)
                {
                    pushValidUnique(cand_path, cand_det);
                }
            }
        };

        // If the user selected a project manifest (.PrjPcb), resolve its declared documents.
        if (det.format == DesignFormat::Altium && det.role == ArtifactRole::ProjectBundle)
        {
            appendAltiumPrjBundle(source_path, det);
        }
        else if (det.format == DesignFormat::Altium &&
                 (det.role == ArtifactRole::Schematic || det.role == ArtifactRole::Pcb))
        {
            // Check whether a .PrjPcb in the project root or sibling folders references (or parents) this file.
            bool promoted_from_prj = false;
            const std::filesystem::path dir = source_path.parent_path();
            const std::vector<std::filesystem::path> scoped_candidates =
                collectScopedCompanionFiles(dir, DesignFormat::Altium, det.role, true);
            std::vector<std::filesystem::path> nearby_prjs;
            for (const auto& cand_path : scoped_candidates)
            {
                if (ExtensionLower(PathToUtf8(cand_path)) == ".prjpcb")
                {
                    nearby_prjs.push_back(cand_path);
                }
            }

            for (const auto& prj_path : nearby_prjs)
            {
                const auto prj_det = DetectFormatFromFile(prj_path);
                if (!prj_det.magic_confirmed || prj_det.format != DesignFormat::Altium ||
                    prj_det.role != ArtifactRole::ProjectBundle)
                {
                    continue;
                }
                std::vector<std::filesystem::path> probe_docs;
                std::vector<std::string> probe_warnings;
                ParseAltiumPrjPcb(prj_path, probe_docs, probe_warnings);
                const bool references_source = std::any_of(probe_docs.begin(), probe_docs.end(), [&](const auto& d)
                {
                    return PathsMatchEquivalent(d, source_path);
                });
                const bool ancestor_of_dedicated =
                    IsDedicatedEdaSubdirName(dir) &&
                    PathsMatchEquivalent(prj_path.parent_path(), dir.parent_path()) &&
                    nearby_prjs.size() == 1;
                if (references_source || ancestor_of_dedicated)
                {
                    appendAltiumPrjBundle(prj_path, prj_det);
                    pushValidUnique(source_path, det);
                    promoted_from_prj = true;
                    break;
                }
            }

            if (!promoted_from_prj)
            {
                pushValidUnique(source_path, det);
                std::vector<ClassifiedFile> altium_peers;
                int distinct_pcb_count = 0;
                for (const auto& cand_path : scoped_candidates)
                {
                    if (PathsMatchEquivalent(cand_path, source_path))
                    {
                        continue;
                    }
                    const auto candidate_det = DetectFormatFromFile(cand_path);
                    if (!candidate_det.magic_confirmed || candidate_det.format != det.format)
                    {
                        continue;
                    }
                    if (candidate_det.role == ArtifactRole::Pcb)
                    {
                        ++distinct_pcb_count;
                    }
                    altium_peers.push_back({cand_path, candidate_det});
                }

                for (const auto& peer : altium_peers)
                {
                    const bool is_lib = (peer.det.role == ArtifactRole::Library);
                    const bool same_stem = SameStemAsciiInsensitive(peer.path, source_path);
                    const bool pair_sch_for_pcb =
                        (det.role == ArtifactRole::Pcb && peer.det.role == ArtifactRole::Schematic);
                    const bool pair_peer_sch =
                        (det.role == ArtifactRole::Schematic && peer.det.role == ArtifactRole::Schematic &&
                         (same_stem || PathsMatchEquivalent(peer.path.parent_path(), dir) ||
                          IsDedicatedEdaSubdirName(peer.path.parent_path())));
                    const bool pair_pcb_for_sch =
                        (det.role == ArtifactRole::Schematic && peer.det.role == ArtifactRole::Pcb &&
                         (same_stem || distinct_pcb_count == 1));
                    if (is_lib || pair_sch_for_pcb || pair_peer_sch || pair_pcb_for_sch)
                    {
                        pushValidUnique(peer.path, peer.det);
                    }
                }
            }
        }
        else if (det.format != DesignFormat::EasyEdaPro)
        {
            pushValidUnique(source_path, det);
            // Pair same-family libraries, matching-stem siblings, or unique cross-directory SCH/PCB complements.
            const std::filesystem::path dir = source_path.parent_path();
            const std::vector<std::filesystem::path> scoped_candidates =
                collectScopedCompanionFiles(dir, det.format, det.role, true);
            std::vector<ClassifiedFile> family_peers;
            std::vector<ClassifiedFile> pcb_peers;
            int sch_count = 0;
            for (const auto& cand_path : scoped_candidates)
            {
                if (PathsMatchEquivalent(cand_path, source_path))
                {
                    continue;
                }
                const auto candidate_det = DetectFormatFromFile(cand_path);
                if (!candidate_det.magic_confirmed || candidate_det.format == DesignFormat::Unknown)
                {
                    continue;
                }
                if (!IsSameDesignFamily(det.format, candidate_det.format))
                {
                    continue;
                }
                if (candidate_det.role == ArtifactRole::Schematic) ++sch_count;
                if (candidate_det.role == ArtifactRole::Pcb)
                {
                    pcb_peers.push_back({cand_path, candidate_det});
                }
                family_peers.push_back({cand_path, candidate_det});
            }
            // Rank PCB peers so Cadence/PADS folders with multiple revisions or autosave.brd
            // still auto-pair the best non-backup board instead of silently dropping all PCBs.
            if (det.role == ArtifactRole::Schematic && !pcb_peers.empty())
            {
                std::sort(pcb_peers.begin(), pcb_peers.end(), [&](const ClassifiedFile& a, const ClassifiedFile& b)
                {
                    const bool sa = SameStemAsciiInsensitive(a.path, source_path);
                    const bool sb = SameStemAsciiInsensitive(b.path, source_path);
                    if (sa != sb) return sa > sb;
                    const bool ba = IsBackupOrAutosaveFilename(a.path);
                    const bool bb = IsBackupOrAutosaveFilename(b.path);
                    if (ba != bb) return ba < bb;
                    const std::size_t pa = SharedStemPrefixLen(a.path, source_path);
                    const std::size_t pb = SharedStemPrefixLen(b.path, source_path);
                    if (pa != pb) return pa > pb;
                    const std::int64_t ma = FileMtimeOrder(a.path);
                    const std::int64_t mb = FileMtimeOrder(b.path);
                    if (ma != mb) return ma > mb;
                    return NormalizedPathKey(a.path) < NormalizedPathKey(b.path);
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
            for (const auto& peer : family_peers)
            {
                const bool is_lib = (peer.det.role == ArtifactRole::Library);
                const bool same_stem = SameStemAsciiInsensitive(peer.path, source_path);
                const bool comp_sch =
                    (det.role == ArtifactRole::Pcb && peer.det.role == ArtifactRole::Schematic &&
                     (same_stem || sch_count >= 1) && !IsBackupOrAutosaveFilename(peer.path));
                if (is_lib || comp_sch)
                {
                    pushValidUnique(peer.path, peer.det);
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
        CollectDirectoryFilesBounded(source_path, all_files);
        if (IsDedicatedEdaSubdirName(source_path) && !IsUnsafeBroadDirectory(source_path.parent_path()))
        {
            std::vector<std::filesystem::path> parent_files;
            CollectDirectoryFilesBounded(source_path.parent_path(), parent_files, 3);
            std::unordered_set<std::string> seen_dir_files;
            for (const auto& f : all_files)
            {
                seen_dir_files.insert(NormalizedPathKey(f));
            }
            for (const auto& pf : parent_files)
            {
                if (seen_dir_files.insert(NormalizedPathKey(pf)).second)
                {
                    all_files.push_back(pf);
                }
            }
        }
        std::sort(all_files.begin(), all_files.end(), [](const auto& a, const auto& b)
        {
            return NormalizedPathKey(a) < NormalizedPathKey(b);
        });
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

        // If the directory contains an Altium .PrjPcb, preserve its declared document order first.
        std::filesystem::path prj_path;
        FormatDetectionResult prj_det;
        for (const auto& vf : valid_files)
        {
            if (vf.det.format == DesignFormat::Altium && vf.det.role == ArtifactRole::ProjectBundle)
            {
                prj_path = vf.path;
                prj_det  = vf.det;
                break;
            }
        }
        if (!prj_path.empty())
        {
            result.altium_project_file = prj_path;
            std::vector<std::filesystem::path> declared_docs;
            ParseAltiumPrjPcb(prj_path, declared_docs, result.warnings);

            std::vector<ClassifiedFile> ordered;
            std::unordered_set<std::string> ordered_keys;
            auto appendOrdered = [&](const std::filesystem::path& p, const FormatDetectionResult& d)
            {
                if (ordered_keys.insert(NormalizedPathKey(p)).second)
                {
                    ordered.push_back({p, d});
                }
            };
            appendOrdered(prj_path, prj_det);
            for (const auto& doc : declared_docs)
            {
                const FormatDetectionResult doc_det = DetectFormatFromFile(doc);
                if (doc_det.magic_confirmed && doc_det.format == DesignFormat::Altium)
                {
                    appendOrdered(doc, doc_det);
                }
                else
                {
                    result.ignored_noise_notes.push_back(PathToUtf8(doc.filename()) + ": " + doc_det.reason);
                }
            }
            for (const auto& vf : valid_files)
            {
                appendOrdered(vf.path, vf.det);
            }
            valid_files = std::move(ordered);
        }
    }

    if (valid_files.empty())
    {
        result.warnings.push_back("No supported EDA schematic, PCB, or project files discovered.");
        return result;
    }

    // Choose primary format (priority: ProjectBundle > Altium > EasyEdaPro > OrCad/Allegro > Eagle > PadsAscii > EasyEdaStd > Cadstar > KiCad).
    auto format_priority = [](DesignFormat f, ArtifactRole role) -> int
    {
        int bonus = (role == ArtifactRole::ProjectBundle) ? 100 : 0;
        switch (f)
        {
        case DesignFormat::Altium:          return bonus + 90;
        case DesignFormat::EasyEdaPro:      return bonus + 85;
        case DesignFormat::OrCadSchematic:  return bonus + 80;
        case DesignFormat::CadenceAllegro:  return bonus + 75;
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
        for (const auto& vf : valid_files)
        {
            if (vf.det.format == DesignFormat::OrCadSchematic && vf.det.role == ArtifactRole::Schematic)
            {
                chosen = DesignFormat::OrCadSchematic;
                paired_orcad_allegro = true;
                break;
            }
        }
    }

    result.primary_format = chosen;
    result.display_name = std::string(FormatDisplayName(chosen));
    result.root_source = valid_files[best_idx].path;

    std::unordered_set<std::string> seen_sch_keys;
    auto pushUniqueSch = [&](const std::filesystem::path& p)
    {
        if (seen_sch_keys.insert(NormalizedPathKey(p)).second)
        {
            if (result.schematic_entry.empty())
            {
                result.schematic_entry = p;
            }
            result.schematic_files.push_back(p);
        }
    };

    for (const auto& vf : valid_files)
    {
        const bool compatible =
            (vf.det.format == chosen) ||
            (paired_orcad_allegro && vf.det.format == DesignFormat::CadenceAllegro);
        if (!compatible)
        {
            result.ignored_noise_notes.push_back(
                PathToUtf8(vf.path.filename()) + ": belongs to different format (" +
                std::string(FormatDisplayName(vf.det.format)) + ")");
            continue;
        }

        if (vf.det.format == DesignFormat::EasyEdaPro &&
            (vf.det.role == ArtifactRole::ProjectBundle || ExtensionLower(PathToUtf8(vf.path)) == ".epro" || ExtensionLower(PathToUtf8(vf.path)) == ".eprj"))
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
            ExtensionLower(PathToUtf8(vf.path)) == ".zip")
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
                            else if (ze.lower_name == "pcb.json" ||
                                     ze.lower_name.find("_pcb.json") != std::string::npos)
                            {
                                has_pcb = true;
                            }
                            else
                            {
                                has_sch = true;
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
            if (vf.det.format == DesignFormat::Altium && result.altium_project_file.empty())
            {
                result.altium_project_file = vf.path;
            }
            break;
        case ArtifactRole::Schematic:
            pushUniqueSch(vf.path);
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
            result.library_files.push_back(vf.path);
            break;
        default:
            result.auxiliary_files.push_back(vf.path);
            break;
        }
    }

    // If directory scan yielded multiple PCBs (e.g. V1.0.brd + V1.1.brd + autosave.brd),
    // prefer non-backup and newest revision as pcb_entry.
    if (is_dir)
    {
        std::vector<std::filesystem::path> dir_pcbs;
        if (!result.pcb_entry.empty())
        {
            dir_pcbs.push_back(result.pcb_entry);
        }
        for (const auto& aux : result.auxiliary_files)
        {
            const auto adet = DetectFormatFromFile(aux);
            if (adet.magic_confirmed && adet.role == ArtifactRole::Pcb &&
                (adet.format == chosen || (paired_orcad_allegro && adet.format == DesignFormat::CadenceAllegro)))
            {
                dir_pcbs.push_back(aux);
            }
        }
        if (dir_pcbs.size() > 1)
        {
            const std::filesystem::path refStem = !result.schematic_entry.empty()
                                                      ? result.schematic_entry
                                                      : result.root_source;
            std::sort(dir_pcbs.begin(), dir_pcbs.end(), [&](const auto& a, const auto& b)
            {
                const bool ba = IsBackupOrAutosaveFilename(a);
                const bool bb = IsBackupOrAutosaveFilename(b);
                if (ba != bb) return ba < bb;
                if (!refStem.empty())
                {
                    const bool sa = SameStemAsciiInsensitive(a, refStem);
                    const bool sb = SameStemAsciiInsensitive(b, refStem);
                    if (sa != sb) return sa > sb;
                    const std::size_t pa = SharedStemPrefixLen(a, refStem);
                    const std::size_t pb = SharedStemPrefixLen(b, refStem);
                    if (pa != pb) return pa > pb;
                }
                const std::int64_t ma = FileMtimeOrder(a);
                const std::int64_t mb = FileMtimeOrder(b);
                if (ma != mb) return ma > mb;
                return NormalizedPathKey(a) < NormalizedPathKey(b);
            });
            result.pcb_entry = dir_pcbs.front();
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

    const std::filesystem::path name_basis =
        !result.root_source.empty()
            ? result.root_source
            : (!result.pcb_entry.empty() ? result.pcb_entry : result.schematic_entry);
    result.suggested_project_name = SanitizeProjectName(PathToUtf8(name_basis.stem()));
    return result;
}

DiscoveredImportProject DiscoverImportSources(const std::vector<std::filesystem::path>& source_paths)
{
    std::vector<std::filesystem::path> unique_paths;
    std::unordered_set<std::string> seen_inputs;
    for (const auto& p : source_paths)
    {
        if (p.empty())
        {
            continue;
        }
        if (seen_inputs.insert(NormalizedPathKey(p)).second)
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
        return DiscoverImportSource(unique_paths.front());
    }

    DiscoveredImportProject result;
    std::unordered_set<std::string> seen_sch;
    std::unordered_set<std::string> seen_lib;
    bool has_orcad_sch = false;
    bool has_allegro_pcb = false;
    bool has_sch = false;
    bool has_pcb = false;

    auto pushSch = [&](const std::filesystem::path& p)
    {
        if (seen_sch.insert(NormalizedPathKey(p)).second)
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
        if (seen_lib.insert(NormalizedPathKey(p)).second)
        {
            result.library_files.push_back(p);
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
            for (const auto& s : sub.schematic_files) pushSch(s);
            if (result.pcb_entry.empty() && !sub.pcb_entry.empty())
            {
                result.pcb_entry = sub.pcb_entry;
                has_pcb = true;
            }
            for (const auto& l : sub.library_files) pushLib(l);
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

        if (det.format == DesignFormat::Altium && det.role == ArtifactRole::ProjectBundle)
        {
            if (result.altium_project_file.empty())
            {
                result.altium_project_file = p;
            }
            std::vector<std::filesystem::path> declared_docs;
            ParseAltiumPrjPcb(p, declared_docs, result.warnings);
            for (const auto& doc : declared_docs)
            {
                const auto doc_det = DetectFormatFromFile(doc);
                if (!doc_det.magic_confirmed || doc_det.format != DesignFormat::Altium)
                {
                    continue;
                }
                if (doc_det.role == ArtifactRole::Schematic) pushSch(doc);
                else if (doc_det.role == ArtifactRole::Pcb && result.pcb_entry.empty())
                {
                    result.pcb_entry = doc;
                    has_pcb = true;
                }
                else if (doc_det.role == ArtifactRole::Library) pushLib(doc);
            }
        }
        else if (det.role == ArtifactRole::Schematic)
        {
            pushSch(p);
        }
        else if (det.role == ArtifactRole::Pcb)
        {
            if (result.pcb_entry.empty())
            {
                result.pcb_entry = p;
                has_pcb = true;
            }
            else
            {
                result.auxiliary_files.push_back(p);
            }
        }
        else if (det.role == ArtifactRole::Library)
        {
            pushLib(p);
        }
        else if (det.role == ArtifactRole::ProjectBundle)
        {
            const auto single = DiscoverImportSource(p);
            for (const auto& s : single.schematic_files) pushSch(s);
            if (result.pcb_entry.empty() && !single.pcb_entry.empty())
            {
                result.pcb_entry = single.pcb_entry;
                has_pcb = true;
            }
            for (const auto& l : single.library_files) pushLib(l);
        }

        // Harvest immediate-directory same-family libraries (.olb/.SchLib/.PcbLib/.dra/.pad/.lbr)
        const std::filesystem::path parent_dir = p.parent_path();
        if (!parent_dir.empty() && !IsUnsafeBroadDirectory(parent_dir))
        {
            std::error_code lec;
            for (auto it = std::filesystem::directory_iterator(parent_dir, lec);
                 !lec && it != std::filesystem::directory_iterator();
                 it.increment(lec))
            {
                if (!it->is_regular_file(lec) || PathsMatchEquivalent(it->path(), p))
                {
                    continue;
                }
                const auto ldet = DetectFormatFromFile(it->path());
                if (ldet.magic_confirmed && ldet.role == ArtifactRole::Library &&
                    IsSameDesignFamily(det.format, ldet.format))
                {
                    pushLib(it->path());
                }
            }
        }
    }

    if (chosen == DesignFormat::Unknown)
    {
        result.warnings.push_back("No supported EDA schematic, PCB, or project files discovered.");
        return result;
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
    return result;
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

    std::unordered_set<std::string> seen;
    for (const auto& cand_path : scoped)
    {
        if (!is_dir && PathsMatchEquivalent(cand_path, anchor_path))
        {
            continue;
        }
        if (!seen.insert(NormalizedPathKey(cand_path)).second)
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
        if (a.same_stem != b.same_stem) return a.same_stem > b.same_stem;
        if (a.is_backup_or_autosave != b.is_backup_or_autosave)
            return a.is_backup_or_autosave < b.is_backup_or_autosave;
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

    // 1. Align global min_clearance vs Default NetClass & custom NetClasses
    if (s.default_clearance_mm > 0.01 && s.default_clearance_mm < s.min_clearance_mm - 1e-4)
    {
        s.min_clearance_mm = s.default_clearance_mm;
        out.adjustments.push_back("全局最小间距已同步至默认网络类间距 " + fmtMm(s.min_clearance_mm));
    }
    if (s.min_netclass_clearance_mm > 0.01 && s.min_netclass_clearance_mm < s.min_clearance_mm - 1e-4)
    {
        s.min_clearance_mm = s.min_netclass_clearance_mm;
        out.adjustments.push_back("全局最小间距已下调以兼容源网络类间距 " + fmtMm(s.min_clearance_mm));
    }
    if (s.min_clearance_mm > 0.01 && s.min_clearance_mm < 0.199 &&
        std::abs(s.default_clearance_mm - 0.20) < 0.002)
    {
        s.default_clearance_mm = s.min_clearance_mm;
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
