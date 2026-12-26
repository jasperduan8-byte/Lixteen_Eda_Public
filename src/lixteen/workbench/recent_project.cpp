#include <lixteen/workbench/recent_project.h>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl.h>
#endif

namespace lixteen::workbench
{
namespace fs = std::filesystem;

namespace
{
bool SamePath(const fs::path& a, const fs::path& b)
{
    std::error_code ec;
    if (fs::equivalent(a, b, ec))
        return true;
#ifdef _WIN32
    return _wcsicmp(a.lexically_normal().c_str(), b.lexically_normal().c_str()) == 0;
#else
    return a.lexically_normal() == b.lexically_normal();
#endif
}

bool PlainPath(const fs::path& path)
{
#ifdef _WIN32
    const auto attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    std::error_code ec;
    return !fs::is_symlink(path, ec) && !ec;
#endif
}

#ifdef _WIN32
// Reject a non-recycling shell operation, including a fallback to a permanent
// deletion. A partial operation must not be mistaken for complete success.
class RecycleGuard final : public Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink>
{
public:
    size_t recycled = 0;
    IFACEMETHODIMP PreDeleteItem(DWORD flags, IShellItem* item) override
    {
        SFGAOF attrs = 0;
        if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) || !item
            || FAILED(item->GetAttributes(SFGAO_FOLDER | SFGAO_LINK, &attrs))
            || (attrs & (SFGAO_FOLDER | SFGAO_LINK)))
            return E_ABORT;
        return S_OK;
    }

    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT result, IShellItem* recycledItem) override
    {
        if (FAILED(result) || !recycledItem)
            return E_ABORT;
        ++recycled;
        return S_OK;
    }

    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }
};
#endif
} // namespace

RecentProjectPlan PlanRecentProjectRemoval(const fs::path& project, const std::vector<fs::path>& openProjects)
{
    auto blocked = [](const char* why) { return RecentProjectPlan{ {}, {}, why }; };
    if (!project.is_absolute() || project.stem().empty() || project.lexically_normal() != project)
        return blocked("工程路径无效，可仅移除记录。");
#ifdef _WIN32
    if (project.root_name().native().size() != 2 || project.relative_path().native().find(L':') != std::wstring::npos
        || GetDriveTypeW(project.root_path().c_str()) != DRIVE_FIXED)
        return blocked("仅支持本地固定磁盘上的工程。");
    if (_wcsicmp(project.extension().c_str(), L".kicad_pro") != 0)
#else
    if (project.extension() != ".kicad_pro")
#endif
        return blocked("仅支持 .kicad_pro 工程，其他格式可以移除记录。");

    for (const auto& path : openProjects)
        if (!path.empty() && SamePath(project, path))
            return blocked("请先关闭该工程，再删除工程数据。");

    for (fs::path dir = project.parent_path(); dir != dir.root_path(); dir = dir.parent_path())
        if (!PlainPath(dir))
            return blocked("工程目录缺失、无权访问或包含链接。");

    RecentProjectPlan plan;
    plan.project = project;
    // The project file goes last so failures leave a usable history entry.
    for (const char* ext : {".kicad_sch", ".kicad_pcb", ".kicad_prl", ".kicad_dru", ".kicad_pro"})
    {
        const bool primary = std::string_view(ext) == ".kicad_pro";
        const auto file = primary ? project : fs::path(project).replace_extension(ext);
        std::error_code ec;
        fs::path lock = file.parent_path() / "~";
        lock += file.filename();
        lock += ".lck";
        if (fs::exists(lock, ec) || ec)
            return blocked("检测到工程或文档锁，请先关闭相关窗口并核对文件状态。");

        const auto status = fs::symlink_status(file, ec);
        if (status.type() == fs::file_type::not_found)
        {
            if (primary)
                return blocked("工程文件不存在，可仅移除记录。");
            continue;
        }
        if (ec || !fs::is_regular_file(status) || !PlainPath(file) || fs::hard_link_count(file, ec) != 1 || ec)
            return blocked("清单包含链接、目录或无法核对的文件。");

        const auto bytes = fs::file_size(file, ec);
        if (ec)
            return blocked("无法读取工程文件大小。");
        const auto modified = fs::last_write_time(file, ec);
        if (ec)
            return blocked("无法核对工程文件时间。");
        plan.files.push_back({file, bytes, modified});
    }
    return plan;
}

#ifdef __APPLE__
namespace detail
{
bool MoveFileToMacTrash(const std::string& aUtf8Path, std::string& aOutError);
} // namespace detail
#endif
} // namespace lixteen::workbench

namespace lixteen::workbench
{
std::string RecycleRecentProject(const RecentProjectPlan& confirmed,
                                 const std::vector<fs::path>& openProjects, void* ownerWindow)
{
    const auto current = PlanRecentProjectRemoval(confirmed.project, openProjects);
    if (!current.Ready())
        return current.blocked;
    if (!confirmed.Ready() || current.files != confirmed.files)
        return "确认期间文件已变化，请重新核对清单。";

#ifdef _WIN32
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOperation> operation;
    auto guard = Microsoft::WRL::Make<RecycleGuard>();
    constexpr DWORD flags = FOFX_RECYCLEONDELETE | FOFX_ADDUNDORECORD | FOF_WANTNUKEWARNING
                            | FOF_NOERRORUI | FOFX_EARLYFAILURE | FOF_NOCONFIRMATION | FOF_SILENT;
    if (!guard || FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(&operation)))
        || FAILED(operation->SetOperationFlags(flags))
        || (ownerWindow && FAILED(operation->SetOwnerWindow(static_cast<HWND>(ownerWindow)))))
        return "无法启动 Windows 回收站操作。";

    for (const auto& entry : current.files)
    {
        ComPtr<IShellItem> item;
        if (FAILED(SHCreateItemFromParsingName(entry.path.c_str(), nullptr, IID_PPV_ARGS(&item)))
            || FAILED(operation->DeleteItem(item.Get(), guard.Get())))
            return "无法准备回收站操作，未移动文件。";
    }
    BOOL aborted = TRUE;
    if (FAILED(operation->PerformOperations()) || FAILED(operation->GetAnyOperationsAborted(&aborted))
        || aborted || guard->recycled != current.files.size())
        return "操作已取消或未全部完成。已保留最近记录，请核对工程目录与回收站。";
    return {};
#elif defined(__APPLE__)
    (void) ownerWindow;
    size_t moved = 0;
    for (const auto& entry : current.files)
    {
        std::string err;
        if (!detail::MoveFileToMacTrash(entry.path.string(), err))
        {
            if (moved > 0)
            {
                return "部分文件已移到废纸篓，但后续操作失败：" + err
                       + "。已保留最近记录，请核对工程目录与废纸篓。";
            }
            return err.empty() ? "无法将文件移到废纸篓，未移动文件。" : err;
        }
        ++moved;
    }
    return {};
#else
    (void) ownerWindow;
    return "当前平台不支持系统回收站操作。";
#endif
}
} // namespace lixteen::workbench
