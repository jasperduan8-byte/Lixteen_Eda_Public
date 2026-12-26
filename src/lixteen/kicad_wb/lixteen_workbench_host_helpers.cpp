#include <lixteen/import/import_folder.h>
#include "kicad_wb/lixteen_workbench_host_internal.h"
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#ifdef __WXMSW__
#ifdef _MSC_VER
#pragma comment(lib, "version.lib")
#pragma comment(lib, "ole32.lib")
#endif
#endif

namespace lixteen::wb::host_detail
{

FileDigest ComputeFileDigest(const std::filesystem::path& filePath)
{
    FileDigest res;
    std::error_code ec;
    res.size = std::filesystem::file_size(filePath, ec);
    if (ec)
    {
        return res;
    }

    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs)
    {
        return res;
    }

    std::uint64_t hash = 14695981039346656037ULL;
    auto mixBytes = [&hash](const char* data, std::streamsize count)
    {
        for (std::streamsize i = 0; i < count; ++i)
        {
            hash ^= static_cast<std::uint8_t>(data[i]);
            hash *= 1099511628211ULL;
        }
    };

    static constexpr std::uintmax_t kFullHashLimitBytes = 4ULL * 1024ULL * 1024ULL;
    static constexpr std::streamsize kSampleWindowBytes = 65536;

    if (res.size <= kFullHashLimitBytes)
    {
        char buf[8192];
        while (ifs.read(buf, sizeof(buf)) || ifs.gcount() > 0)
        {
            mixBytes(buf, ifs.gcount());
        }
    }
    else
    {
        const std::uint64_t sz64 = static_cast<std::uint64_t>(res.size);
        mixBytes(reinterpret_cast<const char*>(&sz64), static_cast<std::streamsize>(sizeof(sz64)));

        std::vector<char> sampleBuf(static_cast<std::size_t>(kSampleWindowBytes));
        const std::uintmax_t offsets[3] = {
            0,
            res.size / 2 - static_cast<std::uintmax_t>(kSampleWindowBytes / 2),
            res.size - static_cast<std::uintmax_t>(kSampleWindowBytes)
        };
        for (const std::uintmax_t off : offsets)
        {
            ifs.clear();
            ifs.seekg(static_cast<std::streamoff>(off), std::ios::beg);
            if (ifs.read(sampleBuf.data(), kSampleWindowBytes) || ifs.gcount() > 0)
            {
                mixBytes(sampleBuf.data(), ifs.gcount());
            }
        }
    }
    res.fnv1a = hash;
    return res;
}

std::map<std::string, FileDigest> SnapshotSourceDigests(const std::filesystem::path& sourcePath)
{
    return SnapshotSourceDigests(sourcePath, {});
}

std::map<std::string, FileDigest> SnapshotSourceDigests(const std::filesystem::path& sourcePath,
                                                        std::stop_token stop)
{
    std::map<std::string, FileDigest> snap;
    std::error_code ec;
    if (!std::filesystem::exists(sourcePath, ec) || ec)
    {
        return snap;
    }

    if (std::filesystem::is_regular_file(sourcePath, ec))
    {
        snap.emplace(PathToUtf8(sourcePath.lexically_normal()), ComputeFileDigest(sourcePath));
        return snap;
    }

    if (std::filesystem::is_directory(sourcePath, ec))
    {
        auto it = std::filesystem::recursive_directory_iterator(
            sourcePath, std::filesystem::directory_options::skip_permission_denied, ec);
        auto end = std::filesystem::recursive_directory_iterator();
        for (; !ec && it != end; it.increment(ec))
        {
            if (stop.stop_requested())
                return {};
            if (it->is_directory(ec))
            {
                std::string dirLower = PathToUtf8(it->path().filename());
                for (char& ch : dirLower)
                {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                if (it.depth() >= 3 ||
                    dirLower == ".git" || dirLower == ".svn" || dirLower == ".history" ||
                    dirLower == ".local" || dirLower == "node_modules" ||
                    dirLower == "__pycache__" || dirLower == "fp-info-cache" ||
                    lixteen::import::IsImportFolderName(dirLower) ||
                    (dirLower.size() >= 7 && dirLower.rfind(".pretty") == dirLower.size() - 7) ||
                    (dirLower.size() >= 9 && dirLower.rfind(".3dshapes") == dirLower.size() - 9))
                {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (it.depth() <= 3 && it->is_regular_file(ec))
            {
                snap.emplace(PathToUtf8(it->path().lexically_normal()), ComputeFileDigest(it->path()));
            }
        }
    }
    return snap;
}

std::string ReadWholeTextFile(const std::filesystem::path& filePath)
{
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs)
    {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void WriteWholeTextFile(const std::filesystem::path& filePath, std::string_view content)
{
    std::filesystem::create_directories(filePath.parent_path());
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
}

int CountFilesWithExtension(const std::filesystem::path& dir, std::string_view ext)
{
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec))
    {
        return 0;
    }
    int count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
    {
        if (entry.is_regular_file(ec) && entry.path().extension().string() == ext)
        {
            ++count;
        }
    }
    return count;
}

void RemoveDirCleanly(const std::filesystem::path& dir)
{
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec))
    {
        return;
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec))
    {
        std::filesystem::permissions(entry.path(),
                                     std::filesystem::perms::owner_write |
                                         std::filesystem::perms::group_write |
                                         std::filesystem::perms::others_write,
                                     std::filesystem::perm_options::add, ec);
    }
    std::filesystem::remove_all(dir, ec);
}

bool IsDescendantOf(wxWindow* candidate, wxWindow* ancestor)
{
    for (wxWindow* cur = candidate; cur != nullptr; cur = cur->GetParent())
    {
        if (cur == ancestor)
        {
            return true;
        }
    }
    return false;
}

std::filesystem::path FindMcpServerExePath()
{
    std::error_code ec;
    const std::filesystem::path selfExe = PathFromUtf8(SafeUtf8(wxStandardPaths::Get().GetExecutablePath()));
    const std::filesystem::path selfDir = selfExe.parent_path();
#ifdef _WIN32
    const std::filesystem::path binName = L"lixteen-mcp-server.exe";
#else
    const std::filesystem::path binName = "lixteen-mcp-server";
#endif

    const std::vector<std::filesystem::path> candidates = {
        selfDir / binName,
        selfDir.parent_path() / binName,
        selfDir.parent_path() / "lixteen" / binName,
        selfDir.parent_path().parent_path() / "lixteen-standalone" / binName,
    };

    for (const auto& c : candidates)
    {
        if (!c.empty() && std::filesystem::exists(c, ec))
        {
            return std::filesystem::weakly_canonical(c, ec);
        }
    }
    return candidates.empty() ? binName : candidates.front();
}

bool CaptureWindowToPng(wxWindow* aTopWnd, wxWindow* aTargetWnd, const std::filesystem::path& aOutPath)
{
    if (!aTargetWnd)
    {
        return false;
    }

    const wxSize targetSz = aTargetWnd->GetSize();
    if (targetSz.x <= 4 || targetSz.y <= 4)
    {
        return false;
    }

    wxImage finalImg;
#ifdef __WXMSW__
    auto extractNonBlackImage = [](HDC aRefDc, HBITMAP aBmp, int aBmpW, int aBmpH, int aCropX, int aCropY,
                                   int aCropW, int aCropH, wxImage& aOutImg) -> bool
    {
        if (!aRefDc || !aBmp || aBmpW <= 0 || aBmpH <= 0 || aCropW <= 4 || aCropH <= 4)
        {
            return false;
        }
        if (aCropX < 0 || aCropY < 0 || aCropX + aCropW > aBmpW || aCropY + aCropH > aBmpH)
        {
            return false;
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = aBmpW;
        bmi.bmiHeader.biHeight      = -aBmpH; // top-down DIB
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        std::vector<uint8_t> pixels(static_cast<size_t>(aBmpW) * static_cast<size_t>(aBmpH) * 4u, 0);
        const int scanLines = ::GetDIBits(
            aRefDc, aBmp, 0, static_cast<UINT>(aBmpH), pixels.data(), &bmi, DIB_RGB_COLORS);
        if (scanLines <= 0)
        {
            return false;
        }

        wxImage img(aCropW, aCropH, false);
        if (!img.IsOk())
        {
            return false;
        }

        unsigned char* dst = img.GetData();
        bool hasNonBlack   = false;
        for (int y = 0; y < aCropH; ++y)
        {
            const size_t srcRow = static_cast<size_t>(aCropY + y) * static_cast<size_t>(aBmpW);
            for (int x = 0; x < aCropW; ++x)
            {
                const size_t srcIdx = (srcRow + static_cast<size_t>(aCropX + x)) * 4u;
                const uint8_t b     = pixels[srcIdx + 0];
                const uint8_t g     = pixels[srcIdx + 1];
                const uint8_t r     = pixels[srcIdx + 2];
                const size_t dstIdx = (static_cast<size_t>(y) * static_cast<size_t>(aCropW) + static_cast<size_t>(x)) * 3u;
                dst[dstIdx + 0]     = r;
                dst[dstIdx + 1]     = g;
                dst[dstIdx + 2]     = b;
                if (r > 12 || g > 12 || b > 12)
                {
                    hasNonBlack = true;
                }
            }
        }

        if (!hasNonBlack)
        {
            return false;
        }

        aOutImg = img;
        return aOutImg.IsOk();
    };

    HWND topHwnd    = aTopWnd ? static_cast<HWND>(aTopWnd->GetHWND()) : nullptr;
    HWND targetHwnd = static_cast<HWND>(aTargetWnd->GetHWND());
    HDC  screenDc   = ::GetDC(nullptr);
    if (screenDc && targetHwnd)
    {
        RECT topRc{};
        RECT targetRc{};
        const bool haveTargetRc = (::GetWindowRect(targetHwnd, &targetRc) != FALSE);
        if (topHwnd && haveTargetRc && ::GetWindowRect(topHwnd, &topRc))
        {
            const int topW = topRc.right - topRc.left;
            const int topH = topRc.bottom - topRc.top;
            if (topW > 4 && topH > 4)
            {
                ::RedrawWindow(topHwnd, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
                HDC     memDc  = ::CreateCompatibleDC(screenDc);
                HBITMAP topBmp = ::CreateCompatibleBitmap(screenDc, topW, topH);
                if (memDc && topBmp)
                {
                    HGDIOBJ oldBmp = ::SelectObject(memDc, topBmp);
#ifndef PW_RENDERFULLCONTENT
                    constexpr UINT PW_RENDERFULLCONTENT = 0x00000002;
#endif
                    BOOL printed = ::PrintWindow(topHwnd, memDc, PW_RENDERFULLCONTENT);
                    if (!printed)
                    {
                        printed = ::PrintWindow(topHwnd, memDc, 0);
                    }
                    ::SelectObject(memDc, oldBmp);

                    if (printed)
                    {
                        const int relX  = std::max(0, static_cast<int>(targetRc.left - topRc.left));
                        const int relY  = std::max(0, static_cast<int>(targetRc.top - topRc.top));
                        const int cropW = std::min(topW - relX, static_cast<int>(targetRc.right - targetRc.left));
                        const int cropH = std::min(topH - relY, static_cast<int>(targetRc.bottom - targetRc.top));
                        extractNonBlackImage(screenDc, topBmp, topW, topH, relX, relY, cropW, cropH, finalImg);
                    }
                }
                if (topBmp)
                {
                    ::DeleteObject(topBmp);
                }
                if (memDc)
                {
                    ::DeleteDC(memDc);
                }
            }
        }

        // Fallback: bring frame to top, synchronously repaint, and BitBlt visible desktop region
        if (!finalImg.IsOk() && haveTargetRc)
        {
            if (topHwnd)
            {
                ::SetWindowPos(topHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
                ::RedrawWindow(topHwnd, nullptr, nullptr,
                               RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            }
            if (::GetWindowRect(targetHwnd, &targetRc))
            {
                const int cropW = targetRc.right - targetRc.left;
                const int cropH = targetRc.bottom - targetRc.top;
                if (cropW > 4 && cropH > 4)
                {
                    HDC     cropDc  = ::CreateCompatibleDC(screenDc);
                    HBITMAP cropBmp = ::CreateCompatibleBitmap(screenDc, cropW, cropH);
                    if (cropDc && cropBmp)
                    {
                        HGDIOBJ oldBmp = ::SelectObject(cropDc, cropBmp);
                        const BOOL blitted =
                            ::BitBlt(cropDc, 0, 0, cropW, cropH, screenDc, targetRc.left, targetRc.top, SRCCOPY);
                        ::SelectObject(cropDc, oldBmp);
                        if (blitted)
                        {
                            extractNonBlackImage(screenDc, cropBmp, cropW, cropH, 0, 0, cropW, cropH, finalImg);
                        }
                    }
                    if (cropBmp)
                    {
                        ::DeleteObject(cropBmp);
                    }
                    if (cropDc)
                    {
                        ::DeleteDC(cropDc);
                    }
                }
            }
        }
    }
    if (screenDc)
    {
        ::ReleaseDC(nullptr, screenDc);
    }
#endif
    if (!finalImg.IsOk())
    {
        wxBitmap fallbackBmp(targetSz.x, targetSz.y, 24);
        if (fallbackBmp.IsOk())
        {
            wxWindowDC srcDc(aTargetWnd);
            wxMemoryDC memDc(fallbackBmp);
            if (memDc.Blit(0, 0, targetSz.x, targetSz.y, &srcDc, 0, 0))
            {
                memDc.SelectObject(wxNullBitmap);
                finalImg = fallbackBmp.ConvertToImage();
            }
            else
            {
                memDc.SelectObject(wxNullBitmap);
            }
        }
    }

    if (!finalImg.IsOk())
    {
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(aOutPath.parent_path(), ec);
    return finalImg.SaveFile(PathToWx(aOutPath), wxBITMAP_TYPE_PNG);
}

bool BuildSynthSpecFromDbFootprint(const lixteen::library::FootprintRecord& aRec,
                                     const std::string& aItemName,
                                     int aHintPinCount,
                                     lixteen::agent::SynthFootprintSpec& aOutSpec)
{
    aOutSpec = lixteen::agent::SynthFootprintSpec{};
    if (lixteen::agent::TryInferFootprintSpecFromName(aItemName, aOutSpec) ||
        lixteen::agent::TryInferFootprintSpecFromName(aRec.footprint_id, aOutSpec))
    {
        aOutSpec.name = aItemName;
        if (aOutSpec.pin_count <= 0)
        {
            aOutSpec.pin_count = aRec.pin_count > 0 ? aRec.pin_count : aHintPinCount;
        }
        if (aRec.pitch_mm > 0.05 && aOutSpec.pitch_mm <= 0.05)
        {
            aOutSpec.pitch_mm = aRec.pitch_mm;
        }
        return true;
    }

    if (aRec.source_kind == "project" && !aRec.disk_mod_path.empty())
    {
        return false;
    }

    aOutSpec.name = aItemName;
    if (aRec.mount_type == "THT")
    {
        aOutSpec.package_type = "pin_header_1xN";
    }
    else if (aRec.package_family == "qfn_qfp")
    {
        aOutSpec.package_type = (aRec.pin_count >= 32 && aRec.pitch_mm >= 0.7) ? "lqfp" : "qfn";
    }
    else if (aRec.package_family == "soic_tssop")
    {
        aOutSpec.package_type = (aRec.pitch_mm > 0.1 && aRec.pitch_mm <= 0.7) ? "tssop" : "soic";
    }
    else if (aRec.package_family == "sot_sod")
    {
        aOutSpec.package_type = (aRec.pin_count <= 2) ? "sod123"
                              : (aRec.pin_count >= 6 ? "sot23_6"
                              : (aRec.pin_count == 5 ? "sot23_5" : "sot23_3"));
    }
    else if (aRec.package_family == "chip")
    {
        aOutSpec.package_type = "chip_0603";
    }
    else
    {
        aOutSpec.package_type = "soic";
    }
    aOutSpec.pin_count      = aRec.pin_count > 0 ? aRec.pin_count : (aHintPinCount > 0 ? aHintPinCount : 8);
    aOutSpec.pitch_mm       = aRec.pitch_mm > 0.05 ? aRec.pitch_mm : 1.27;
    aOutSpec.body_width_mm  = aRec.body_w_mm;
    aOutSpec.body_height_mm = aRec.body_h_mm;
    return true;
}

nlohmann::json ParsePaneLayoutsObject(const std::string& aJsonStr)
{
    if (aJsonStr.empty())
    {
        return nlohmann::json::object();
    }
    nlohmann::json parsed = nlohmann::json::parse(aJsonStr, nullptr, false);
    if (parsed.is_object())
    {
        return parsed;
    }
    return nlohmann::json::object();
}

ResolvedAuiPane ResolveWorkbenchAuiPane(LIXTEEN_WORKBENCH_HOST* aHost, const std::string& aPaneKey)
{
    ResolvedAuiPane out;
    if (!aHost || !aHost->ManagerFrame())
    {
        return out;
    }

    auto resolveManager = [&](const char* aWxName, int aLayer)
    {
        out.aui          = &aHost->ManagerFrame()->GetAuiManager();
        out.hostWin      = aHost->ManagerFrame();
        out.storageKey   = aPaneKey;
        out.paneName     = wxString::FromUTF8(aWxName);
        out.defaultLayer = aLayer;
    };

    if (aPaneKey == "ProjectTree" || aPaneKey == "LixteenCheckInspectorPane" ||
        aPaneKey == "LixteenGlobalNetPane")
        resolveManager("ProjectTree", 1);
    else if (aPaneKey == "LocalHistory")
        resolveManager("LocalHistory", 1);
    else if (aPaneKey == "LixteenMessagesPane")
        resolveManager("LixteenMessagesPane", 1);
    else if (aPaneKey == "LixteenAgentPane")
        resolveManager("LixteenAgentPane", 1);
    else if (aPaneKey == "ActiveProperties")
    {
        KIWAY_PLAYER* pl = aHost->ActivePlayer();
        if (!pl)
        {
            pl = aHost->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false);
            if (!pl)
                pl = aHost->ManagerFrame()->Kiway().Player(FRAME_SCH, false);
        }
        if (pl)
        {
            out.aui          = &pl->GetAuiManager();
            out.hostWin      = pl;
            out.storageKey   = (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:Properties" : "sch:Properties";
            out.paneName     = EDA_DRAW_FRAME::PropertiesPaneName();
            out.defaultLayer = 4;
        }
    }
    else if (aPaneKey == "ActiveLayers" || aPaneKey == "pcb:LayersManager")
    {
        if (KIWAY_PLAYER* pcbPl = aHost->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            out.aui          = &pcbPl->GetAuiManager();
            out.hostWin      = pcbPl;
            out.storageKey   = "pcb:LayersManager";
            out.paneName     = wxS("LayersManager");
            out.defaultLayer = 4;
        }
    }
    else if (aPaneKey == "ActiveSelectionFilter")
    {
        KIWAY_PLAYER* pl = aHost->ActivePlayer();
        if (!pl)
            pl = aHost->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false);
        if (pl)
        {
            out.aui          = &pl->GetAuiManager();
            out.hostWin      = pl;
            out.storageKey   = (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:SelectionFilter"
                                                                        : "sch:SelectionFilter";
            out.paneName     = wxS("SelectionFilter");
            out.defaultLayer = 4;
        }
    }
    else if (aPaneKey.rfind("pcb:", 0) == 0)
    {
        if (KIWAY_PLAYER* pcbPl = aHost->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            const std::string sub = aPaneKey.substr(4);
            out.aui               = &pcbPl->GetAuiManager();
            out.hostWin           = pcbPl;
            out.storageKey        = aPaneKey;
            out.paneName          = (sub == "Properties") ? EDA_DRAW_FRAME::PropertiesPaneName()
                                                          : wxString::FromUTF8(sub);
            out.defaultLayer      = 4;
        }
    }
    else if (aPaneKey.rfind("sch:", 0) == 0)
    {
        if (KIWAY_PLAYER* schPl = aHost->ManagerFrame()->Kiway().Player(FRAME_SCH, false))
        {
            const std::string sub = aPaneKey.substr(4);
            out.aui               = &schPl->GetAuiManager();
            out.hostWin           = schPl;
            out.storageKey        = aPaneKey;
            out.paneName          = (sub == "Properties") ? EDA_DRAW_FRAME::PropertiesPaneName()
                                                          : wxString::FromUTF8(sub);
            out.defaultLayer      = 4;
        }
    }

    return out;
}

std::string NormalizeWorkspacePathKey(const std::filesystem::path& aPath)
{
    std::error_code ec;
    std::filesystem::path norm = aPath;
    if (!norm.empty())
    {
        const std::filesystem::path absPath = std::filesystem::absolute(norm, ec);
        if (!ec)
        {
            norm = absPath.lexically_normal();
        }
        else
        {
            norm = norm.lexically_normal();
        }
    }
    std::string s = PathToUtf8(norm);
    for (char& ch : s)
    {
        if (ch == '/')
        {
            ch = '\\';
        }
        else if (ch >= 'A' && ch <= 'Z')
        {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    while (s.size() > 3 && s.back() == '\\')
    {
        s.pop_back();
    }
    return s;
}

void CollectLegacyControlsInSubtree(wxWindow* aRoot,
                                    const char* aRootName,
                                    std::vector<std::string>& aOutFound)
{
    if (!aRoot)
    {
        return;
    }
    for (wxWindowList::compatibility_iterator node = aRoot->GetChildren().GetFirst();
         node;
         node = node->GetNext())
    {
        wxWindow* child = node->GetData();
        if (!child)
        {
            continue;
        }
        if (child->IsKindOf(wxCLASSINFO(wxButton)))
        {
            aOutFound.push_back(std::string(aRootName) + ":wxButton:" + SafeUtf8(child->GetLabel()));
        }
        else if (child->IsKindOf(wxCLASSINFO(wxCheckBox)))
        {
            aOutFound.push_back(std::string(aRootName) + ":wxCheckBox:" + SafeUtf8(child->GetLabel()));
        }
        else if (child->IsKindOf(wxCLASSINFO(wxChoice)))
        {
            aOutFound.push_back(std::string(aRootName) + ":wxChoice");
        }
        else if (child->IsKindOf(wxCLASSINFO(wxRadioBox)))
        {
            aOutFound.push_back(std::string(aRootName) + ":wxRadioBox");
        }
        CollectLegacyControlsInSubtree(child, aRootName, aOutFound);
    }
}

unsigned int SanitizeSmoothAuiFlags(unsigned int aFlags)
{
    aFlags &= ~(wxAUI_MGR_RECTANGLE_HINT | wxAUI_MGR_VENETIAN_BLINDS_HINT);
    aFlags |= (wxAUI_MGR_ALLOW_FLOATING | wxAUI_MGR_TRANSPARENT_HINT |
               wxAUI_MGR_ALLOW_ACTIVE_PANE | wxAUI_MGR_LIVE_RESIZE);
    return aFlags;
}

void ApplyWorkbenchAuiDockTheme(wxAuiManager& aAui, bool aDark)
{
    if (auto* lixArt = dynamic_cast<lixteen::wb::LixteenAuiDockArt*>(aAui.GetArtProvider()))
    {
        lixArt->ApplyTheme(aDark);
    }
    else
    {
        aAui.SetArtProvider(new lixteen::wb::LixteenAuiDockArt(aDark));
    }
    aAui.Update();
}

void StripNotebookBordersAndSyncTheme(wxAuiNotebook* aNotebook, bool aDark)
{
    if (!aNotebook)
    {
        return;
    }
    wxAuiManager& nbAui = const_cast<wxAuiManager&>(aNotebook->GetAuiManager());
    if (auto* lixArt = dynamic_cast<lixteen::wb::LixteenAuiDockArt*>(nbAui.GetArtProvider()))
    {
        lixArt->ApplyTheme(aDark);
    }
    else
    {
        nbAui.SetArtProvider(new lixteen::wb::LixteenAuiDockArt(aDark));
    }
    if (wxAuiDockArt* art = nbAui.GetArtProvider())
    {
        art->SetMetric(wxAUI_DOCKART_PANE_BORDER_SIZE, 0);
        art->SetMetric(wxAUI_DOCKART_SASH_SIZE, 0);
    }
    for (size_t i = 0; i < nbAui.GetAllPanes().GetCount(); ++i)
    {
        nbAui.GetAllPanes().Item(i).PaneBorder(false);
    }
    nbAui.Update();
}

void SyncAllFloatingFramesChrome(LIXTEEN_WORKBENCH_HOST* aHost, bool aDark)
{
    if (!aHost || !aHost->ManagerFrame())
    {
        return;
    }
    (void)aDark;
    auto syncMgr = [aHost](wxAuiManager& aMgr)
    {
        for (size_t i = 0; i < aMgr.GetAllPanes().GetCount(); ++i)
        {
            wxAuiPaneInfo& p = aMgr.GetAllPanes().Item(i);
            if (p.IsFloating() && p.frame)
            {
                LixteenApplyWindowChromeTheme(p.frame);
                LixteenSyncMswControlSubtree(p.frame);
                aHost->RegisterFloatingFrameDpiHook(p.frame);
            }
        }
    };
    syncMgr(aHost->ManagerFrame()->GetAuiManager());
    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
    {
        if (KIWAY_PLAYER* pl = aHost->ManagerFrame()->Kiway().Player(ft, false))
        {
            syncMgr(pl->GetAuiManager());
        }
    }
}

void StyleStatusBarMac(wxStatusBar* aSb, const lixteen::wb::MacThemePalette& aPal)
{
    if (!aSb)
    {
        return;
    }
    aSb->SetBackgroundColour(aPal.chromeBg);
    aSb->SetForegroundColour(aPal.textPrimary);
    for (wxWindowList::compatibility_iterator node = aSb->GetChildren().GetFirst();
         node;
         node = node->GetNext())
    {
        if (wxWindow* ch = node->GetData())
        {
            if (wxDynamicCast(ch, wxStaticText))
            {
                ch->SetBackgroundColour(aPal.chromeBg);
                ch->SetForegroundColour(aPal.textPrimary);
                ch->Refresh();
            }
        }
    }
    aSb->Refresh();
}

bool DispatchToolbarActionWithoutCursorPrime(TOOL_MANAGER* aTm, const std::string& aActionName)
{
    if (!aTm || aActionName.empty())
    {
        return false;
    }

    // Match KiCad's native ACTION_TOOLBAR / ACTION_MENU dispatch: strip stale cursor coordinates
    // (SetHasPosition(false)) so interactive drawing/dimension/measure tools wait for the user's
    // first click on canvas instead of auto-priming point 1 under the top toolbar!
    if (ACTION_MANAGER* am = aTm->GetActionManager())
    {
        if (TOOL_ACTION* act = am->FindAction(aActionName))
        {
            TOOL_EVENT evt = act->MakeEvent();
            evt.SetHasPosition(false);
            aTm->ProcessEvent(evt);
            if (TOOLS_HOLDER* holder = aTm->GetToolHolder())
            {
                holder->RefreshCanvas();
            }
            return true;
        }
    }

    return aTm->RunAction(aActionName);
}

bool ApplySavedEntryToAuiPane(wxAuiPaneInfo& aPane, const nlohmann::json& aEntry)
{
    if (!aPane.IsOk() || !aEntry.is_object())
    {
        return false;
    }

    const bool isLeftCore = (aPane.name == wxS("ProjectTree"));
    aPane.Movable(true)
        .Floatable(!isLeftCore)
        .LeftDockable(isLeftCore)
        .RightDockable(!isLeftCore)
        .BottomDockable(false)
        .TopDockable(false)
        .CloseButton(true);

    const std::string dir = aEntry.value("dir", std::string());
    const int layer       = aEntry.value("layer", aPane.dock_layer);
    const int pos         = aEntry.value("pos", aPane.dock_pos);
    const int row         = aEntry.value("row", aPane.dock_row);
    const int prop        = aEntry.value("proportion", aPane.dock_proportion);
    const int fx          = aEntry.value("float_x", -1);
    const int fy          = aEntry.value("float_y", -1);
    const int fw          = aEntry.value("float_w", -1);
    const int fh          = aEntry.value("float_h", -1);
    const int bw          = aEntry.value("best_w", aPane.best_size.x);
    const int bh          = aEntry.value("best_h", aPane.best_size.y);

    if (fw > 100 && fh > 100)
    {
        aPane.FloatingSize(fw, fh);
    }
    if (fx >= -200 && fy >= -200)
    {
        aPane.FloatingPosition(fx, fy);
    }

    if (dir == "floating" && !isLeftCore)
    {
        aPane.Float();
    }
    else if (isLeftCore)
    {
        aPane.Dock().Left().Layer(1).Row(0).Position(0);
    }
    else
    {
        // Right stacked dock (legacy "bottom" or "left" non-core entries migrate cleanly)
        aPane.Dock().Right().Layer(layer).Row(row).Position(pos);
    }

    if (bw >= -1 && bh >= -1 && (bw > 0 || bh > 0))
    {
        aPane.BestSize(bw, bh);
    }
    if (prop > 0)
    {
        aPane.dock_proportion = prop;
    }
    if (aEntry.contains("shown") && aEntry["shown"].is_boolean())
    {
        aPane.Show(aEntry["shown"].get<bool>());
    }
    return true;
}

}  // namespace lixteen::wb::host_detail
