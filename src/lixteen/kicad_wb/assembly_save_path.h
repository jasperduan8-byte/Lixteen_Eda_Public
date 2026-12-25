#pragma once

#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "lixteen/util/fs.h"
#include <wx/filedlg.h>
#include <filesystem>

namespace lixteen::wb
{
// wxFD_OVERWRITE_PROMPT only checks the original name, not the corrected extension.
inline std::filesystem::path AssemblySavePath(wxWindow* parent, const wxFileDialog& dialog,
                                              const wchar_t* extension)
{
    std::filesystem::path path =
        lixteen::util::PathFromUtf8(dialog.GetPath().ToStdString(wxConvUTF8));
    const wxString extWx(extension);
    if (wxString::FromUTF8(lixteen::util::PathToUtf8(path.extension())).CmpNoCase(extWx) == 0)
        return path;

    path.replace_extension(lixteen::util::PathFromUtf8(extWx.ToStdString(wxConvUTF8)));
    std::error_code ec;
    if (std::filesystem::exists(path, ec) || ec)
    {
        SequoiaActionDialogSpec spec;
        spec.title = "确认导出文件名";
        spec.message = "按所选格式保存，是否覆盖以下文件？\n" +
                       lixteen::util::PathToUtf8(path);
        spec.primary_label = "覆盖";
        if (ShowSequoiaActionDialog(parent, spec).action != SequoiaDialogAction::Primary)
            return {};
    }
    return path;
}
} // namespace lixteen::wb
