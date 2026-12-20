#pragma once

#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace lixteen::util
{

inline std::string PathToUtf8(const std::filesystem::path& p)
{
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

inline std::filesystem::path PathFromUtf8(std::string_view utf8)
{
    const std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(u8);
}

inline bool IsUncOrDevicePath(const std::filesystem::path& p)
{
    const std::wstring w = p.wstring();
    auto isSep = [](wchar_t c) { return c == L'\\' || c == L'/'; };
    if (w.size() >= 2 && isSep(w[0]) && isSep(w[1]))
    {
        if (w.size() >= 7 && w[2] == L'?' && isSep(w[3]) &&
            std::iswalpha(w[4]) && w[5] == L':' && isSep(w[6]))
        {
            return false;
        }
        return true;
    }
    return false;
}

inline bool IsUncOrDevicePath(std::string_view raw_utf8)
{
    return IsUncOrDevicePath(PathFromUtf8(raw_utf8));
}

inline bool IsUncOrDevicePath(const std::string& raw_utf8)
{
    return IsUncOrDevicePath(std::string_view(raw_utf8));
}

inline bool IsUncOrDevicePath(const char* raw_utf8)
{
    return IsUncOrDevicePath(std::string_view(raw_utf8 ? raw_utf8 : ""));
}

inline std::wstring NormalizeDirComparisonKey(const std::filesystem::path& p)
{
    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(p, ec);
    if (ec)
    {
        norm = p.lexically_normal();
    }
    std::wstring s = norm.wstring();
    for (wchar_t& c : s)
    {
#ifdef _WIN32
        c = (c == L'/') ? L'\\' : static_cast<wchar_t>(std::towlower(c));
#else
        (void)c;
#endif
    }
#ifdef _WIN32
    if (s.size() >= 7 && s.compare(0, 4, L"\\\\?\\") == 0 && s[5] == L':')
    {
        s.erase(0, 4);
    }
    while (s.size() > 3 && s.back() == L'\\')
    {
        s.pop_back();
    }
#else
    while (s.size() > 1 && s.back() == L'/')
    {
        s.pop_back();
    }
#endif
    return s;
}

inline bool IsPathWithinDir(const std::filesystem::path& candidate, const std::filesystem::path& rootDir)
{
    if (candidate.empty() || rootDir.empty() || IsUncOrDevicePath(candidate) || IsUncOrDevicePath(rootDir))
    {
        return false;
    }
    const std::wstring candKey = NormalizeDirComparisonKey(candidate);
    const std::wstring rootKey = NormalizeDirComparisonKey(rootDir);
    if (rootKey.empty())
    {
        return false;
    }
    if (candKey == rootKey)
    {
        return true;
    }
#ifdef _WIN32
    const wchar_t sep = L'\\';
#else
    const wchar_t sep = L'/';
#endif
    return candKey.size() > rootKey.size() &&
           candKey.compare(0, rootKey.size(), rootKey) == 0 &&
           (rootKey.back() == sep || candKey[rootKey.size()] == sep);
}

inline std::string SanitizeSafeFileStem(std::string_view raw, std::string_view fallback = "item")
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char ch : raw)
    {
        if (ch < 0x20 || ch == 0x7F || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*')
        {
            out.push_back('_');
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    std::size_t pos = 0;
    while ((pos = out.find("..", pos)) != std::string::npos)
    {
        out.replace(pos, 2, "__");
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
    {
        out.pop_back();
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
    {
        out.erase(out.begin());
    }
    if (out.empty())
    {
        return std::string(fallback);
    }
    const std::size_t dotPos   = out.find('.');
    const std::string baseView = (dotPos == std::string::npos) ? out : out.substr(0, dotPos);
    std::string       upper;
    upper.reserve(baseView.size());
    for (unsigned char c : baseView)
    {
        upper.push_back(static_cast<char>(std::towupper(c)));
    }
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
        upper == "CLOCK$" ||
        (upper.size() == 4 &&
         (upper.rfind("COM", 0) == 0 || upper.rfind("LPT", 0) == 0) &&
         upper[3] >= '1' && upper[3] <= '9'))
    {
        out = "_" + out;
    }
    return out;
}

inline std::string TruncateUtf8Safe(std::string_view s, std::size_t max_bytes)
{
    if (s.size() <= max_bytes)
    {
        return std::string(s);
    }
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0U) == 0x80U)
    {
        --cut;
    }
    if (cut > 0)
    {
        // Ensure a trailing leading byte isn't left incomplete
        const unsigned char lead = static_cast<unsigned char>(s[cut - 1]);
        std::size_t         seqLen = 1;
        if ((lead & 0x80U) == 0) seqLen = 1;
        else if ((lead & 0xE0U) == 0xC0U) seqLen = 2;
        else if ((lead & 0xF0U) == 0xE0U) seqLen = 3;
        else if ((lead & 0xF8U) == 0xF0U) seqLen = 4;
        else
        {
            // Scan backwards to the start of the multi-byte sequence ending before cut
            std::size_t start = cut - 1;
            while (start > 0 && (static_cast<unsigned char>(s[start]) & 0xC0U) == 0x80U)
            {
                --start;
            }
            const unsigned char head = static_cast<unsigned char>(s[start]);
            std::size_t         need = 0;
            if ((head & 0xE0U) == 0xC0U) need = 2;
            else if ((head & 0xF0U) == 0xE0U) need = 3;
            else if ((head & 0xF8U) == 0xF0U) need = 4;
            if (need == 0 || start + need > cut)
            {
                cut = start;
            }
            seqLen = 1;
        }
        if (seqLen > 1 && cut - 1 + seqLen > max_bytes)
        {
            --cut;
        }
    }
    return std::string(s.substr(0, cut));
}

inline bool ReadTextFileUtf8(const std::filesystem::path& p,
                             std::string&                 out_text,
                             std::string*                 out_err = nullptr)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open())
    {
        if (out_err) *out_err = "无法读取文件: " + PathToUtf8(p);
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out_text = oss.str();
    return true;
}

inline bool WriteTextFileBinary(const std::filesystem::path& p,
                                std::string_view             text,
                                std::string*                 out_err = nullptr)
{
    std::error_code ec;
    if (p.has_parent_path())
    {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (out_err) *out_err = "无法写入文件: " + PathToUtf8(p);
        return false;
    }
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!ofs.good())
    {
        if (out_err) *out_err = "写入文件失败: " + PathToUtf8(p);
        return false;
    }
    return true;
}

}  // namespace lixteen::util
