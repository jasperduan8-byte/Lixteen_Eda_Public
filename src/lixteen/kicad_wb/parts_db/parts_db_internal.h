#pragma once

#include "kicad_wb/lixteen_parts_db_dialog.h"
#include "kicad_wb/lixteen_datasheet_ai_dialog.h"
#include "kicad_wb/lixteen_footprint_wizard_dialog.h"
#include "kicad_wb/lixteen_lcsc_browser_dialog.h"
#include "kicad_wb/lixteen_lcsc_import_dialog.h"
#include "kicad_wb/lixteen_library_v2_modals.h"
#include "kicad_wb/lixteen_pdf_viewer_dialog.h"
#include "kicad_wb/lixteen_project_lib_ingest_dialog.h"
#include "kicad_wb/lixteen_safe_open.h"
#include "kicad_wb/lixteen_symbol_wizard_dialog.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "kicad_wb/parts_db/parts_preview_internal.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/library/lcsc_importer.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <json_common.h>
#include <wx/app.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/vlbox.h>
#include <wx/weakref.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <thread>

namespace lixteen::wb
{
namespace parts_db_detail
{
using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::StripLibPrefix;
using lixteen::util::TrimAscii;
using lixteen::wb::SafeUtf8;
using lixteen::wb::Wx;
using lixteen::wb::preview_detail::DrawPillBadge;
using lixteen::wb::preview_detail::FormatMm;
using lixteen::wb::preview_detail::LowerAscii;

inline int ParseHintPinCountFromNetlist(std::string_view aNetlist)
{
    if (aNetlist.empty()) return 0;
    const std::size_t      nl      = aNetlist.find('\n');
    const std::string_view line    = (nl == std::string_view::npos) ? aNetlist : aNetlist.substr(0, nl);
    const std::string      trimmed = TrimAscii(line);
    if (trimmed.empty()) return 0;
    int tabs = 0;
    for (const char ch : trimmed)
        if (ch == '\t') ++tabs;
    return tabs + 1;
}

inline std::string ExtractRefPrefix(std::string_view ref)
{
    std::string out;
    for (unsigned char ch : ref)
    {
        if (std::isalpha(ch)) out.push_back(static_cast<char>(std::toupper(ch)));
        else break;
    }
    return out;
}

inline std::string VerifyStatusLabel(std::string_view st)
{
    if (st == "error") return "异常";
    if (st == "unverified") return "待核";
    return "已校";
}

inline MacBadgeTone VerifyBadgeTone(std::string_view st)
{
    if (st == "error") return MacBadgeTone::Danger;
    if (st == "unverified") return MacBadgeTone::Warning;
    return MacBadgeTone::Success;
}

inline std::string ExtractLibNick(std::string_view id)
{
    const std::size_t col = id.find(':');
    return (col == std::string_view::npos) ? std::string() : std::string(id.substr(0, col));
}

}  // namespace parts_db_detail

class CategoryTreeListBox : public wxVListBox
{
public:
    CategoryTreeListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent);
    void RefreshCount();
    void ApplyTheme(bool aDark);

protected:
    wxCoord OnMeasureItem(size_t aN) const override;
    void    OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override;
    void    OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override;

private:
    LIXTEEN_PARTS_DB_DIALOG* m_owner = nullptr;
};

class GlobalSymbolListBox : public wxVListBox
{
public:
    GlobalSymbolListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent);
    void RefreshCount();
    void ApplyTheme(bool aDark);

protected:
    wxCoord OnMeasureItem(size_t) const override;
    void    OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override;
    void    OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override;

private:
    LIXTEEN_PARTS_DB_DIALOG* m_owner = nullptr;
};

class FootprintListBox : public wxVListBox
{
public:
    FootprintListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent);
    void RefreshCount();
    void ApplyTheme(bool aDark);

protected:
    wxCoord OnMeasureItem(size_t) const override;
    void    OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override;
    void    OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override;

private:
    LIXTEEN_PARTS_DB_DIALOG* m_owner = nullptr;
};

class PartsListBox : public wxVListBox
{
public:
    PartsListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent);
    void RefreshCount();
    void ApplyTheme(bool aDark);

protected:
    wxCoord OnMeasureItem(size_t) const override;
    void    OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override;
    void    OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override;

private:
    LIXTEEN_PARTS_DB_DIALOG* m_owner = nullptr;
};

class SchParamsListBox : public wxVListBox
{
public:
    SchParamsListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent);
    void RefreshCount();
    void ApplyTheme(bool aDark);

protected:
    wxCoord OnMeasureItem(size_t) const override;
    void    OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override;
    void    OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override;

private:
    void                     onLeftDown(wxMouseEvent& aEvt);
    LIXTEEN_PARTS_DB_DIALOG* m_owner = nullptr;
};

}  // namespace lixteen::wb