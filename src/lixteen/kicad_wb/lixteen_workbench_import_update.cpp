#include <lixteen/import/import_folder.h>
#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_help_center_dialog.h"
#include "kicad_id.h"
#include <lixteen_vector_icons.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <file_history.h>
#include <widgets/app_progress_dialog.h>
#include <wx/evtloop.h>
#include <wildcards_and_files_ext.h>
#include <future>
#include <thread>
#ifndef __WXMSW__
#include <unistd.h>
#endif

using namespace lixteen::wb::host_detail;

namespace
{

SCH_IO_MGR::SCH_FILE_T MapSchImportPlugin(lixteen::import::DesignFormat fmt)
{
    switch (fmt)
    {
    case lixteen::import::DesignFormat::Altium:          return SCH_IO_MGR::SCH_ALTIUM;
    case lixteen::import::DesignFormat::OrCadSchematic:  return SCH_IO_MGR::SCH_ORCAD;
    case lixteen::import::DesignFormat::EasyEdaPro:      return SCH_IO_MGR::SCH_EASYEDAPRO;
    case lixteen::import::DesignFormat::EasyEdaStandard: return SCH_IO_MGR::SCH_EASYEDA;
    case lixteen::import::DesignFormat::PadsAscii:       return SCH_IO_MGR::SCH_PADS;
    case lixteen::import::DesignFormat::PadsBinary:      return SCH_IO_MGR::SCH_PADS;
    case lixteen::import::DesignFormat::EagleXml:        return SCH_IO_MGR::SCH_EAGLE;
    case lixteen::import::DesignFormat::CadstarArchive:  return SCH_IO_MGR::SCH_CADSTAR_ARCHIVE;
    default:                                             return SCH_IO_MGR::SCH_FILE_UNKNOWN;
    }
}

PCB_IO_MGR::PCB_FILE_T MapPcbImportPlugin(
    lixteen::import::DesignFormat fmt,
    const std::filesystem::path& pcbPath = {})
{
    if (fmt == lixteen::import::DesignFormat::Altium && !pcbPath.empty())
    {
        std::string ext = PathToUtf8(pcbPath.extension());
        for (char& ch : ext)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (ext == ".cspcbdoc")
        {
            return PCB_IO_MGR::ALTIUM_CIRCUIT_STUDIO;
        }
        if (ext == ".cmpcbdoc")
        {
            return PCB_IO_MGR::ALTIUM_CIRCUIT_MAKER;
        }
        if (ext == ".swpcbdoc")
        {
            return PCB_IO_MGR::SOLIDWORKS_PCB;
        }
    }

    switch (fmt)
    {
    case lixteen::import::DesignFormat::Altium:          return PCB_IO_MGR::ALTIUM_DESIGNER;
    case lixteen::import::DesignFormat::CadenceAllegro:  return PCB_IO_MGR::ALLEGRO;
    case lixteen::import::DesignFormat::EasyEdaPro:      return PCB_IO_MGR::EASYEDAPRO;
    case lixteen::import::DesignFormat::EasyEdaStandard: return PCB_IO_MGR::EASYEDA;
    case lixteen::import::DesignFormat::PadsAscii:       return PCB_IO_MGR::PADS;
    case lixteen::import::DesignFormat::PadsBinary:      return PCB_IO_MGR::PADS_BINARY;
    case lixteen::import::DesignFormat::EagleXml:        return PCB_IO_MGR::EAGLE;
    case lixteen::import::DesignFormat::CadstarArchive:  return PCB_IO_MGR::CADSTAR_PCB_ARCHIVE;
    default:                                             return PCB_IO_MGR::PCB_FILE_UNKNOWN;
    }
}

std::filesystem::path NormalizeCleanDir(const std::filesystem::path& aDir)
{
    std::error_code ec;
    std::filesystem::path absDir = aDir.empty() ? std::filesystem::path{} : std::filesystem::absolute(aDir, ec);
    if (ec || absDir.empty())
    {
        absDir = aDir;
    }
    absDir = absDir.lexically_normal();
    if (absDir.has_relative_path() && absDir.filename().empty())
    {
        absDir = absDir.parent_path();
    }
    return absDir;
}

bool IsUnsafeTargetAnchorRoot(const std::filesystem::path& aDir)
{
    const std::filesystem::path norm = NormalizeCleanDir(aDir);
    if (norm.empty() || norm == norm.root_path() || norm.parent_path() == norm || !norm.has_relative_path())
    {
        return true;
    }
    std::error_code ec;
    const std::filesystem::path sysTmp = NormalizeCleanDir(std::filesystem::temp_directory_path(ec));
    if (!ec && !sysTmp.empty() && NormalizeWorkspacePathKey(norm) == NormalizeWorkspacePathKey(sysTmp))
    {
        return true;
    }
    std::string leaf = PathToUtf8(norm.filename());
    for (char& ch : leaf)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    const std::filesystem::path parent = NormalizeCleanDir(norm.parent_path());
    std::string parentLeaf = PathToUtf8(parent.filename());
    for (char& ch : parentLeaf)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (leaf == "users" || parentLeaf == "users" || leaf == "windows" || leaf == "appdata" ||
        leaf == "program files" || leaf == "program files (x86)" || leaf == "programdata")
    {
        return true;
    }
    const bool parentIsRoot = (parent == parent.root_path() || parent.parent_path() == parent);
    if (parentIsRoot &&
        (leaf == "applications" || leaf == "system" || leaf == "library" ||
         leaf == "volumes" || leaf == "usr" || leaf == "private" || leaf == "home"))
    {
        return true;
    }
    return false;
}

bool IsDedicatedRoleSubfolderLeaf(const std::filesystem::path& aDir)
{
    std::string leaf = PathToUtf8(NormalizeCleanDir(aDir).filename());
    for (char& ch : leaf)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (leaf.empty())
    {
        return false;
    }
    std::vector<std::string> tokens;
    std::string cur;
    for (unsigned char c : leaf)
    {
        if (c >= 'a' && c <= 'z')
        {
            cur.push_back(static_cast<char>(c));
        }
        else if (!cur.empty())
        {
            tokens.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(std::move(cur));
    }
    for (const auto& t : tokens)
    {
        if (t == "sch" || t == "schdoc" || t == "schematic" || t == "schematics" ||
            t == "pcb" || t == "pcbdoc" || t == "layout" ||
            t == "prj" || t == "proj" || t == "project" || t == "prjpcb" ||
            t == "orcad" || t == "allegro" || t == "capture" || t == "dsn")
        {
            return true;
        }
    }
    return leaf.find("\xE5\x8E\x9F\xE7\x90\x86\xE5\x9B\xBE") != std::string::npos ||  // 原理图
           leaf.find("\xE5\xB7\xA5\xE7\xA8\x8B") != std::string::npos;                // 工程
}

std::filesystem::path ComputeCommonAncestorDir(const std::vector<std::filesystem::path>& aDirs)
{
    std::vector<std::vector<std::filesystem::path>> splitDirs;
    std::string commonRootKey;

    for (const auto& rawDir : aDirs)
    {
        const std::filesystem::path norm = NormalizeCleanDir(rawDir);
        if (norm.empty())
        {
            continue;
        }
        std::string rootKey = PathToUtf8(norm.root_path());
        for (char& ch : rootKey)
        {
            if (ch == '/') ch = '\\';
            else ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (splitDirs.empty())
        {
            commonRootKey = rootKey;
        }
        else if (rootKey != commonRootKey)
        {
            return {};
        }

        std::vector<std::filesystem::path> parts;
        for (const auto& comp : norm)
        {
            parts.push_back(comp);
        }
        if (!parts.empty())
        {
            splitDirs.push_back(std::move(parts));
        }
    }

    if (splitDirs.empty())
    {
        return {};
    }

    std::size_t sharedCount = splitDirs.front().size();
    for (std::size_t i = 1; i < splitDirs.size(); ++i)
    {
        sharedCount = std::min(sharedCount, splitDirs[i].size());
        std::size_t k = 0;
        while (k < sharedCount)
        {
            std::string a = PathToUtf8(splitDirs[0][k]);
            std::string b = PathToUtf8(splitDirs[i][k]);
            for (char& ch : a) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            for (char& ch : b) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (a != b)
            {
                break;
            }
            ++k;
        }
        sharedCount = k;
    }

    std::filesystem::path out;
    for (std::size_t k = 0; k < sharedCount; ++k)
    {
        out /= splitDirs.front()[k];
    }
    return NormalizeCleanDir(out);
}

std::filesystem::path ResolveImportProjectRootDir(
    const std::filesystem::path& primaryInput,
    const std::filesystem::path& anchorSource,
    const lixteen::import::DiscoveredImportProject& disc,
    bool includeLibraries = false)
{
    std::error_code ec;
    const std::filesystem::path fallbackBase =
        (!primaryInput.empty() && std::filesystem::is_directory(primaryInput, ec))
            ? NormalizeCleanDir(primaryInput)
            : NormalizeCleanDir(anchorSource.parent_path());

    std::vector<std::filesystem::path> artifactDirs;
    auto addFileParent = [&](const std::filesystem::path& f)
    {
        if (!f.empty())
        {
            artifactDirs.push_back(std::filesystem::is_directory(f, ec) ? f : f.parent_path());
        }
    };

    if (!primaryInput.empty() && std::filesystem::is_directory(primaryInput, ec))
    {
        artifactDirs.push_back(primaryInput);
    }
    addFileParent(disc.altium_project_file);
    addFileParent(disc.project_manifest_file);
    for (const auto& s : disc.schematic_files)
    {
        addFileParent(s);
    }
    addFileParent(disc.schematic_entry);
    addFileParent(disc.pcb_entry);
    if (includeLibraries)
    {
        for (const auto& l : disc.library_files)
        {
            addFileParent(l);
        }
    }

    const std::filesystem::path common = ComputeCommonAncestorDir(artifactDirs);
    if (!common.empty() && !IsUnsafeTargetAnchorRoot(common))
    {
        // Guard against jumping many levels up to an unrelated drive subfolder if an absolute
        // external path was referenced far outside the project tree.
        std::size_t climbSteps = 0;
        std::filesystem::path walk = fallbackBase;
        bool isAncestorOfFallback = false;
        for (int step = 0; step <= 3 && !walk.empty(); ++step)
        {
            if (NormalizeWorkspacePathKey(walk) == NormalizeWorkspacePathKey(common))
            {
                isAncestorOfFallback = true;
                climbSteps = static_cast<std::size_t>(step);
                break;
            }
            if (walk == walk.parent_path())
            {
                break;
            }
            walk = walk.parent_path();
        }

        if (isAncestorOfFallback && climbSteps <= 2)
        {
            if (climbSteps == 0 && IsDedicatedRoleSubfolderLeaf(common))
            {
                const std::filesystem::path parent = NormalizeCleanDir(common.parent_path());
                if (!parent.empty() && !IsUnsafeTargetAnchorRoot(parent) &&
                    (!primaryInput.empty() && !std::filesystem::is_directory(primaryInput, ec)))
                {
                    // Single-role import inside e.g. MyProj/01.SCH/Top.SchDoc: if sibling EDA folders
                    // exist under MyProj, anchor output at MyProj rather than inside 01.SCH/.
                    for (auto it = std::filesystem::directory_iterator(parent, ec);
                         !ec && it != std::filesystem::directory_iterator();
                         it.increment(ec))
                    {
                        if (it->is_directory(ec) &&
                            NormalizeWorkspacePathKey(it->path()) != NormalizeWorkspacePathKey(common) &&
                            IsDedicatedRoleSubfolderLeaf(it->path()))
                        {
                            return parent;
                        }
                    }
                }
            }
            return common;
        }
    }

    return fallbackBase;
}

std::filesystem::path ChooseUniqueTargetDir(
    const std::filesystem::path& projectRootDir,
    const std::string& suggestedName)
{
    std::error_code ec;
    const std::filesystem::path baseParent =
        std::filesystem::is_directory(projectRootDir, ec) ? projectRootDir : projectRootDir.parent_path();
    unsigned suffix = 0;
    std::filesystem::path candidate;
    do
    {
        candidate = baseParent / PathFromUtf8(lixteen::import::ImportFolderName(suggestedName, suffix++));
    } while (std::filesystem::exists(candidate, ec));
    return candidate;
}

std::map<std::string, FileDigest> SnapshotMultipleSourceDigests(
    const std::vector<std::filesystem::path>& aPaths, std::stop_token stop = {})
{
    std::map<std::string, FileDigest> merged;
    for (const auto& p : aPaths)
    {
        if (p.empty())
        {
            continue;
        }
        if (stop.stop_requested())
            return {};
        auto part = SnapshotSourceDigests(p, stop);
        for (auto& [k, v] : part)
        {
            merged[k] = v;
        }
    }
    return merged;
}

std::filesystem::path BackupExistingFileIfPresent(const std::filesystem::path& aTargetFile)
{
    std::error_code ec;
    if (aTargetFile.empty() || !std::filesystem::exists(aTargetFile, ec) ||
        !std::filesystem::is_regular_file(aTargetFile, ec))
    {
        return {};
    }
    std::filesystem::path bak = aTargetFile;
    bak += ".bak";
    int idx = 1;
    while (std::filesystem::exists(bak, ec))
    {
        bak = aTargetFile;
        bak += "." + std::to_string(idx++) + ".bak";
    }
    std::filesystem::copy_file(aTargetFile, bak,
                               std::filesystem::copy_options::overwrite_existing, ec);
    return ec ? std::filesystem::path{} : bak;
}

std::string SanitizeUserProjectStem(const std::string& aRaw)
{
    std::string out;
    out.reserve(aRaw.size());
    for (unsigned char c : aRaw)
    {
        if (c < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*')
        {
            out.push_back('_');
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
    {
        out.erase(out.begin());
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
    {
        out.pop_back();
    }
    return out;
}

}  // namespace

namespace
{
void ShowMacTextInfoModal(wxWindow* aParent,
                          bool aDark,
                          const wxString& aWindowTitle,
                          const wxString& aHeading,
                          const wxString& aBadgeText,
                          const std::string& aBodyText,
                          const wxString& aOkLabel,
                          const wxSize& aSizeDip)
{
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);
    wxDialog dlg(aParent, wxID_ANY, aWindowTitle,
                 wxDefaultPosition,
                 wxSize(aParent->FromDIP(aSizeDip.x), aParent->FromDIP(aSizeDip.y)),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetEscapeId(wxID_OK);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, aDark);

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
    auto* title     = new wxStaticText(&dlg, wxID_ANY, aHeading);
    LixteenSetWindowFontRole(title, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    title->SetForegroundColour(pal.textPrimary);
    title->SetBackgroundColour(pal.chromeBg);
    headerRow->Add(title, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    auto* badge = new lixteen::wb::MacStatusBadge(
        &dlg, aBadgeText, lixteen::wb::MacBadgeTone::Accent, true);
    badge->SetBackgroundColour(pal.chromeBg);
    badge->ApplyTheme(aDark);
    headerRow->Add(badge, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));

    auto* card = new lixteen::wb::MacCardPanel(&dlg, 10);
    card->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* cardSizer = new wxBoxSizer(wxVERTICAL);
    auto* textCtrl  = new wxTextCtrl(
        card, wxID_ANY, wxString::FromUTF8(aBodyText),
        wxDefaultPosition, wxDefaultSize,
        wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE);
    textCtrl->SetBackgroundColour(pal.surfaceBg);
    textCtrl->SetForegroundColour(pal.textPrimary);
    cardSizer->Add(textCtrl, 1, wxEXPAND | wxALL, dlg.FromDIP(12));
    card->SetSizer(cardSizer);
    root->Add(card, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);
    auto* closeBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, aOkLabel,
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::PrimaryAccent);
    closeBtn->SetUseParentBg(true);
    closeBtn->SetMinHeightDip(30);
    closeBtn->ApplyTheme(aDark);
    closeBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    btnRow->Add(closeBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(16));

    dlg.SetSizer(root);
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, aDark);
    dlg.CenterOnParent();
    dlg.ShowModal();
}

}  // namespace

void LIXTEEN_WORKBENCH_HOST::ShowHelpCenterDialog(const std::string& aInitialSection)
{
    if (!m_managerFrame)
    {
        return;
    }

    lixteen::wb::ShowOrRaiseHelpCenterDialog(m_managerFrame, this, aInitialSection);
}

void LIXTEEN_WORKBENCH_HOST::ShowQuickGuideDialog()
{
    ShowHelpCenterDialog("quickstart");
}

void LIXTEEN_WORKBENCH_HOST::ShowAboutLixteenDialog()
{
    if (!m_managerFrame)
    {
        return;
    }

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_uiPrefs.dark_ui);
    wxDialog dlg(m_managerFrame, wxID_ANY, wxString::FromUTF8("关于 ViaLeap"),
                 wxDefaultPosition,
                 wxSize(m_managerFrame->FromDIP(530), m_managerFrame->FromDIP(370)),
                 wxDEFAULT_DIALOG_STYLE);
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetEscapeId(wxID_OK);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, m_uiPrefs.dark_ui);
    LixteenApplyAppWindowIcon(&dlg);

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
    wxBitmap brandBmp = lixteen::wb::RenderLixteenBrandBitmap(dlg.FromDIP(64));
    auto* iconCtrl = new wxStaticBitmap(&dlg, wxID_ANY, brandBmp);
    headerRow->Add(iconCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(16));

    auto* titleCol = new wxBoxSizer(wxVERTICAL);
    auto* nameRow  = new wxBoxSizer(wxHORIZONTAL);
    auto* nameLbl  = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8("ViaLeap"));
    LixteenSetWindowFontRole(nameLbl, LIXTEEN_FONT_ROLE::HERO_TITLE);
    nameLbl->SetForegroundColour(pal.textPrimary);
    nameLbl->SetBackgroundColour(pal.chromeBg);
    nameRow->Add(nameLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    auto* badge = new lixteen::wb::MacStatusBadge(
        &dlg, wxString::FromUTF8("GNU GPLv3 · KiCad 10.0.6"),
        lixteen::wb::MacBadgeTone::Accent, true);
    badge->SetBackgroundColour(pal.chromeBg);
    badge->ApplyTheme(m_uiPrefs.dark_ui);
    nameRow->Add(badge, 0, wxALIGN_CENTER_VERTICAL);
    titleCol->Add(nameRow, 0, wxBOTTOM, dlg.FromDIP(4));

    const int installedHotfixRev = lixteen::update::DetectCurrentProcessHotfixRev(lixteen::kVersion);
#if defined(_WIN32)
    constexpr const char* kPlatformArchLabel = "Windows x64";
#elif defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
    constexpr const char* kPlatformArchLabel = "macOS Apple Silicon";
#elif defined(__APPLE__)
    constexpr const char* kPlatformArchLabel = "macOS Intel";
#else
    constexpr const char* kPlatformArchLabel = "Linux";
#endif
    const std::string verStr =
        installedHotfixRev > 0
            ? ("版本 " + std::string(lixteen::kVersion) + " (热补丁 #" +
               std::to_string(installedHotfixRev) + ")  ·  " + kPlatformArchLabel)
            : ("版本 " + std::string(lixteen::kVersion) + "  ·  " + kPlatformArchLabel);
    auto* verLbl = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8(verStr));
    verLbl->SetForegroundColour(pal.textSecondary);
    verLbl->SetBackgroundColour(pal.chromeBg);
    titleCol->Add(verLbl, 0);
    headerRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL);
    root->Add(headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(18));

    const std::string licenseNote =
        "本版更新 (v" + std::string(lixteen::kVersion) + ")：\n" +
        std::string(lixteen::kReleaseNotes) + "\n\n"
        "主要特性：\n"
        "  • 支持 Altium / 嘉立创 / OrCAD / Allegro / PADS / Eagle 等多格式工程导入、多页原理图、\n"
        "    PCB 叠层与阻抗设计、3D 预览及 Gerber / BOM / 贴片坐标 / PDF / STEP / DXF 导出。\n\n"
        "开源内核与许可证声明 (GNU GPLv3)：\n"
        "  • 底层 CAD/OpenGL 渲染与原理图/PCB 核心引擎基于开源 KiCad " +
        std::string(lixteen::kBaseKiCadVersion) +
        " (" + std::string(lixteen::kBaseKiCadCommit.substr(0, 10)) + ") 构建。\n"
        "  • 依据 GNU General Public License v3.0 (GPLv3) 分发，详情见安装目录 LICENSE.txt。\n"
        "  • 官网：https://eda.lixteen.com";

    auto* bodyCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    bodyCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* cardSizer = new wxBoxSizer(wxVERTICAL);
    auto* bodyCtrl = new wxTextCtrl(
        bodyCard, wxID_ANY, wxString::FromUTF8(licenseNote),
        wxDefaultPosition, wxDefaultSize,
        wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE);
    bodyCtrl->SetBackgroundColour(pal.surfaceBg);
    bodyCtrl->SetForegroundColour(pal.textPrimary);
    cardSizer->Add(bodyCtrl, 1, wxEXPAND | wxALL, dlg.FromDIP(12));
    bodyCard->SetSizer(cardSizer);
    root->Add(bodyCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(18));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    auto* checkUpdBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_REFRESH, wxString::FromUTF8("检查更新..."),
        lixteen::wb::MacIconId::Refresh, lixteen::wb::MacButtonVariant::Capsule);
    checkUpdBtn->SetUseParentBg(true);
    checkUpdBtn->SetMinHeightDip(30);
    checkUpdBtn->ApplyTheme(m_uiPrefs.dark_ui);
    checkUpdBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_REFRESH); });
    btnRow->Add(checkUpdBtn, 0);
    btnRow->AddStretchSpacer(1);
    auto* okBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("确定"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(30);
    okBtn->ApplyTheme(m_uiPrefs.dark_ui);
    okBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    btnRow->Add(okBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(16));

    dlg.SetSizer(root);
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, m_uiPrefs.dark_ui);
    dlg.CenterOnParent();
    if (dlg.ShowModal() == wxID_REFRESH)
    {
        ShowUpdateDialog(true);
    }
}

void LIXTEEN_WORKBENCH_HOST::ShowUpdateDialog(bool /*aManualTrigger*/)
{
    showUpdateDialogWithCheck(nullptr);
}

void LIXTEEN_WORKBENCH_HOST::showUpdateDialogWithCheck(
    const lixteen::update::UpdateCheckResult* aPreloaded)
{
    if (!m_managerFrame || m_managerFrame->IsBeingDeleted())
    {
        return;
    }

    const std::filesystem::path cacheDir =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "updates_cache";

    lixteen::wb::LixteenUpdateDialog::Options opts;
    opts.current_version    = std::string(lixteen::kVersion);
    opts.current_hotfix_rev = lixteen::update::DetectCurrentProcessHotfixRev(opts.current_version);
    opts.cache_dir          = cacheDir;
    if (aPreloaded != nullptr)
    {
        opts.initial_check = *aPreloaded;
        applyUpdateCheckBadgeState(*aPreloaded);
    }
    opts.on_check_completed = [this](const lixteen::update::UpdateCheckResult& aRes) {
        applyUpdateCheckBadgeState(aRes);
    };
    opts.on_skip_version = [this](const std::string& aVersion) {
        m_uiPrefs.skipped_update_version = aVersion;
        m_pendingUpdateBadgeActive       = false;
        SyncUpdateNotificationBadge();
        SaveUiPreferences();
    };
    opts.on_apply_update_and_restart =
        [this, cacheDir](const lixteen::update::UpdateManifest& aManifest,
                         const std::filesystem::path&         aInstallerPath,
                         std::string*                         aOutErr) -> bool {
        const std::filesystem::path exePath(wxStandardPaths::Get().GetExecutablePath().wc_str());
        std::filesystem::path       appDir      = exePath.parent_path();
        std::error_code             ec;
        {
            std::string parentLower = PathToUtf8(appDir.filename());
            for (char& ch : parentLower)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (parentLower == "bin" || parentLower == "macos")
            {
                const std::filesystem::path rootCand = appDir.parent_path();
#ifdef __WXMSW__
                if (std::filesystem::exists(rootCand / "Lixteen-EDA.exe", ec) ||
                    std::filesystem::exists(rootCand / "unins000.exe", ec))
                {
                    appDir = rootCand;
                }
#elif defined(__WXOSX__)
                if (std::filesystem::exists(rootCand / "Info.plist", ec) &&
                    rootCand.has_parent_path())
                {
                    appDir = rootCand.parent_path();  // Lixteen-EDA.app
                }
#endif
            }
        }
#ifdef __WXMSW__
        std::filesystem::path relaunchExe = appDir / "Lixteen-EDA.exe";
        if (!std::filesystem::exists(relaunchExe, ec))
        {
            relaunchExe = exePath;
        }
#else
        std::filesystem::path relaunchExe = exePath;
#endif

        lixteen::update::UpdateInstallPlan plan;
        plan.installer_path    = aInstallerPath;
        plan.app_dir           = appDir;
        plan.relaunch_exe      = relaunchExe;
        plan.log_path          = cacheDir / "lixteen_update_install.log";
        plan.expected_sha256   = aManifest.sha256;
        plan.target_version    = aManifest.version;
        plan.target_hotfix_rev = aManifest.hotfix_rev;
#ifdef __WXMSW__
        plan.is_installed_mode = std::filesystem::exists(appDir / "unins000.exe", ec);
        plan.wait_pid          = static_cast<std::uint32_t>(::GetCurrentProcessId());
#else
        plan.is_installed_mode = true;
        plan.wait_pid          = static_cast<std::uint32_t>(::getpid());
#endif
        if (m_managerFrame && m_managerFrame->IsProjectActive())
        {
            const std::string projStr = SafeUtf8(m_managerFrame->GetProjectFileName());
            if (!projStr.empty())
            {
                plan.reopen_project = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str());
            }
        }

        // Auto-save dirty schematic/PCB editors and snapshot active project/tab before closing
        // so the update restarts silently without prompts and resumes the workspace intact.
        SaveResumeSessionSnapshot(true, true);
        m_pendingUpdateRestart = true;

        if (!lixteen::update::LaunchSeamlessUpdateAndRestart(plan, cacheDir, aOutErr))
        {
            m_pendingUpdateRestart = false;
            const std::filesystem::path snapPath =
                std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) /
                "lixteen_resume_session.json";
            std::filesystem::remove(snapPath, ec);
            return false;
        }

        const auto alive = m_aliveFlag;
        if (m_managerFrame)
        {
            m_managerFrame->CallAfter([this, alive]() {
                if (!alive || !alive->load() || !m_managerFrame || m_managerFrame->IsBeingDeleted())
                {
                    return;
                }
                m_managerFrame->Close(true);
            });
        }
        return true;
    };

    lixteen::wb::LixteenUpdateDialog dlg(m_managerFrame, std::move(opts));
    dlg.ShowModal();
}

namespace
{

wxBitmapBundle MakeUpdateBadgeMenuIconBundle(bool aIncludeBaseIcon, bool aDark)
{
    wxVector<wxBitmap> variants;
    const wxColour     dotCol = aDark ? wxColour(255, 69, 58) : wxColour(255, 59, 48);

    for (int sz : {16, 24, 32})
    {
        const int canvasSz = sz * 2;
        wxImage   img(canvasSz, canvasSz);
        img.InitAlpha();
        if (img.GetData())
        {
            std::memset(img.GetData(), 0, static_cast<size_t>(canvasSz) * static_cast<size_t>(canvasSz) * 3u);
        }
        if (img.GetAlpha())
        {
            std::memset(img.GetAlpha(), 0, static_cast<size_t>(canvasSz) * static_cast<size_t>(canvasSz));
        }

        const double dotR    = static_cast<double>(canvasSz) * (aIncludeBaseIcon ? 0.235 : 0.24);
        const double cx      = aIncludeBaseIcon
                                   ? (static_cast<double>(canvasSz) - dotR - static_cast<double>(canvasSz) * 0.03)
                                   : (static_cast<double>(canvasSz) * 0.5);
        const double cy      = aIncludeBaseIcon
                                   ? (dotR + static_cast<double>(canvasSz) * 0.03)
                                   : (static_cast<double>(canvasSz) * 0.5);

        if (aIncludeBaseIcon)
        {
            if (std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(img)); gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetInterpolationQuality(wxINTERPOLATION_BEST);

                wxBitmap baseBmp = LixteenTryGetVectorBitmap(BITMAPS::reload, canvasSz, false);
                if (!baseBmp.IsOk())
                {
                    baseBmp = KiBitmapBundle(BITMAPS::reload).GetBitmap(wxSize(canvasSz, canvasSz));
                }
                if (baseBmp.IsOk())
                {
                    const double drawSz = static_cast<double>(canvasSz) * 0.86;
                    gc->DrawBitmap(baseBmp, 0.0, static_cast<double>(canvasSz) - drawSz, drawSz, drawSz);
                }
            }

            // Punch a clean transparent separation ring directly in alpha (renderer-independent).
            if (unsigned char* alpha = img.GetAlpha())
            {
                const double haloPad = std::max(2.0, static_cast<double>(canvasSz) * 0.065);
                const double haloR   = dotR + haloPad;
                for (int y = 0; y < canvasSz; ++y)
                {
                    const double dy = (static_cast<double>(y) + 0.5) - cy;
                    for (int x = 0; x < canvasSz; ++x)
                    {
                        const double dx   = (static_cast<double>(x) + 0.5) - cx;
                        const double dist = std::hypot(dx, dy);
                        if (dist <= haloR - 1.0)
                        {
                            alpha[y * canvasSz + x] = 0;
                        }
                        else if (dist < haloR + 1.0)
                        {
                            const double keep = std::clamp((dist - (haloR - 1.0)) * 0.5, 0.0, 1.0);
                            const int    idx  = y * canvasSz + x;
                            alpha[idx]        = static_cast<unsigned char>(
                                std::lround(static_cast<double>(alpha[idx]) * keep));
                        }
                    }
                }
            }
        }

        if (std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(img)); gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(dotCol));
            gc->DrawEllipse(cx - dotR, cy - dotR, dotR * 2.0, dotR * 2.0);
        }

        img = img.Scale(sz, sz, wxIMAGE_QUALITY_BOX_AVERAGE);
        wxBitmap finalBmp(img, 32);
        if (finalBmp.IsOk())
        {
            variants.push_back(finalBmp);
        }
    }

    return variants.empty() ? wxBitmapBundle() : wxBitmapBundle::FromBitmaps(variants);
}

}  // namespace

void LIXTEEN_WORKBENCH_HOST::applyUpdateCheckBadgeState(const lixteen::update::UpdateCheckResult& aResult)
{
    if (!aResult.ok)
    {
        return;
    }

    if (!aResult.update_available)
    {
        m_pendingUpdateBadgeActive = false;
        m_pendingUpdateIsHotfix    = false;
        m_pendingUpdateHotfixRev   = 0;
        m_pendingUpdateVersion.clear();
        SyncUpdateNotificationBadge();
        return;
    }

    const std::string releaseKey = lixteen::update::FormatUpdateReleaseKey(
        aResult.manifest.version, aResult.manifest.hotfix_rev);
    const bool skipped = !m_uiPrefs.skipped_update_version.empty() &&
                         (m_uiPrefs.skipped_update_version == releaseKey ||
                          (!aResult.is_hotfix && m_uiPrefs.skipped_update_version == aResult.manifest.version));

    m_pendingUpdateBadgeActive = !skipped;
    m_pendingUpdateIsHotfix    = aResult.is_hotfix;
    m_pendingUpdateHotfixRev   = aResult.manifest.hotfix_rev;
    m_pendingUpdateVersion     = aResult.manifest.version;
    SyncUpdateNotificationBadge();
}

void LIXTEEN_WORKBENCH_HOST::SyncUpdateNotificationBadge()
{
#ifdef __WXMSW__
    void* frameHwnd = (m_managerFrame && !m_managerFrame->IsBeingDeleted())
                          ? reinterpret_cast<void*>(m_managerFrame->GetHWND())
                          : nullptr;
#else
    void* frameHwnd = nullptr;
#endif
    LixteenSetPendingUpdateBadge(frameHwnd, m_pendingUpdateBadgeActive);

    if (!m_managerFrame || m_managerFrame->IsBeingDeleted())
    {
        return;
    }

    wxMenuBar* mb = m_managerFrame->GetMenuBar();
    if (!mb)
    {
        return;
    }

    wxMenuItem* updItem = mb->FindItem(ID_LIXTEEN_CHECK_UPDATES);
    if (!updItem)
    {
        return;
    }

    wxString wantLabel = wxString::FromUTF8("检查软件更新...");
    if (m_pendingUpdateBadgeActive)
    {
        if (m_pendingUpdateIsHotfix && m_pendingUpdateHotfixRev > 0)
        {
            wantLabel = wxString::FromUTF8("检查软件更新...  (有新补丁 #" +
                                           std::to_string(m_pendingUpdateHotfixRev) + ")");
        }
        else if (!m_pendingUpdateVersion.empty())
        {
            wantLabel = wxString::FromUTF8("检查软件更新...  (有新版本 v" +
                                           m_pendingUpdateVersion + ")");
        }
        else
        {
            wantLabel = wxString::FromUTF8("检查软件更新...  (有可用更新)");
        }
    }
    if (updItem->GetItemLabel() != wantLabel)
    {
        updItem->SetItemLabel(wantLabel);
    }

    const bool useIcons = Pgm().GetCommonSettings() &&
                          Pgm().GetCommonSettings()->m_Appearance.use_icons_in_menus;
    if (m_pendingUpdateBadgeActive)
    {
        const wxBitmapBundle badged = MakeUpdateBadgeMenuIconBundle(useIcons, m_uiPrefs.dark_ui);
        if (badged.IsOk())
        {
            updItem->SetBitmap(badged);
        }
    }
    else
    {
        if (useIcons)
        {
            KIUI::AddBitmapToMenuItem(updItem, KiBitmapBundle(BITMAPS::reload));
        }
        else
        {
            updItem->SetBitmap(wxBitmapBundle());
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::StartStartupUpdateCheck()
{
    if (m_startupUpdateChecked || !m_managerFrame || m_managerFrame->IsBeingDeleted())
    {
        return;
    }
    m_startupUpdateChecked = true;

    for (const char* envName : {
             "LIXTEEN_DISABLE_STARTUP_UPDATE_CHECK",
         })
    {
        if (const char* val = std::getenv(envName))
        {
            if (val[0] != '\0')
            {
                return;
            }
        }
    }

    startBackgroundUpdateCheck(/*aShowModalIfFound=*/true);

    // Silent periodic check every 30 minutes while app remains open:
    // lights up the red notification dot on "帮助" -> "检查软件更新..." without interrupting active CAD work.
    if (!m_periodicUpdateTimer)
    {
        m_periodicUpdateTimer = std::make_unique<wxTimer>();
        m_periodicUpdateTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (!m_appClosing && m_managerFrame && !m_managerFrame->IsBeingDeleted() &&
                !m_managerFrame->IsClosing())
            {
                startBackgroundUpdateCheck(/*aShowModalIfFound=*/false);
            }
        });
    }
    m_periodicUpdateTimer->Start(30 * 60 * 1000, wxTIMER_CONTINUOUS);
}

void LIXTEEN_WORKBENCH_HOST::startBackgroundUpdateCheck(bool aShowModalIfFound)
{
    if (!m_managerFrame || m_managerFrame->IsBeingDeleted() || m_appClosing)
    {
        return;
    }

    if (m_startupUpdateThread.joinable())
    {
        if (m_startupUpdateGuard && !m_startupUpdateGuard->done.load())
        {
            if (!aShowModalIfFound)
            {
                return;  // Already checking in background
            }
            {
                std::lock_guard<std::mutex> lk(m_startupUpdateGuard->mutex);
                m_startupUpdateGuard->cancelled.store(true);
            }
            m_startupUpdateThread.detach();
        }
        else
        {
            m_startupUpdateThread.join();
        }
    }

    auto              guard        = std::make_shared<StartupUpdateGuard>();
    m_startupUpdateGuard           = guard;
    const auto        alive        = m_aliveFlag;
    const std::string curVer       = std::string(lixteen::kVersion);
    const int         curHotfixRev = lixteen::update::DetectCurrentProcessHotfixRev(curVer);

    m_startupUpdateThread = std::thread([this, alive, guard, curVer, curHotfixRev, aShowModalIfFound]() {
        const auto res = lixteen::update::CheckForUpdates(curVer, {}, 6000, curHotfixRev);
        guard->done.store(true);
        if (!res.ok)
        {
            return;
        }
        std::lock_guard<std::mutex> lk(guard->mutex);
        if (guard->cancelled.load() || !alive || !alive->load())
        {
            return;
        }
        if (wxTheApp)
        {
            wxTheApp->CallAfter([this, alive, res, aShowModalIfFound]() {
                if (!alive || !alive->load() || m_appClosing || !m_managerFrame ||
                    m_managerFrame->IsBeingDeleted() || m_managerFrame->IsClosing())
                {
                    return;
                }
                applyUpdateCheckBadgeState(res);
                if (!res.update_available || !aShowModalIfFound)
                {
                    return;
                }
                const std::string releaseKey = lixteen::update::FormatUpdateReleaseKey(
                    res.manifest.version, res.manifest.hotfix_rev);
                if (!m_uiPrefs.skipped_update_version.empty() &&
                    (m_uiPrefs.skipped_update_version == releaseKey ||
                     (!res.is_hotfix && m_uiPrefs.skipped_update_version == res.manifest.version)))
                {
                    return;
                }
                if (!m_managerFrame->IsShown() || m_managerFrame->IsIconized() || !m_managerFrame->IsActive())
                {
                    m_deferredStartupUpdate = std::make_unique<lixteen::update::UpdateCheckResult>(res);
                    return;
                }
                showUpdateDialogWithCheck(&res);
            });
        }
    });
}

void LIXTEEN_WORKBENCH_HOST::SaveResumeSessionSnapshot(bool aAutoSaveDirtyEditors,
                                                       bool aMarkPendingUpdate)
{
    if (!m_managerFrame || isAutoTestModeActive())
    {
        return;
    }

    const std::filesystem::path settingsDir(PATHS::GetUserSettingsPath().wc_str());
    if (settingsDir.empty())
    {
        return;
    }
    const std::filesystem::path snapPath = settingsDir / "lixteen_resume_session.json";
    std::error_code             ec;
    const std::int64_t          nowUnix = static_cast<std::int64_t>(std::time(nullptr));

    // When invoked from canCloseWindow() after in-app update already wrote pending_update=true,
    // preserve that authoritative pre-close snapshot.
    if (!aMarkPendingUpdate && std::filesystem::exists(snapPath, ec))
    {
        std::ifstream ifs(snapPath, std::ios::binary);
        const auto    prev = nlohmann::json::parse(ifs, nullptr, false);
        if (prev.is_object() && prev.value("pending_update", false))
        {
            const std::int64_t savedAt = prev.value("saved_at_unix", std::int64_t{0});
            if (savedAt > 0 && (nowUnix - savedAt) >= -5 && (nowUnix - savedAt) <= 120)
            {
                return;
            }
        }
    }

    if (aAutoSaveDirtyEditors)
    {
        SaveAllOpenDocuments();
    }
    SnapshotActiveWorkspaceProject();

    std::filesystem::path activeProj;
    if (m_managerFrame->IsProjectActive())
    {
        const wxString fn = m_managerFrame->GetProjectFileName();
        if (!fn.IsEmpty())
        {
            activeProj = std::filesystem::path(fn.wc_str());
        }
    }
    else if (const auto* ap = ActiveWorkspaceProject())
    {
        activeProj = ap->project_file;
    }

    if (activeProj.empty() && m_workspaceProjects.empty())
    {
        return;
    }

    std::vector<std::string> projList;
    auto                     addUniqueProj = [&](const std::filesystem::path& p) {
        if (p.empty() || !std::filesystem::exists(p, ec))
        {
            return;
        }
        const std::string norm = NormalizeWorkspacePathKey(p);
        for (const auto& existing : projList)
        {
            if (NormalizeWorkspacePathKey(PathFromUtf8(existing)) == norm)
            {
                return;
            }
        }
        projList.push_back(PathToUtf8(p));
    };

    for (const auto& entry : m_workspaceProjects)
    {
        addUniqueProj(entry.project_file);
    }
    addUniqueProj(activeProj);

    std::string docKindStr = "welcome";
    const auto  docKind    = ActiveDocumentKind();
    if (docKind == lixteen::workbench::DocumentKind::Pcb)
    {
        docKindStr = "pcb";
    }
    else if (docKind == lixteen::workbench::DocumentKind::Schematic)
    {
        docKindStr = "schematic";
    }

    std::string activePcbUtf8;
    if (docKindStr == "pcb")
    {
        if (KIWAY_PLAYER* pcb = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
            pcb && pcb->HasLoadedProjectDocument())
        {
            activePcbUtf8 = PathToUtf8(std::filesystem::path(pcb->GetActiveViewFileName().wc_str()));
        }
    }

    std::string activeSchUtf8;
    if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        if (schPl->HasLoadedProjectDocument())
        {
            const wxString fn = schPl->GetActiveViewFileName();
            if (!fn.IsEmpty())
            {
                activeSchUtf8 = PathToUtf8(std::filesystem::path(fn.wc_str()));
            }
        }
    }
    if (activeSchUtf8.empty())
    {
        if (const auto* ap = ActiveWorkspaceProject(); ap && !ap->last_active_sch_file.empty())
        {
            activeSchUtf8 = PathToUtf8(ap->last_active_sch_file);
        }
    }

    nlohmann::json snap = {
        {"version", 1},
        {"pending_update", aMarkPendingUpdate},
        {"saved_at_unix", nowUnix},
        {"workspace_projects", projList},
        {"active_project", activeProj.empty() ? std::string() : PathToUtf8(activeProj)},
        {"active_doc_kind", docKindStr},
        {"active_pcb_file", activePcbUtf8},
        {"active_sch_file", activeSchUtf8},
    };

    std::filesystem::create_directories(settingsDir, ec);
    const std::filesystem::path tmpSnap = snapPath.wstring() + L".tmp";
    {
        std::ofstream ofs(tmpSnap, std::ios::binary | std::ios::trunc);
        ofs << snap.dump(2);
    }
    std::filesystem::rename(tmpSnap, snapPath, ec);
}

void LIXTEEN_WORKBENCH_HOST::MaybeRestoreResumeSessionOnStartup()
{
    if (!m_managerFrame || m_managerFrame->IsBeingDeleted() || isAutoTestModeActive())
    {
        return;
    }

    const std::filesystem::path settingsDir(PATHS::GetUserSettingsPath().wc_str());
    const std::filesystem::path snapPath = settingsDir / "lixteen_resume_session.json";
    std::error_code             ec;
    if (!std::filesystem::exists(snapPath, ec))
    {
        return;
    }

    nlohmann::json snap;
    {
        std::ifstream ifs(snapPath, std::ios::binary);
        snap = nlohmann::json::parse(ifs, nullptr, false);
    }
    std::filesystem::remove(snapPath, ec);

    if (!snap.is_object())
    {
        return;
    }

    const bool         pendingUpdate = snap.value("pending_update", false);
    const std::int64_t savedAtUnix   = snap.value("saved_at_unix", std::int64_t{0});
    const std::int64_t nowUnix       = static_cast<std::int64_t>(std::time(nullptr));
    if (savedAtUnix <= 0 || (nowUnix - savedAtUnix) > 1800)
    {
        return;
    }

    // Normal relaunch: only resume the exact board in the project already
    // reopened by the manager. Never use a snapshot to choose another file
    // when the user launches a project, imports a design, or requests --new.
    if (!pendingUpdate && wxTheApp && wxTheApp->argc == 1 &&
        m_managerFrame->IsProjectActive() && snap.value("active_doc_kind", "") == "pcb" &&
        snap.contains("active_pcb_file") && snap["active_pcb_file"].is_string() &&
        snap.contains("active_project") && snap["active_project"].is_string())
    {
        const auto* current = ActiveWorkspaceProject();
        const auto project = PathFromUtf8(snap["active_project"].get<std::string>());
        const auto board = PathFromUtf8(snap["active_pcb_file"].get<std::string>());
        if (current && !board.empty() && !project.empty() &&
            NormalizeWorkspacePathKey(project) == NormalizeWorkspacePathKey(current->project_file))
        {
            const auto key = NormalizeWorkspacePathKey(board);
            for (const auto& path : current->pcb_files)
            {
                if (NormalizeWorkspacePathKey(path) == key && std::filesystem::is_regular_file(path, ec))
                {
                    // OpenWorkspacePcb can mutate the workspace vector.
                    const auto file = path;
                    (void)OpenWorkspacePcb(project, file);
                    return;
                }
            }
            return;
        }
    }

    bool binaryUpdatedAfterSave = false;
    if (!pendingUpdate)
    {
        const std::filesystem::path exePath(wxStandardPaths::Get().GetExecutablePath().wc_str());
        std::filesystem::path       installRoot = exePath.parent_path();
        std::string                 parentLower = PathToUtf8(installRoot.filename());
        for (char& ch : parentLower)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (parentLower == "bin" && !installRoot.parent_path().empty())
        {
            installRoot = installRoot.parent_path();
        }

        auto checkNewerMtime = [&](const std::filesystem::path& p) {
            if (!std::filesystem::exists(p, ec))
            {
                return;
            }
            const auto ftime = std::filesystem::last_write_time(p, ec);
            if (ec)
            {
                return;
            }
            const auto fileAgeSec = std::chrono::duration_cast<std::chrono::seconds>(
                std::filesystem::file_time_type::clock::now() - ftime)
                                        .count();
            const std::int64_t mtimeUnix = nowUnix - fileAgeSec;
            if (mtimeUnix >= savedAtUnix - 10)
            {
                binaryUpdatedAfterSave = true;
            }
        };
        checkNewerMtime(exePath);
        checkNewerMtime(installRoot / "Lixteen-EDA.exe");
        checkNewerMtime(installRoot / "unins000.dat");
    }

    if (!pendingUpdate && !binaryUpdatedAfterSave)
    {
        return;
    }

    std::vector<std::filesystem::path> projPaths;
    if (snap.contains("workspace_projects") && snap["workspace_projects"].is_array())
    {
        for (const auto& item : snap["workspace_projects"])
        {
            if (item.is_string())
            {
                const std::filesystem::path p = PathFromUtf8(item.get<std::string>());
                if (!p.empty() && std::filesystem::exists(p, ec))
                {
                    projPaths.push_back(p);
                }
            }
        }
    }

    std::filesystem::path activeProj = PathFromUtf8(snap.value("active_project", std::string()));
    if (activeProj.empty() || !std::filesystem::exists(activeProj, ec))
    {
        if (!projPaths.empty())
        {
            activeProj = projPaths.front();
        }
        else
        {
            return;
        }
    }

    const std::string docKindStr    = snap.value("active_doc_kind", std::string("welcome"));
    const std::filesystem::path sch = PathFromUtf8(snap.value("active_sch_file", std::string()));

    bool needLoadActive = !m_managerFrame->IsProjectActive();
    if (!needLoadActive)
    {
        const std::filesystem::path curProj(m_managerFrame->GetProjectFileName().wc_str());
        needLoadActive =
            (NormalizeWorkspacePathKey(curProj) != NormalizeWorkspacePathKey(activeProj));
    }

    if (needLoadActive)
    {
        if (!m_managerFrame->LoadProject(wxFileName(PathToWx(activeProj))))
        {
            return;
        }
        m_managerFrame->SuppressOpenSavedWindows();
    }

    for (const auto& wp : projPaths)
    {
        RegisterOrActivateWorkspaceProject(wp);
    }
    RegisterOrActivateWorkspaceProject(activeProj);
    // LoadProject already populated the tree for the active project.
    if (projPaths.size() > 1)
        m_managerFrame->ReCreateTreePrj();

    if (docKindStr == "pcb")
    {
        // The caller already runs after initial frame layout. Do not enqueue
        // another full welcome-page paint between it and the editor.
        (void)OpenWorkspacePcb(activeProj);
        return;
    }

    const auto alive = m_aliveFlag;
    m_managerFrame->CallAfter([this, alive, activeProj, docKindStr, sch]() {
        if (!alive || !alive->load() || !m_managerFrame || m_managerFrame->IsBeingDeleted())
        {
            return;
        }
        std::error_code localEc;
        if (docKindStr == "schematic")
        {
            if (!sch.empty() && std::filesystem::exists(sch, localEc))
            {
                (void)OpenWorkspaceSchematicSheet(activeProj, sch);
            }
            else
            {
                (void)SwitchToOrOpenPlayer(FRAME_SCH);
            }
        }
    });
}

ManagedImportResult LIXTEEN_WORKBENCH_HOST::ImportExternalDesign(
    const std::filesystem::path& aSourcePath,
    const std::filesystem::path& aTargetDirOverride,
    bool aOpenEditors)
{
    ExternalImportRequest req;
    if (!aSourcePath.empty())
    {
        req.source_paths.push_back(aSourcePath);
    }
    req.target_dir_override = aTargetDirOverride;
    req.open_editors        = aOpenEditors;
    return ImportExternalDesignBatch(req);
}

namespace
{
// Import, player creation and activation all run on the UI thread. A progress update
// can dispatch a previously queued CallAfter even while the manager is disabled.
thread_local bool importingProject = false;

struct ImportScope
{
    ImportScope() { importingProject = true; }
    ~ImportScope() { importingProject = false; }
    ImportScope(const ImportScope&) = delete;
    ImportScope& operator=(const ImportScope&) = delete;
};

void RefreshImportWindows()
{
    if (auto* loop = wxEventLoopBase::GetActive())
        loop->YieldFor(wxEVT_CATEGORY_UI);
}

// Only interrupt read-only preparation. Never leave a worker referring to a
// destroyed request or abandon the editor halfway through a merge.
template<typename Work>
bool RunImportPreparation(APP_PROGRESS_DIALOG& progress, int step, const wxString& label, Work work)
{
    if (!progress.Update(step, label))
        return false;

    std::packaged_task<void(std::stop_token)> task(std::move(work));
    auto done = task.get_future();
    std::jthread worker(std::move(task));
    while (done.wait_for(std::chrono::milliseconds(40)) == std::future_status::timeout)
    {
        if (!progress.Update(step))
        {
            worker.request_stop();
#ifdef __WXMSW__
            ::CancelSynchronousIo(worker.native_handle());
#endif
            while (done.wait_for(std::chrono::milliseconds(40)) == std::future_status::timeout)
                RefreshImportWindows();
            return false;
        }
    }
    done.get();
    return progress.Update(step);
}

// Discovery and digest generation only touch files. Keep the wx editor and
// KIWAY operations on the UI thread, with user actions guarded until teardown.
template<typename Work>
auto RunImportFileTask(Work work)
{
    auto result = std::async(std::launch::async, std::move(work));
    while (result.wait_for(std::chrono::milliseconds(50)) == std::future_status::timeout)
        RefreshImportWindows();
    return result.get();
}
}

bool LIXTEEN_WORKBENCH_HOST::IsImportInProgress() const
{
    return importingProject;
}

ManagedImportResult LIXTEEN_WORKBENCH_HOST::ImportExternalDesignBatch(
    const ExternalImportRequest& aRequest)
{
    ManagedImportResult res;
    if (!m_managerFrame)
    {
        return res;
    }

    if (IsImportInProgress())
    {
        lixteen::workbench::DiagnosticEntry busy;
        busy.source = lixteen::workbench::DiagnosticSource::Import;
        busy.severity = lixteen::workbench::DiagnosticSeverity::Warning;
        busy.code = "import_busy";
        busy.title = "工程正在导入，请等待当前操作完成";
        res.diagnostics.push_back(std::move(busy));
        return res;
    }

    ImportScope importScope;
    const auto title = wxString::FromUTF8("导入外部工程");
    const std::filesystem::path primaryInput =
        aRequest.source_paths.empty() ? std::filesystem::path{} : aRequest.source_paths.front();
    std::map<std::string, FileDigest> preSnap;
    lixteen::import::DiscoveredImportProject disc;
    bool standalone = false;
    {
        const auto checking = wxString::FromUTF8("正在检查源文件并识别工程格式…");
        APP_PROGRESS_DIALOG scan(title, checking, 6, m_managerFrame, false,
                                 wxPD_APP_MODAL | wxPD_AUTO_HIDE | wxPD_CAN_ABORT);
        if (!RunImportPreparation(scan, 0, checking, [&](std::stop_token stop) {
                preSnap = SnapshotMultipleSourceDigests(aRequest.source_paths, stop);
                std::error_code ec;
                standalone = !stop.stop_requested() && aRequest.source_paths.size() == 1 &&
                             std::filesystem::is_regular_file(primaryInput, ec) &&
                             lixteen::import::IsAltiumDocument(lixteen::import::DetectFormatFromFile(primaryInput));
            }) ||
            !RunImportPreparation(scan, 1,
                                  wxString::FromUTF8(standalone ? "正在读取所选 AD 文件…"
                                                               : "正在查找关联文件…"),
                                  [&](std::stop_token stop) {
                disc = lixteen::import::DiscoverImportSources(aRequest.source_paths, stop);
            }))
        {
            lixteen::workbench::DiagnosticEntry note;
            note.source = lixteen::workbench::DiagnosticSource::Import;
            note.severity = lixteen::workbench::DiagnosticSeverity::Info;
            note.code = "import_cancelled";
            note.title = "已取消导入，未写入目标工程";
            res.diagnostics.push_back(std::move(note));
            return res;
        }
    }
    auto snapshot = [&] {
        return RunImportFileTask([&] { return SnapshotMultipleSourceDigests(aRequest.source_paths); });
    };
    if (aRequest.exclude_schematic)
    {
        disc.schematic_entry.clear();
        disc.schematic_files.clear();
    }
    if (aRequest.exclude_pcb)
    {
        disc.pcb_entry.clear();
    }
    res.detected_format = disc.primary_format;

    auto appendImportNote = [&](lixteen::workbench::DiagnosticSeverity sev,
                                const std::string& code,
                                const std::string& title,
                                const std::string& detail,
                                lixteen::workbench::DocumentKind docKind = lixteen::workbench::DocumentKind::Welcome)
    {
        lixteen::workbench::DiagnosticEntry entry;
        entry.source          = lixteen::workbench::DiagnosticSource::Import;
        entry.severity        = sev;
        entry.code            = code;
        entry.title           = title;
        entry.detail          = detail;
        entry.target.document = docKind;
        res.diagnostics.push_back(std::move(entry));
    };

    for (const std::string& w : disc.warnings)
    {
        appendImportNote(
            disc.valid() ? lixteen::workbench::DiagnosticSeverity::Warning
                         : lixteen::workbench::DiagnosticSeverity::Error,
            "import_discovery_warning", w.substr(0, 80), w);
    }

    for (const std::string& note : disc.ignored_noise_notes)
    {
        appendImportNote(
            lixteen::workbench::DiagnosticSeverity::Info,
            "import_ignored_noise", "已忽略非目标/干扰文件", note);
    }

    const bool hasAnyImportTarget =
        (disc.primary_format == lixteen::import::DesignFormat::KiCad) ||
        !disc.schematic_entry.empty() || !disc.schematic_files.empty() || !disc.pcb_entry.empty();

    if (!disc.valid() || !hasAnyImportTarget)
    {
        if (res.diagnostics.empty() || !hasAnyImportTarget)
        {
            appendImportNote(
                lixteen::workbench::DiagnosticSeverity::Error,
                "import_unrecognized",
                !hasAnyImportTarget ? "所选导入范围不包含可导入的原理图或 PCB"
                                    : "未识别到受支持的 EDA 源设计文件",
                "无法从所选源导入有效图纸: " + PathToUtf8(primaryInput));
        }

        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Import, res.diagnostics);
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Error,
            "import_unrecognized",
            "导入未能识别或存在错误",
            PathToUtf8(primaryInput));
        ShowCheckInspectorPane(4);
        RefreshDiagnosticViews();

        const auto postSnap = snapshot();
        res.source_files_untouched = (preSnap == postSnap);
        return res;
    }

    if (disc.primary_format == lixteen::import::DesignFormat::KiCad &&
        !aRequest.merge_into_active_project)
    {
        std::filesystem::path proFile;
        if (disc.root_source.extension() == ".kicad_pro")
        {
            proFile = disc.root_source;
        }
        else
        {
            proFile = disc.root_source;
            proFile.replace_extension(".kicad_pro");
        }

        if (std::filesystem::exists(proFile))
        {
            const bool keepOthers = !isM2AutoTestScheduled();
            if (keepOthers)
            {
                SnapshotActiveWorkspaceProject();
                SetProjectSwitchInProgress(true);
            }
            else
            {
                m_suppressAutoActivateOnClose = true;
            }
            m_managerFrame->SuppressOpenSavedWindows();
            SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
            m_managerFrame->Kiway().PlayersClose(true);
            RefreshImportWindows();
            m_managerFrame->CloseProject(false);
            RefreshImportWindows();
            m_suppressAutoActivateOnClose = false;
            if (keepOthers)
            {
                SetProjectSwitchInProgress(false);
            }

            if (m_managerFrame->LoadProject(wxFileName(PathToWx(proFile))))
            {
                m_managerFrame->SuppressOpenSavedWindows();
                res.ok                  = true;
                res.target_project_dir  = proFile.parent_path();
                res.target_project_file = proFile;
                res.target_sch_file     = disc.schematic_entry;
                res.target_pcb_file     = disc.pcb_entry;
                res.schematic_imported  = !disc.schematic_entry.empty();
                res.pcb_imported        = !disc.pcb_entry.empty();
                m_managerFrame->ReCreateTreePrj();

                if (aRequest.open_editors)
                {
                    if (!disc.schematic_entry.empty())
                    {
                        SwitchToOrOpenPlayer(FRAME_SCH);
                    }
                    if (!disc.pcb_entry.empty())
                    {
                        SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
                    }
                }
            }
        }
        else
        {
            appendImportNote(
                lixteen::workbench::DiagnosticSeverity::Warning,
                "kicad_missing_pro",
                "KiCad 文件缺少对应的 .kicad_pro 工程文件",
                PathToUtf8(disc.root_source));
        }

        appendImportNote(
            res.ok ? lixteen::workbench::DiagnosticSeverity::Info
                   : lixteen::workbench::DiagnosticSeverity::Error,
            "import_kicad_native",
            res.ok ? "已直接打开 KiCad 原生工程" : "打开 KiCad 工程失败",
            PathToUtf8(res.target_project_file));
        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Import, res.diagnostics);
        AppendSystemConsoleMessage(
            res.ok ? lixteen::workbench::DiagnosticSeverity::Info
                   : lixteen::workbench::DiagnosticSeverity::Error,
            res.ok ? "import_kicad_native" : "import_kicad_failed",
            res.ok ? "已直接打开 KiCad 原生工程" : "打开 KiCad 工程失败",
            PathToUtf8(res.target_project_file));
        RefreshDiagnosticViews();
        const auto postSnap = snapshot();
        res.source_files_untouched = (preSnap == postSnap);
        return res;
    }

    APP_PROGRESS_DIALOG progress(title, wxString::FromUTF8("正在准备目标工程和本地库…"), 6, m_managerFrame);
    progress.Update(2);
    const bool aOpenEditors = aRequest.open_editors;
    std::error_code ec;
    std::filesystem::path targetDir;
    const auto previousProject = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str());
    std::filesystem::path targetProFile;
    auto restoreFailedImport = [&]() {
        if (aRequest.merge_into_active_project || targetProFile.empty())
            return;
        const wxFileName failed(PathToWx(targetProFile));
        if (m_managerFrame->IsProjectActive() &&
            failed.SameAs(wxFileName(m_managerFrame->GetProjectFileName())))
        {
            m_suppressAutoActivateOnClose = true;
            m_managerFrame->CloseProject(false);
            m_suppressAutoActivateOnClose = false;
        }
        auto& history = m_managerFrame->GetFileHistory();
        for (size_t i = history.GetCount(); i > 0; --i)
            if (failed.SameAs(wxFileName(history.GetHistoryFile(i - 1))))
                history.RemoveFileFromHistory(i - 1);
        if (previousProject.empty() || m_managerFrame->IsProjectActive())
            return;

        // Recovery is automatic. Never ask to take over another session's lock
        // under a modal progress window. A manual reopen still uses the normal check.
        wxFileName lock(PathToWx(previousProject));
        lock.SetName(FILEEXT::LockFilePrefix + lock.GetName());
        lock.SetExt(lock.GetExt() + "." + FILEEXT::LockFileExtension);
        if (lock.FileExists())
            appendImportNote(lixteen::workbench::DiagnosticSeverity::Warning, "import_restore_locked",
                             "原工程仍有文件锁，未自动重开，请确认占用后手动打开", PathToUtf8(previousProject));
        else if (!switchWorkspaceProjectImpl(previousProject, false))
            appendImportNote(lixteen::workbench::DiagnosticSeverity::Warning, "import_restore_failed",
                             "原工程未能自动重开", PathToUtf8(previousProject));
    };
    std::string           projStem;

    if (aRequest.merge_into_active_project)
    {
        if (!m_managerFrame->IsProjectActive())
        {
            appendImportNote(
                lixteen::workbench::DiagnosticSeverity::Error,
                "import_merge_no_active_project",
                "当前没有已打开的活动工程，无法执行合并导入",
                "请先打开目标工程，或改为「新建合并工程」。");
            m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Import, res.diagnostics);
            RefreshDiagnosticViews();
            res.source_files_untouched = (preSnap == snapshot());
            return res;
        }

        targetProFile = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str());
        targetDir     = targetProFile.parent_path();
        projStem      = PathToUtf8(targetProFile.stem());

        m_managerFrame->SuppressOpenSavedWindows();
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
        m_managerFrame->Kiway().PlayersClose(true);
        RefreshImportWindows();

        // Preserve existing library tables in active project; only initialize if missing.
        if (!std::filesystem::exists(targetDir / "sym-lib-table", ec))
        {
            WriteWholeTextFile(targetDir / "sym-lib-table", "(sym_lib_table\n  (version 7)\n)\n");
        }
        if (!std::filesystem::exists(targetDir / "fp-lib-table", ec))
        {
            WriteWholeTextFile(targetDir / "fp-lib-table", "(fp_lib_table\n  (version 7)\n)\n");
        }

        if (aRequest.backup_existing_on_merge)
        {
            if (!disc.schematic_files.empty() || !disc.schematic_entry.empty())
            {
                const auto bakSch = BackupExistingFileIfPresent(targetDir / PathFromUtf8(projStem + ".kicad_sch"));
                if (!bakSch.empty())
                {
                    appendImportNote(
                        lixteen::workbench::DiagnosticSeverity::Info,
                        "import_merge_backup_sch",
                        "已自动备份原主原理图文件",
                        PathToUtf8(bakSch),
                        lixteen::workbench::DocumentKind::Schematic);
                }
            }
            if (!disc.pcb_entry.empty())
            {
                const auto bakPcb = BackupExistingFileIfPresent(targetDir / PathFromUtf8(projStem + ".kicad_pcb"));
                if (!bakPcb.empty())
                {
                    appendImportNote(
                        lixteen::workbench::DiagnosticSeverity::Info,
                        "import_merge_backup_pcb",
                        "已自动备份原 PCB 文件",
                        PathToUtf8(bakPcb),
                        lixteen::workbench::DocumentKind::Pcb);
                }
            }
        }
    }
    else
    {
        const std::string customName = SanitizeUserProjectStem(aRequest.project_name_override);
        const std::string effectiveProjName =
            !customName.empty() ? customName : disc.suggested_project_name;
        const std::filesystem::path anchorSource =
            !disc.root_source.empty() ? disc.root_source : primaryInput;
        const std::filesystem::path projectRootDir =
            standalone ? primaryInput.parent_path() : ResolveImportProjectRootDir(primaryInput, anchorSource, disc, false);

        targetDir =
            aRequest.target_dir_override.empty()
                ? ChooseUniqueTargetDir(projectRootDir, effectiveProjName)
                : aRequest.target_dir_override;

        const auto bundle = lixteen::import::BuildImportBundlePlan(
            disc.primary_format, anchorSource, effectiveProjName, targetDir);
        targetProFile = bundle.target_project_file;
        projStem      = PathToUtf8(targetProFile.stem());

        const bool keepOthersInImport = !isM2AutoTestScheduled();
        if (keepOthersInImport)
        {
            SnapshotActiveWorkspaceProject();
            SetProjectSwitchInProgress(true);
        }
        else
        {
            m_suppressAutoActivateOnClose = true;
        }
        m_managerFrame->SuppressOpenSavedWindows();
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
        m_managerFrame->Kiway().PlayersClose(true);
        RefreshImportWindows();
        m_managerFrame->CloseProject(false);
        RefreshImportWindows();
        m_suppressAutoActivateOnClose = false;
        if (keepOthersInImport)
        {
            SetProjectSwitchInProgress(false);
        }

        std::filesystem::create_directories(targetDir, ec);
        WriteWholeTextFile(targetDir / "sym-lib-table", "(sym_lib_table\n  (version 7)\n)\n");
        WriteWholeTextFile(targetDir / "fp-lib-table", "(fp_lib_table\n  (version 7)\n)\n");

        const wxFileName targetProFn(PathToWx(targetProFile));
        m_managerFrame->CreateNewProject(targetProFn.GetFullPath(), false);
        if (!m_managerFrame->LoadProject(targetProFn))
        {
            restoreFailedImport();
            appendImportNote(
                lixteen::workbench::DiagnosticSeverity::Error,
                "import_load_project_failed",
                "无法加载目标 KiCad 工程",
                PathToUtf8(targetProFile));
            m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Import, res.diagnostics);
            if (m_messagesPane)
            {
                m_messagesPane->RefreshFromBoard();
            }
            res.source_files_untouched = (preSnap == snapshot());
            return res;
        }
    }

    const wxString cacheNick = IMPORT_PROJ_PROPS::MakeCacheNickname(wxString::FromUTF8(projStem));
    m_managerFrame->SuppressOpenSavedWindows();
    res.target_project_dir  = targetDir;
    res.target_project_file = targetProFile;

    auto parseImportReply = [&](const std::string& reply,
                                lixteen::workbench::DocumentKind defaultDoc) -> bool
    {
        bool stepOk = false;
        std::string body = reply;
        if (reply.rfind("OK\n", 0) == 0)
        {
            stepOk = true;
            body = reply.substr(3);
        }
        else if (reply.rfind("ERR\n", 0) == 0)
        {
            stepOk = false;
            body = reply.substr(4);
        }

        auto parsed = lixteen::workbench::DeserializeEntriesPayload(body);
        for (auto& e : parsed)
        {
            e.source = lixteen::workbench::DiagnosticSource::Import;
            if (e.target.document == lixteen::workbench::DocumentKind::Welcome)
            {
                e.target.document = defaultDoc;
            }
            res.diagnostics.push_back(std::move(e));
        }
        return stepOk;
    };

    auto extLower = [](const std::filesystem::path& p) -> std::string
    {
        std::string ext = PathToUtf8(p.extension());
        for (char& ch : ext)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return ext;
    };

    std::vector<std::filesystem::path> schLibFiles;
    std::vector<std::filesystem::path> pcbLibFiles;
    wxArrayString                      sourceFpLibNicks;

    for (const auto& libPath : disc.library_files)
    {
        const std::string ext = extLower(libPath);
        if (ext == ".schlib" || ext == ".intlib" || ext == ".olb" || ext == ".lbr" ||
            ext == ".kicad_sym" || ext == ".esym" || ext == ".elibz")
        {
            schLibFiles.push_back(libPath);
        }
        if (ext == ".pcblib" || ext == ".lbr" || ext == ".dra" || ext == ".pad" ||
            ext == ".kicad_mod" || ext == ".efp" || ext == ".efoo" || ext == ".elibz")
        {
            pcbLibFiles.push_back(libPath);
            const wxString nick = PathToWx(libPath.stem());
            if (!nick.IsEmpty())
            {
                sourceFpLibNicks.Add(nick);
            }
        }
    }

    const wxString sourceFpLibsJoined =
        sourceFpLibNicks.IsEmpty() ? wxString() : IMPORT_PROJ_PROPS::JoinList(sourceFpLibNicks);

    const std::filesystem::path anchorForLibs =
        !disc.root_source.empty() ? disc.root_source : primaryInput;
    const std::filesystem::path commonLibRootDir =
        standalone ? primaryInput.parent_path() : ResolveImportProjectRootDir(primaryInput, anchorForLibs, disc, true);

    auto registerLocalLibs = [&](FRAME_T aFrameType,
                                 const std::vector<std::filesystem::path>& aLibs,
                                 const std::filesystem::path& aRootDir)
    {
        if (aLibs.empty() || aRootDir.empty())
        {
            return;
        }
        if (!m_managerFrame->Kiway().Player(aFrameType, true))
        {
            return;
        }
        std::ostringstream libStream;
        const std::filesystem::path absDir =
            std::filesystem::is_directory(aRootDir, ec)
                ? std::filesystem::absolute(aRootDir, ec)
                : std::filesystem::absolute(aRootDir, ec).parent_path();
        libStream << PathToUtf8(absDir) << '\n';
        for (const auto& lib : aLibs)
        {
            libStream << PathToUtf8(std::filesystem::absolute(lib, ec)) << '\n';
        }
        std::string libPacket = libStream.str();
        m_managerFrame->Kiway().ExpressMail(aFrameType, MAIL_ADD_LOCAL_LIB, libPacket, m_managerFrame);
    };

    const std::vector<std::filesystem::path>& schInputs = disc.schematic_files;
    const std::filesystem::path primarySchEntry =
        !schInputs.empty() ? schInputs.front() : disc.schematic_entry;

    if (!primarySchEntry.empty())
    {
        progress.Update(3, wxString::FromUTF8("正在转换原理图…"));
        const auto entryDet = lixteen::import::DetectFormatFromFile(primarySchEntry);
        const auto effFmt =
            entryDet.magic_confirmed && entryDet.format != lixteen::import::DesignFormat::Unknown
                ? entryDet.format
                : disc.primary_format;
        const SCH_IO_MGR::SCH_FILE_T schPlugin = MapSchImportPlugin(effFmt);

        if (schPlugin != SCH_IO_MGR::SCH_FILE_UNKNOWN)
        {
            if (KIWAY_PLAYER* schPlayer = m_managerFrame->Kiway().Player(FRAME_SCH, true))
            {
                registerLocalLibs(FRAME_SCH, schLibFiles,
                                  !commonLibRootDir.empty() ? commonLibRootDir : primarySchEntry);

                std::ostringstream oss;
                const bool useAltiumMultiSheet =
                    (effFmt == lixteen::import::DesignFormat::Altium) &&
                    (!disc.altium_project_file.empty() || schInputs.size() > 1);

                oss << static_cast<int>(schPlugin) << '\n';
                if (useAltiumMultiSheet)
                {
                    oss << '\n';
                }
                else
                {
                    oss << PathToUtf8(std::filesystem::absolute(primarySchEntry, ec)) << '\n';
                }

                oss << "lixteen_managed_import\n1\n"
                    << "lixteen_non_interactive\n1\n"
                    << IMPORT_PROJ_PROPS::FP_CACHE_NICKNAME << '\n'
                    << SafeUtf8(cacheNick) << '\n';

                if (!sourceFpLibsJoined.IsEmpty())
                {
                    oss << IMPORT_PROJ_PROPS::SOURCE_FP_LIBS << '\n'
                        << SafeUtf8(sourceFpLibsJoined) << '\n';
                }

                if (useAltiumMultiSheet)
                {
                    const std::filesystem::path prjFile =
                        !disc.altium_project_file.empty()
                            ? std::filesystem::absolute(disc.altium_project_file, ec)
                            : (std::filesystem::absolute(primarySchEntry, ec).parent_path() /
                               PathFromUtf8(projStem + ".PrjPcb"));
                    oss << "project_file\n" << PathToUtf8(prjFile) << '\n';

                    const std::vector<std::filesystem::path> altiumSheets =
                        !schInputs.empty() ? schInputs
                                           : std::vector<std::filesystem::path>{primarySchEntry};
                    for (size_t i = 0; i < altiumSheets.size(); ++i)
                    {
                        char keyBuf[32];
                        std::snprintf(keyBuf, sizeof(keyBuf), "sch%04zu", i);
                        oss << keyBuf << '\n'
                            << PathToUtf8(std::filesystem::absolute(altiumSheets[i], ec)) << '\n';
                    }
                }
                else if (effFmt == lixteen::import::DesignFormat::EasyEdaStandard &&
                         schInputs.size() > 1)
                {
                    std::string extraJoined;
                    for (size_t i = 1; i < schInputs.size(); ++i)
                    {
                        if (!extraJoined.empty())
                        {
                            extraJoined.push_back(';');
                        }
                        extraJoined += PathToUtf8(std::filesystem::absolute(schInputs[i], ec));
                    }
                    oss << "additional_schematics\n" << extraJoined << '\n';
                }

                std::string payload = oss.str();

                m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_IMPORT_FILE, payload, m_managerFrame);
                const bool schOk = parseImportReply(payload, lixteen::workbench::DocumentKind::Schematic);
                res.schematic_imported = schOk;

                const std::filesystem::path expectedSch = targetDir / PathFromUtf8(projStem + ".kicad_sch");
                if (std::filesystem::exists(expectedSch, ec))
                {
                    res.target_sch_file = expectedSch;
                    res.target_sch_files.push_back(expectedSch);
                }

                std::vector<std::filesystem::path> extraSchFiles;
                for (auto it = std::filesystem::directory_iterator(targetDir, ec);
                     !ec && it != std::filesystem::directory_iterator();
                     it.increment(ec))
                {
                    if (!it->is_regular_file(ec))
                    {
                        continue;
                    }
                    if (extLower(it->path()) != ".kicad_sch")
                    {
                        continue;
                    }
                    if (!res.target_sch_file.empty() &&
                        it->path().filename() == res.target_sch_file.filename())
                    {
                        continue;
                    }
                    extraSchFiles.push_back(it->path());
                }
                std::sort(extraSchFiles.begin(), extraSchFiles.end(), [&](const auto& a, const auto& b)
                {
                    return PathToUtf8(a.filename()) < PathToUtf8(b.filename());
                });
                for (const auto& extra : extraSchFiles)
                {
                    res.target_sch_files.push_back(extra);
                }
                if (res.target_sch_file.empty() && !res.target_sch_files.empty())
                {
                    res.target_sch_file = res.target_sch_files.front();
                }
                res.imported_sch_page_count = static_cast<int>(res.target_sch_files.size());

                if (schOk && aOpenEditors)
                {
                    ActivatePlayer(schPlayer, FRAME_SCH);
                }
                else
                {
                    // Scheme L1 (or failed import): converted schematic files are already saved to
                    // disk by SCH_EDIT_FRAME::importFile; close temporary conversion editor cleanly
                    // so the project mounts in the tree without keeping heavy editors open.
                    schPlayer->Close(true);
                    RefreshImportWindows();
                }
            }
        }
    }

    bool partialPads = false;
    if (!disc.pcb_entry.empty())
    {
        progress.Update(4, wxString::FromUTF8("正在转换 PCB 和封装…"));
        const auto entryDet = lixteen::import::DetectFormatFromFile(disc.pcb_entry);
        const auto effFmt =
            entryDet.magic_confirmed && entryDet.format != lixteen::import::DesignFormat::Unknown
                ? entryDet.format
                : disc.primary_format;
        const PCB_IO_MGR::PCB_FILE_T pcbPlugin = MapPcbImportPlugin(effFmt, disc.pcb_entry);

        partialPads = (effFmt == lixteen::import::DesignFormat::PadsBinary &&
                       pcbPlugin != PCB_IO_MGR::PADS_BINARY);
        if (partialPads)
            appendImportNote(lixteen::workbench::DiagnosticSeverity::Warning, "pads_binary_partial",
                             "PADS 二进制导入需复核",
                             "二进制封装仅为占位，不含焊盘及其网络。旧版器件位置、板框、铺铜和约束可能缺失，请用 PADS ASCII 核对，勿直接投板。",
                             lixteen::workbench::DocumentKind::Pcb);

        if (pcbPlugin != PCB_IO_MGR::PCB_FILE_UNKNOWN)
        {
            if (KIWAY_PLAYER* pcbPlayer = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, true))
            {
                registerLocalLibs(FRAME_PCB_EDITOR, pcbLibFiles,
                                  !commonLibRootDir.empty() ? commonLibRootDir : disc.pcb_entry);

                std::ostringstream oss;
                oss << static_cast<int>(pcbPlugin) << '\n'
                    << PathToUtf8(std::filesystem::absolute(disc.pcb_entry, ec)) << '\n'
                    << "lixteen_managed_import\n1\n"
                    << "lixteen_non_interactive\n1\n"
                    << "lixteen_target_dru_path\n"
                    << PathToUtf8(targetDir / PathFromUtf8(projStem + ".kicad_dru")) << '\n'
                    << IMPORT_PROJ_PROPS::FP_CACHE_NICKNAME << '\n'
                    << SafeUtf8(cacheNick) << '\n';
                if (!disc.altium_project_file.empty())
                {
                    oss << "project_file\n"
                        << PathToUtf8(std::filesystem::absolute(disc.altium_project_file, ec)) << '\n';
                }
                else if (!disc.project_manifest_file.empty())
                {
                    oss << "project_file\n"
                        << PathToUtf8(std::filesystem::absolute(disc.project_manifest_file, ec)) << '\n';
                }
                if (!sourceFpLibsJoined.IsEmpty())
                {
                    oss << IMPORT_PROJ_PROPS::SOURCE_FP_LIBS << '\n'
                        << SafeUtf8(sourceFpLibsJoined) << '\n';
                }
                std::string payload = oss.str();

                m_managerFrame->Kiway().ExpressMail(
                    FRAME_PCB_EDITOR, MAIL_IMPORT_FILE, payload, m_managerFrame);
                const bool pcbOk = parseImportReply(payload, lixteen::workbench::DocumentKind::Pcb);
                res.pcb_imported = pcbOk;

                if (pcbOk)
                {
                    std::string impPayload = "LIXTEEN_AUTO_CALC_IMPEDANCE";
                    m_managerFrame->Kiway().ExpressMail(
                        FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, impPayload, m_managerFrame);
                    if (!aOpenEditors)
                    {
                        std::string savePayload;
                        m_managerFrame->Kiway().ExpressMail(
                            FRAME_PCB_EDITOR, MAIL_PCB_SAVE, savePayload, m_managerFrame);
                    }
                }

                const std::filesystem::path expectedPcb = targetDir / PathFromUtf8(projStem + ".kicad_pcb");
                if (std::filesystem::exists(expectedPcb, ec))
                {
                    res.target_pcb_file = expectedPcb;
                }

                if (pcbOk && aOpenEditors)
                {
                    ActivatePlayer(pcbPlayer, FRAME_PCB_EDITOR);
                }
                else
                {
                    pcbPlayer->Close(true);
                    RefreshImportWindows();
                }
            }
        }
    }

    progress.Update(5, wxString::FromUTF8("正在核对输出和源文件…"));
    const std::string cacheNickUtf8 = SafeUtf8(cacheNick);
    const std::filesystem::path expectedSymLib = targetDir / PathFromUtf8(cacheNickUtf8 + ".kicad_sym");
    if (std::filesystem::exists(expectedSymLib, ec))
    {
        res.cache_sym_lib_file = expectedSymLib;
    }

    const std::filesystem::path expectedFpDir = targetDir / PathFromUtf8(cacheNickUtf8 + ".pretty");
    if (std::filesystem::exists(expectedFpDir, ec) && std::filesystem::is_directory(expectedFpDir, ec))
    {
        res.cache_fp_pretty_dir     = expectedFpDir;
        res.extracted_fp_file_count = CountFilesWithExtension(expectedFpDir, ".kicad_mod");
    }

    const bool anyImported = res.schematic_imported || res.pcb_imported;
    res.ok = anyImported && (primarySchEntry.empty() || res.schematic_imported)
                         && (disc.pcb_entry.empty() || res.pcb_imported);
    if (!anyImported)
        restoreFailedImport();
    const std::string failure = anyImported
        ? (res.schematic_imported ? " 仅原理图导入成功，PCB 导入失败" : " 仅 PCB 导入成功，原理图导入失败")
        : " 导入未产出有效原理图或 PCB";

    const std::string fmtDisplay =
        !disc.display_name.empty()
            ? disc.display_name
            : std::string(lixteen::import::FormatDisplayName(disc.primary_format));
    const std::string doneVerb = partialPads ? " 已部分导入，请核对 PADS 二进制转换警告" :
        aRequest.merge_into_active_project ? " 已合并导入到当前工程" : " 导入完成（自包含工程已保存）";

    appendImportNote(
        res.ok ? lixteen::workbench::DiagnosticSeverity::Info
               : lixteen::workbench::DiagnosticSeverity::Error,
        res.ok && !partialPads ? "import_completed" : (anyImported ? "import_partial" : "import_failed"),
        fmtDisplay + (res.ok ? doneVerb : failure),
        "输出目录: " + PathToUtf8(targetDir));

    m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Import, res.diagnostics);
    const auto impCounts = m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Import);
    AppendSystemConsoleMessage(
        res.ok ? lixteen::workbench::DiagnosticSeverity::Info
               : lixteen::workbench::DiagnosticSeverity::Error,
        res.ok && !partialPads ? "import_completed" : (anyImported ? "import_partial" : "import_failed"),
        fmtDisplay + (res.ok ? doneVerb : failure),
        "输出目录: " + PathToUtf8(targetDir));
    if (!res.ok || impCounts.errors > 0 || impCounts.warnings > 0)
    {
        ShowCheckInspectorPane(4);
    }
    RefreshDiagnosticViews();

    if (anyImported && !res.target_project_file.empty())
    {
        RegisterOrActivateWorkspaceProject(res.target_project_file);
    }
    if (anyImported && !aOpenEditors)
    {
        SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
    }
    m_managerFrame->ReCreateTreePrj();
    SyncAllPlayerTitles();
    SyncWorkbenchTitle();
    SyncToolbarChromeState();

    const auto postSnap = snapshot();
    res.source_files_untouched = (preSnap == postSnap);
    if (res.ok)
        progress.Update(6, wxString::FromUTF8(partialPads ? "已部分导入，请核对转换警告" : "导入完成"));
    return res;
}

void LIXTEEN_WORKBENCH_HOST::PromptSmartImportFile()
{
    if (!m_managerFrame || IsImportInProgress())
    {
        return;
    }

    const wxString wildcard = wxString::FromUTF8(
        "All Supported EDA Formats|*.PrjPcb;*.SchDoc;*.PcbDoc;*.IntLib;*.cspcbdoc;*.cmpcbdoc;*.swpcbdoc;*.epro;*.eprj;*.epro2;*.zip;*.json;*.opj;*.dsn;*.olb;*.brd;*.mcm;*.sip;*.pcb;*.asc;*.txt;*.epf;*.sch;*.csa;*.cpa|"
        "Cadence (OrCAD + Allegro) (*.opj;*.dsn;*.olb;*.brd;*.mcm;*.sip)|*.opj;*.dsn;*.olb;*.brd;*.mcm;*.sip|"
        "Altium Designer (*.PrjPcb;*.SchDoc;*.PcbDoc;*.IntLib)|*.PrjPcb;*.SchDoc;*.PcbDoc;*.IntLib;*.cspcbdoc;*.cmpcbdoc;*.swpcbdoc|"
        "嘉立创 EDA (*.epro;*.eprj;*.epro2;*.zip;*.json)|*.epro;*.eprj;*.epro2;*.zip;*.json|"
        "PADS / EAGLE / CADSTAR (*.pcb;*.asc;*.txt;*.epf;*.sch;*.brd;*.csa;*.cpa)|*.pcb;*.asc;*.txt;*.epf;*.sch;*.brd;*.csa;*.cpa|"
        "All files (*.*)|*.*");

    PromptSmartImportFormat(wildcard);
}

void LIXTEEN_WORKBENCH_HOST::PromptSmartImportFormat(const wxString& aWildcard)
{
    if (!m_managerFrame || IsImportInProgress())
    {
        return;
    }

    wxFileDialog dlg(
        m_managerFrame,
        wxString::FromUTF8("选择要智能识别并导入的设计文件（支持 Ctrl 多选原理图与 PCB 合并导入）"),
        wxEmptyString,
        wxEmptyString,
        aWildcard,
        wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);

    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }

    wxArrayString selected;
    dlg.GetPaths(selected);
    if (selected.IsEmpty())
    {
        return;
    }

    ExternalImportRequest req;
    req.source_paths.reserve(selected.size());
    for (const wxString& item : selected)
    {
        req.source_paths.emplace_back(item.wc_str());
    }
    req.open_editors = false;
    ImportExternalDesignBatch(req);
}

void LIXTEEN_WORKBENCH_HOST::PromptSmartImportDirectory()
{
    if (!m_managerFrame || IsImportInProgress())
    {
        return;
    }

    wxDirDialog dlg(
        m_managerFrame,
        wxString::FromUTF8("选择要一键扫描识别并导入的外部工程目录"),
        wxEmptyString,
        wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);

    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }

    const std::filesystem::path dirPath = std::filesystem::path(dlg.GetPath().wc_str());
    ImportExternalDesign(dirPath, {}, false);
}

void LIXTEEN_WORKBENCH_HOST::PromptMergeIntoActiveProject(const wxString& aPresetTag)
{
    if (!m_managerFrame)
    {
        return;
    }
    if (!m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(
            wxString::FromUTF8("当前没有已打开的活动工程，请先打开目标工程，或直接使用组合导入新建工程。"),
            wxString::FromUTF8("补充导入到当前工程"),
            wxOK | wxICON_INFORMATION,
            m_managerFrame);
        return;
    }
    PromptCombinedImportDialog(aPresetTag, true);
}

void LIXTEEN_WORKBENCH_HOST::PromptCombinedImportDialog(const wxString& aPresetTag,
                                                        bool            aDefaultMergeActive)
{
    if (!m_managerFrame || IsImportInProgress())
    {
        return;
    }

    const bool                       isCadence = (aPresetTag.Lower() == wxS("cadence"));
    const bool                       hasActive = m_managerFrame->IsProjectActive();
    const LIXTEEN_THEME_MODE         themeMode = LixteenGetActiveThemeMode();
    const bool                       dark      = (themeMode == LIXTEEN_THEME_MODE::DARK);
    const lixteen::wb::MacThemePalette pal     = lixteen::wb::GetMacPalette(themeMode);

    const std::filesystem::path activeProPath =
        hasActive ? std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str())
                  : std::filesystem::path{};
    const std::string activeProStem =
        hasActive ? PathToUtf8(activeProPath.stem()) : std::string{};

    const wxString winTitle = isCadence
                                  ? wxString::FromUTF8("Cadence 组合导入（OrCAD 原理图 + Allegro PCB）")
                                  : wxString::FromUTF8("组合导入外部工程（原理图 + PCB 配对合并）");
    const wxString heading = isCadence
                                 ? wxString::FromUTF8("Cadence 组合导入（OrCAD + Allegro）")
                                 : wxString::FromUTF8("组合导入外部工程（原理图 + PCB）");

    wxDialog dlg(m_managerFrame, wxID_ANY, winTitle,
                 wxDefaultPosition,
                 wxSize(m_managerFrame->FromDIP(680), m_managerFrame->FromDIP(490)),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetMinSize(wxSize(dlg.FromDIP(580), dlg.FromDIP(440)));
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetEscapeId(wxID_CANCEL);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, dark);
    LixteenApplyAppWindowIcon(&dlg);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // ---- Header ----
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* hdrCol = new wxBoxSizer(wxVERTICAL);
    auto* titleLbl = new wxStaticText(&dlg, wxID_ANY, heading);
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    titleLbl->SetForegroundColour(pal.textPrimary);
    titleLbl->SetBackgroundColour(pal.chromeBg);
    hdrCol->Add(titleLbl, 0);

    auto* subLbl = new wxStaticText(
        &dlg, wxID_ANY,
        wxString::FromUTF8("可跨文件夹分别选择原理图与 PCB。AD 单文件只导入所选图纸，完整工程请选择 .PrjPcb。"));
    LixteenSetWindowFontRole(subLbl, LIXTEEN_FONT_ROLE::CAPTION);
    subLbl->SetForegroundColour(pal.textSecondary);
    subLbl->SetBackgroundColour(pal.chromeBg);
    hdrCol->Add(subLbl, 0, wxTOP, dlg.FromDIP(3));
    hdrRow->Add(hdrCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    auto* pairBadge = new lixteen::wb::MacStatusBadge(
        &dlg, wxString::FromUTF8("请选择文件"), lixteen::wb::MacBadgeTone::Neutral, true);
    pairBadge->SetBackgroundColour(pal.chromeBg);
    pairBadge->ApplyTheme(dark);
    hdrRow->Add(pairBadge, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));

    // State held by modal
    struct CandidateRow
    {
        std::filesystem::path path;
        wxString              label;
        bool                  is_backup = false;
    };
    std::vector<CandidateRow> schRows;
    std::vector<CandidateRow> pcbRows;
    bool                      schManuallyPicked = false;
    bool                      pcbManuallyPicked = false;
    bool                      projNameEdited    = false;
    bool                      mergeMode         = (aDefaultMergeActive && hasActive);

    auto makeCandidateLabel = [](const std::filesystem::path& p,
                                 bool isTopRecommended,
                                 bool isBackup,
                                 bool isCrossDir) -> wxString
    {
        wxString lbl = PathToWx(p.filename());
        if (isTopRecommended)
        {
            lbl += wxString::FromUTF8("  [自动配对 · 推荐]");
        }
        else if (isBackup)
        {
            lbl += wxString::FromUTF8("  [备份/自动保存]");
        }
        else if (isCrossDir)
        {
            lbl += wxString::FromUTF8("  (") + PathToWx(p.parent_path().filename()) + wxS(")");
        }
        return lbl;
    };

    // ---- Card 1: Schematic ----
    auto* schCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    schCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* schCardSizer = new wxBoxSizer(wxVERTICAL);

    auto* schTitle = new wxStaticText(
        schCard, wxID_ANY,
        isCadence
            ? wxString::FromUTF8("1. 原理图文件（OrCAD Capture *.dsn / *.opj，可选）")
            : wxString::FromUTF8("1. 原理图文件（OrCAD *.dsn / Altium *.SchDoc / *.PrjPcb / PADS / EAGLE，可选）"));
    LixteenSetWindowFontRole(schTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_SEMIBOLD);
    schTitle->SetForegroundColour(pal.textPrimary);
    schTitle->SetBackgroundColour(pal.surfaceBg);
    schCardSizer->Add(schTitle, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* schPickRow = new wxBoxSizer(wxHORIZONTAL);
    auto* schDrop    = new lixteen::wb::MacDropdownButton(schCard, dark, 28);
    schDrop->ApplyMode(themeMode);
    schPickRow->Add(schDrop, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* schBrowseBtn = new lixteen::wb::MacToolbarButton(
        schCard, wxID_ANY, wxString::FromUTF8("浏览原理图..."),
        lixteen::wb::MacIconId::Schematic, lixteen::wb::MacButtonVariant::Capsule);
    schBrowseBtn->SetUseParentBg(true);
    schBrowseBtn->SetMinHeightDip(28);
    schBrowseBtn->ApplyTheme(dark);
    schPickRow->Add(schBrowseBtn, 0, wxALIGN_CENTER_VERTICAL);
    schCardSizer->Add(schPickRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    auto* schInfoLbl = new wxStaticText(
        schCard, wxID_ANY, wxString::FromUTF8("未选择原理图（可留空，仅导入 PCB）"));
    LixteenSetWindowFontRole(schInfoLbl, LIXTEEN_FONT_ROLE::CAPTION);
    schInfoLbl->SetForegroundColour(pal.textSecondary);
    schInfoLbl->SetBackgroundColour(pal.surfaceBg);
    schCardSizer->Add(schInfoLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(10));
    schCard->SetSizer(schCardSizer);
    root->Add(schCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    // ---- Card 2: PCB ----
    auto* pcbCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    pcbCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* pcbCardSizer = new wxBoxSizer(wxVERTICAL);

    auto* pcbTitle = new wxStaticText(
        pcbCard, wxID_ANY,
        isCadence
            ? wxString::FromUTF8("2. PCB 文件（Cadence Allegro *.brd / *.mcm / *.sip，可选）")
            : wxString::FromUTF8("2. PCB 文件（Allegro *.brd / Altium *.PcbDoc / PADS / EAGLE，可选）"));
    LixteenSetWindowFontRole(pcbTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_SEMIBOLD);
    pcbTitle->SetForegroundColour(pal.textPrimary);
    pcbTitle->SetBackgroundColour(pal.surfaceBg);
    pcbCardSizer->Add(pcbTitle, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* pcbPickRow = new wxBoxSizer(wxHORIZONTAL);
    auto* pcbDrop    = new lixteen::wb::MacDropdownButton(pcbCard, dark, 28);
    pcbDrop->ApplyMode(themeMode);
    pcbPickRow->Add(pcbDrop, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* pcbBrowseBtn = new lixteen::wb::MacToolbarButton(
        pcbCard, wxID_ANY, wxString::FromUTF8("浏览 PCB..."),
        lixteen::wb::MacIconId::PcbBoard, lixteen::wb::MacButtonVariant::Capsule);
    pcbBrowseBtn->SetUseParentBg(true);
    pcbBrowseBtn->SetMinHeightDip(28);
    pcbBrowseBtn->ApplyTheme(dark);
    pcbPickRow->Add(pcbBrowseBtn, 0, wxALIGN_CENTER_VERTICAL);
    pcbCardSizer->Add(pcbPickRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    auto* pcbInfoLbl = new wxStaticText(
        pcbCard, wxID_ANY, wxString::FromUTF8("未选择 PCB（可留空，仅导入原理图）"));
    LixteenSetWindowFontRole(pcbInfoLbl, LIXTEEN_FONT_ROLE::CAPTION);
    pcbInfoLbl->SetForegroundColour(pal.textSecondary);
    pcbInfoLbl->SetBackgroundColour(pal.surfaceBg);
    pcbCardSizer->Add(pcbInfoLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(10));
    pcbCard->SetSizer(pcbCardSizer);
    root->Add(pcbCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    // ---- Card 3: Target mode & project name ----
    auto* tgtCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    tgtCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* tgtCardSizer = new wxBoxSizer(wxVERTICAL);

    auto* tgtTopRow = new wxBoxSizer(wxHORIZONTAL);
    auto* tgtTitle  = new wxStaticText(tgtCard, wxID_ANY, wxString::FromUTF8("3. 导入目标"));
    LixteenSetWindowFontRole(tgtTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_SEMIBOLD);
    tgtTitle->SetForegroundColour(pal.textPrimary);
    tgtTitle->SetBackgroundColour(pal.surfaceBg);
    tgtTopRow->Add(tgtTitle, 1, wxALIGN_CENTER_VERTICAL);

    lixteen::wb::MacSegmentedControl* modeSeg = nullptr;
    if (hasActive)
    {
        std::vector<lixteen::wb::MacSegmentedControl::SegmentItem> segs;
        segs.push_back({lixteen::wb::MacIconId::NewProject, wxString::FromUTF8("新建合并工程"), wxEmptyString});
        segs.push_back({lixteen::wb::MacIconId::SmartImport,
                        wxString::FromUTF8("合并到当前工程 (") + wxString::FromUTF8(activeProStem) + wxS(")"),
                        wxEmptyString});
        modeSeg = new lixteen::wb::MacSegmentedControl(tgtCard, wxID_ANY, std::move(segs));
        modeSeg->SetUseParentBg(true);
        modeSeg->SetAccentHighlight(true);
        modeSeg->SetFlexibleWidth(true, 220);
        modeSeg->SetSegmentMetricsDip(110, 26);
        modeSeg->ApplyTheme(dark);
        modeSeg->SetSelectedIndex(mergeMode ? 1 : 0);
        tgtTopRow->Add(modeSeg, 0, wxALIGN_CENTER_VERTICAL);
    }
    tgtCardSizer->Add(tgtTopRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* newProjPanel = new wxPanel(tgtCard, wxID_ANY);
    newProjPanel->SetBackgroundColour(pal.surfaceBg);
    auto* newProjGrid = new wxFlexGridSizer(2, 2, dlg.FromDIP(8), dlg.FromDIP(10));
    newProjGrid->AddGrowableCol(1, 1);

    auto* nameLbl = new wxStaticText(newProjPanel, wxID_ANY, wxString::FromUTF8("合并工程名："));
    LixteenSetWindowFontRole(nameLbl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    nameLbl->SetForegroundColour(pal.textSecondary);
    nameLbl->SetBackgroundColour(pal.surfaceBg);
    auto* nameCtrl = new wxTextCtrl(newProjPanel, wxID_ANY, wxEmptyString);
    LixteenSetWindowFontRole(nameCtrl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    nameCtrl->SetHint(wxString::FromUTF8("自动取原理图或 PCB 文件名"));

    auto* dirLbl = new wxStaticText(newProjPanel, wxID_ANY, wxString::FromUTF8("输出目录（可选）："));
    LixteenSetWindowFontRole(dirLbl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    dirLbl->SetForegroundColour(pal.textSecondary);
    dirLbl->SetBackgroundColour(pal.surfaceBg);
    auto* dirRow  = new wxBoxSizer(wxHORIZONTAL);
    auto* dirCtrl = new wxTextCtrl(newProjPanel, wxID_ANY, wxEmptyString);
    LixteenSetWindowFontRole(dirCtrl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    dirCtrl->SetHint(wxString::FromUTF8("留空则默认保存在源文件同级目录"));
    auto* dirBtn = new lixteen::wb::MacToolbarButton(
        newProjPanel, wxID_ANY, wxString::FromUTF8("选择目录..."),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::Capsule);
    dirBtn->SetUseParentBg(true);
    dirBtn->SetMinHeightDip(26);
    dirBtn->ApplyTheme(dark);
    dirRow->Add(dirCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(6));
    dirRow->Add(dirBtn, 0, wxALIGN_CENTER_VERTICAL);

    newProjGrid->Add(nameLbl, 0, wxALIGN_CENTER_VERTICAL);
    newProjGrid->Add(nameCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
    newProjGrid->Add(dirLbl, 0, wxALIGN_CENTER_VERTICAL);
    newProjGrid->Add(dirRow, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
    newProjPanel->SetSizer(newProjGrid);
    tgtCardSizer->Add(newProjPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(10));

    auto* mergeInfoLbl = new wxStaticText(
        tgtCard, wxID_ANY,
        hasActive
            ? (wxString::FromUTF8("将直接并入当前活动工程：") + PathToWx(activeProPath) +
               wxString::FromUTF8("\n仅替换本次选择的原理图或 PCB，另一半图纸保持不变；已有同名文件将自动备份为 .bak。"))
            : wxString());
    LixteenSetWindowFontRole(mergeInfoLbl, LIXTEEN_FONT_ROLE::CAPTION);
    mergeInfoLbl->SetForegroundColour(pal.textSecondary);
    mergeInfoLbl->SetBackgroundColour(pal.surfaceBg);
    tgtCardSizer->Add(mergeInfoLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(12));
    tgtCard->SetSizer(tgtCardSizer);
    root->Add(tgtCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    root->AddStretchSpacer(1);

    // ---- Footer ----
    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    auto* footerNote = new wxStaticText(
        &dlg, wxID_ANY, wxString::FromUTF8("原文件只读不修改；合并后可直接 F4 交叉定位与 3D 联动"));
    LixteenSetWindowFontRole(footerNote, LIXTEEN_FONT_ROLE::CAPTION);
    footerNote->SetForegroundColour(pal.textSecondary);
    footerNote->SetBackgroundColour(pal.chromeBg);
    btnRow->Add(footerNote, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(30);
    cancelBtn->ApplyTheme(dark);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });

    auto* okBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("一键合并导入"),
        lixteen::wb::MacIconId::SmartImport, lixteen::wb::MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(30);
    okBtn->ApplyTheme(dark);

    btnRow->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(8));
    btnRow->Add(okBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(16));
    dlg.SetSizer(root);

    // Helper lambdas to keep dropdowns & labels synchronized
    auto selectedSchPath = [&]() -> std::filesystem::path
    {
        const int idx = schDrop->GetSelection();
        if (idx >= 0 && static_cast<size_t>(idx) < schRows.size())
        {
            return schRows[static_cast<size_t>(idx)].path;
        }
        return {};
    };
    auto selectedPcbPath = [&]() -> std::filesystem::path
    {
        const int idx = pcbDrop->GetSelection();
        if (idx >= 0 && static_cast<size_t>(idx) < pcbRows.size())
        {
            return pcbRows[static_cast<size_t>(idx)].path;
        }
        return {};
    };

    auto rebuildDropdown = [](lixteen::wb::MacDropdownButton* aDrop,
                              const std::vector<CandidateRow>& aRows,
                              int aSelIdx)
    {
        std::vector<lixteen::wb::MacDropdownOption> opts;
        opts.reserve(aRows.size());
        for (const auto& r : aRows)
        {
            opts.push_back({r.label, wxColour()});
        }
        aDrop->SetOptions(opts);
        if (!opts.empty())
        {
            aDrop->SetSelection(std::clamp(aSelIdx, 0, static_cast<int>(opts.size()) - 1));
        }
    };

    auto syncSummaryUi = [&]()
    {
        const auto schP = selectedSchPath();
        const auto pcbP = selectedPcbPath();

        if (!schP.empty())
        {
            const auto d = lixteen::import::DetectFormatFromFile(schP);
            wxString msg = PathToWx(schP);
            if (d.magic_confirmed)
            {
                msg += wxString::FromUTF8("  ·  已识别: ") +
                       wxString::FromUTF8(std::string(lixteen::import::FormatDisplayName(d.format)));
            }
            schInfoLbl->SetLabel(msg);
        }
        else
        {
            schInfoLbl->SetLabel(wxString::FromUTF8("未选择原理图（可留空，仅导入 PCB）"));
        }

        if (!pcbP.empty())
        {
            const auto d = lixteen::import::DetectFormatFromFile(pcbP);
            wxString msg = PathToWx(pcbP);
            if (d.magic_confirmed)
            {
                msg += wxString::FromUTF8("  ·  已识别: ") +
                       wxString::FromUTF8(std::string(lixteen::import::FormatDisplayName(d.format)));
            }
            pcbInfoLbl->SetLabel(msg);
        }
        else
        {
            pcbInfoLbl->SetLabel(wxString::FromUTF8("未选择 PCB（可留空，仅导入原理图）"));
        }

        if (!schP.empty() && !pcbP.empty())
        {
            pairBadge->SetBadge(wxString::FromUTF8("原理图 + PCB 已配对"), lixteen::wb::MacBadgeTone::Success);
        }
        else if (!schP.empty())
        {
            pairBadge->SetBadge(wxString::FromUTF8("仅原理图"), lixteen::wb::MacBadgeTone::Accent);
        }
        else if (!pcbP.empty())
        {
            pairBadge->SetBadge(wxString::FromUTF8("仅 PCB"), lixteen::wb::MacBadgeTone::Accent);
        }
        else
        {
            pairBadge->SetBadge(wxString::FromUTF8("请选择文件"), lixteen::wb::MacBadgeTone::Neutral);
        }

        if (!projNameEdited)
        {
            const auto basis = !schP.empty() ? schP : pcbP;
            if (!basis.empty())
            {
                nameCtrl->ChangeValue(wxString::FromUTF8(SanitizeUserProjectStem(PathToUtf8(basis.stem()))));
            }
        }

        newProjPanel->Show(!mergeMode);
        mergeInfoLbl->Show(mergeMode && hasActive);
        okBtn->SetLabel(mergeMode
                            ? wxString::FromUTF8("合并导入到当前工程")
                            : ((!schP.empty() && !pcbP.empty())
                                   ? wxString::FromUTF8("一键合并导入")
                                   : wxString::FromUTF8("开始导入")));
        tgtCard->Layout();
        dlg.Layout();
    };

    // Initial empty options
    schRows = {{{}, wxString::FromUTF8("(未选择原理图)"), false}};
    pcbRows = {{{}, wxString::FromUTF8("(未选择 PCB)"), false}};
    rebuildDropdown(schDrop, schRows, 0);
    rebuildDropdown(pcbDrop, pcbRows, 0);

    schDrop->SetOnChanged([&](int) { syncSummaryUi(); });
    pcbDrop->SetOnChanged([&](int) { syncSummaryUi(); });

    nameCtrl->Bind(wxEVT_TEXT, [&](wxCommandEvent& aEvt) {
        projNameEdited = !nameCtrl->GetValue().Trim(true).Trim(false).IsEmpty();
        aEvt.Skip();
    });

    if (modeSeg)
    {
        modeSeg->SetOnChanged([&](int aIdx) {
            mergeMode = (aIdx == 1 && hasActive);
            syncSummaryUi();
        });
    }

    dirBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        wxDirDialog dd(&dlg, wxString::FromUTF8("选择合并后工程的输出文件夹"),
                       dirCtrl->GetValue(), wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
        if (dd.ShowModal() == wxID_OK)
        {
            dirCtrl->SetValue(dd.GetPath());
        }
    });

    schBrowseBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const wxString wc = isCadence
                                ? wxString::FromUTF8(
                                      "OrCAD Capture 原理图 / 工程 (*.dsn;*.opj)|*.dsn;*.opj|"
                                      "全部原理图格式 (*.dsn;*.opj;*.SchDoc;*.PrjPcb;*.asc;*.txt;*.epf;*.sch;*.csa;*.epro;*.eprj;*.epro2;*.zip;*.json)|"
                                      "*.dsn;*.opj;*.SchDoc;*.PrjPcb;*.asc;*.txt;*.epf;*.sch;*.csa;*.epro;*.eprj;*.epro2;*.zip;*.json|"
                                      "All files (*.*)|*.*")
                                : wxString::FromUTF8(
                                      "全部原理图格式 (*.dsn;*.opj;*.SchDoc;*.PrjPcb;*.asc;*.txt;*.epf;*.sch;*.csa;*.epro;*.eprj;*.epro2;*.zip;*.json)|"
                                      "*.dsn;*.opj;*.SchDoc;*.PrjPcb;*.asc;*.txt;*.epf;*.sch;*.csa;*.epro;*.eprj;*.epro2;*.zip;*.json|"
                                      "OrCAD Capture (*.dsn;*.opj)|*.dsn;*.opj|"
                                      "All files (*.*)|*.*");
        wxFileDialog fd(&dlg, wxString::FromUTF8("选择原理图源文件"), wxEmptyString, wxEmptyString,
                        wc, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (fd.ShowModal() != wxID_OK)
        {
            return;
        }
        const std::filesystem::path picked(fd.GetPath().wc_str());
        schManuallyPicked = true;
        schRows.clear();
        schRows.push_back({picked, PathToWx(picked.filename()), false});
        schRows.push_back({{}, wxString::FromUTF8("(不导入原理图，仅导入 PCB)"), false});
        rebuildDropdown(schDrop, schRows, 0);

        // Auto-discover companion PCB candidates if user has not manually locked one
        if (!pcbManuallyPicked &&
            lixteen::import::IsAltiumDocument(lixteen::import::DetectFormatFromFile(picked)))
        {
            pcbRows = {{{}, wxString::FromUTF8("(不导入 PCB，仅导入原理图)"), false}};
            rebuildDropdown(pcbDrop, pcbRows, 0);
        }
        else if (!pcbManuallyPicked)
        {
            const auto cands = lixteen::import::FindCompanionCandidates(
                picked, lixteen::import::ArtifactRole::Pcb);
            pcbRows.clear();
            for (size_t i = 0; i < cands.size(); ++i)
            {
                const bool crossDir = (cands[i].path.parent_path() != picked.parent_path());
                pcbRows.push_back({cands[i].path,
                                   makeCandidateLabel(cands[i].path,
                                                      i == 0 && !cands[i].is_backup_or_autosave,
                                                      cands[i].is_backup_or_autosave,
                                                      crossDir),
                                   cands[i].is_backup_or_autosave});
            }
            if (pcbRows.empty())
            {
                const auto bundleProbe = lixteen::import::DiscoverImportSource(picked);
                if (!bundleProbe.pcb_entry.empty())
                {
                    pcbRows.push_back({bundleProbe.pcb_entry,
                                       makeCandidateLabel(bundleProbe.pcb_entry, true, false, false),
                                       false});
                }
            }
            pcbRows.push_back({{}, wxString::FromUTF8("(不导入 PCB，仅导入原理图)"), false});
            rebuildDropdown(pcbDrop, pcbRows, 0);
        }
        syncSummaryUi();
    });

    pcbBrowseBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const wxString wc = isCadence
                                ? wxString::FromUTF8(
                                      "Cadence Allegro PCB (*.brd;*.mcm;*.sip)|*.brd;*.mcm;*.sip|"
                                      "全部 PCB 格式 (*.brd;*.mcm;*.sip;*.PcbDoc;*.cspcbdoc;*.cmpcbdoc;*.swpcbdoc;*.pcb;*.asc;*.cpa;*.epro;*.eprj;*.epro2;*.zip;*.json)|"
                                      "*.brd;*.mcm;*.sip;*.PcbDoc;*.cspcbdoc;*.cmpcbdoc;*.swpcbdoc;*.pcb;*.asc;*.cpa;*.epro;*.eprj;*.epro2;*.zip;*.json|"
                                      "All files (*.*)|*.*")
                                : wxString::FromUTF8(
                                      "全部 PCB 格式 (*.brd;*.mcm;*.sip;*.PcbDoc;*.cspcbdoc;*.cmpcbdoc;*.swpcbdoc;*.pcb;*.asc;*.cpa;*.epro;*.eprj;*.epro2;*.zip;*.json)|"
                                      "*.brd;*.mcm;*.sip;*.PcbDoc;*.cspcbdoc;*.cmpcbdoc;*.swpcbdoc;*.pcb;*.asc;*.cpa;*.epro;*.eprj;*.epro2;*.zip;*.json|"
                                      "Cadence Allegro (*.brd;*.mcm;*.sip)|*.brd;*.mcm;*.sip|"
                                      "All files (*.*)|*.*");
        wxFileDialog fd(&dlg, wxString::FromUTF8("选择 PCB 源文件"), wxEmptyString, wxEmptyString,
                        wc, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (fd.ShowModal() != wxID_OK)
        {
            return;
        }
        const std::filesystem::path picked(fd.GetPath().wc_str());
        pcbManuallyPicked = true;
        pcbRows.clear();
        pcbRows.push_back({picked, PathToWx(picked.filename()), false});
        pcbRows.push_back({{}, wxString::FromUTF8("(不导入 PCB，仅导入原理图)"), false});
        rebuildDropdown(pcbDrop, pcbRows, 0);

        // Auto-discover companion schematic candidates if user has not manually locked one
        if (!schManuallyPicked &&
            lixteen::import::IsAltiumDocument(lixteen::import::DetectFormatFromFile(picked)))
        {
            schRows = {{{}, wxString::FromUTF8("(不导入原理图，仅导入 PCB)"), false}};
            rebuildDropdown(schDrop, schRows, 0);
        }
        else if (!schManuallyPicked)
        {
            const auto cands = lixteen::import::FindCompanionCandidates(
                picked, lixteen::import::ArtifactRole::Schematic);
            schRows.clear();
            for (size_t i = 0; i < cands.size(); ++i)
            {
                const bool crossDir = (cands[i].path.parent_path() != picked.parent_path());
                schRows.push_back({cands[i].path,
                                   makeCandidateLabel(cands[i].path,
                                                      i == 0 && !cands[i].is_backup_or_autosave,
                                                      cands[i].is_backup_or_autosave,
                                                      crossDir),
                                   cands[i].is_backup_or_autosave});
            }
            if (schRows.empty())
            {
                const auto bundleProbe = lixteen::import::DiscoverImportSource(picked);
                if (!bundleProbe.schematic_entry.empty())
                {
                    schRows.push_back({bundleProbe.schematic_entry,
                                       makeCandidateLabel(bundleProbe.schematic_entry, true, false, false),
                                       false});
                }
            }
            schRows.push_back({{}, wxString::FromUTF8("(不导入原理图，仅导入 PCB)"), false});
            rebuildDropdown(schDrop, schRows, 0);
        }
        syncSummaryUi();
    });

    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        if (selectedSchPath().empty() && selectedPcbPath().empty())
        {
            LixteenShowMessageBox(
                wxString::FromUTF8("请至少选择一个原理图文件或 PCB 文件后再导入。"),
                winTitle, wxOK | wxICON_WARNING, &dlg);
            return;
        }
        dlg.EndModal(wxID_OK);
    });

    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, dark);
    LixteenApplyUiFontToWindowTree(&dlg);
    syncSummaryUi();
    dlg.CentreOnParent();
    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }

    ExternalImportRequest req;
    const auto finalSch = selectedSchPath();
    const auto finalPcb = selectedPcbPath();
    if (!finalSch.empty())
    {
        req.source_paths.push_back(finalSch);
    }
    if (!finalPcb.empty())
    {
        req.source_paths.push_back(finalPcb);
    }
    req.exclude_schematic         = finalSch.empty();
    req.exclude_pcb               = finalPcb.empty();
    req.merge_into_active_project = mergeMode;
    req.backup_existing_on_merge  = true;
    req.open_editors              = false;

    if (!mergeMode)
    {
        req.project_name_override = std::string(nameCtrl->GetValue().Trim(true).Trim(false).ToUTF8());
        const wxString dirText    = dirCtrl->GetValue().Trim(true).Trim(false);
        if (!dirText.IsEmpty())
        {
            req.target_dir_override = std::filesystem::path(dirText.wc_str());
        }
    }

    ImportExternalDesignBatch(req);
}


