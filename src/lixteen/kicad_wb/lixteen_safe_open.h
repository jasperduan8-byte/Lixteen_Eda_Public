#pragma once

// Guarded launchers for URLs / file paths that originate from untrusted data (LCSC responses,
// imported parts catalogs, AI output, third-party projects). Opening such values verbatim with
// wxLaunchDefaultBrowser / wxLaunchDefaultApplication would let a crafted record start arbitrary
// programs (file://, UNC \\host\x.exe, ms-* protocol handlers, .exe/.lnk/.bat files, ...).

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/string.h>
#include <wx/utils.h>

namespace lixteen::wb
{

inline std::string SafeOpenLowerAscii(std::string_view s)
{
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

/// True for absolute http(s) URLs without embedded whitespace / control characters.
inline bool IsSafeExternalWebUrl(std::string_view url)
{
    const std::string low = SafeOpenLowerAscii(url);
    if (!(low.rfind("https://", 0) == 0 || low.rfind("http://", 0) == 0))
    {
        return false;
    }
    return std::none_of(url.begin(), url.end(),
                        [](unsigned char c) { return c <= 0x20 || c == 0x7F || c == '"' || c == '\\'; });
}

/// Opens url in the browser only when it is a plain http(s) URL; returns false otherwise.
inline bool LaunchUntrustedWebUrl(std::string_view url)
{
    if (!IsSafeExternalWebUrl(url))
    {
        return false;
    }
    return wxLaunchDefaultBrowser(wxString::FromUTF8(url.data(), url.size()));
}

/// True for an existing local (non-UNC, non-device) document file with a viewer-type extension.
inline bool IsSafeLocalDocumentPath(std::string_view path_utf8)
{
    const wxString path = wxString::FromUTF8(path_utf8.data(), path_utf8.size());
    if (path.length() < 3 || path.StartsWith(wxS("\\\\")) || path.StartsWith(wxS("//")))
    {
        return false;  // UNC / device paths may execute remote binaries or leak NTLM hashes
    }
    wxFileName fn(path);
    if (!fn.IsAbsolute() || !fn.FileExists())
    {
        return false;
    }
    static const char* const kAllowedExt[] = {"pdf", "png", "jpg", "jpeg", "gif", "bmp", "webp",
                                              "svg", "txt", "md", "csv", "htm", "html"};
    const std::string ext = SafeOpenLowerAscii(fn.GetExt().ToStdString());
    return std::any_of(std::begin(kAllowedExt), std::end(kAllowedExt),
                       [&ext](const char* e) { return ext == e; });
}

/// Opens a local document only when IsSafeLocalDocumentPath holds; returns false otherwise.
inline bool LaunchUntrustedLocalDocument(std::string_view path_utf8)
{
    if (!IsSafeLocalDocumentPath(path_utf8))
    {
        return false;
    }
    return wxLaunchDefaultApplication(wxString::FromUTF8(path_utf8.data(), path_utf8.size()));
}

}  // namespace lixteen::wb
