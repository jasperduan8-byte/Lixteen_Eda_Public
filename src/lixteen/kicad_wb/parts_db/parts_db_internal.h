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
#include <wx/control.h>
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
#include <wx/wupdlock.h>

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

inline bool LooksLikeBareReferenceDesignator(std::string_view s)
{
    if (s.size() < 2 || s.size() > 10) return false;
    std::size_t i = 0;
    while (i < s.size() && std::isalpha(static_cast<unsigned char>(s[i]))) ++i;
    if (i == 0 || i > 4 || i == s.size()) return false;
    while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '?')) ++i;
    return i == s.size();
}

/// Parses Footprint Picker context from:
/// 1) "@LIXTEEN_CTX:{...}" JSON payload (ref, lib_id, value, footprint, pin_count, optional category/fp_filters),
/// 2) Standard KiCad MAIL_SYMBOL_NETLIST ("<pin1>\t<pin2>...\r<fpFilter1> <fpFilter2>...\r"),
/// 3) Bare reference designator or fallback inference from `aInitialFpid` when `aSymbolNetlist` is empty.
inline library::FootprintComponentFilterSpec ParseFootprintPickerContext(
    std::string_view              aInitialFpid,
    std::string_view              aSymbolNetlist,
    const library::PartsDatabase* aDb = nullptr)
{
    std::string              ref;
    std::string              libId;
    std::string              value;
    std::string              curFp = TrimAscii(aInitialFpid);
    std::string              categoryHint;
    int                      pinCount = 0;
    std::vector<std::string> fpFilters;

    const std::string netTrim = TrimAscii(aSymbolNetlist);
    constexpr std::string_view kCtxPrefix = "@LIXTEEN_CTX:";

    if (netTrim.size() >= kCtxPrefix.size() &&
        std::string_view(netTrim).substr(0, kCtxPrefix.size()) == kCtxPrefix)
    {
        const auto j = nlohmann::json::parse(netTrim.substr(kCtxPrefix.size()), nullptr, false);
        if (j.is_object())
        {
            ref          = TrimAscii(j.value("ref", std::string()));
            libId        = TrimAscii(j.value("lib_id", std::string()));
            value        = TrimAscii(j.value("value", std::string()));
            categoryHint = TrimAscii(j.value("category", std::string()));
            const std::string jFp = TrimAscii(j.value("footprint", std::string()));
            if (curFp.empty() && !jFp.empty()) curFp = jFp;
            if (j.contains("pin_count") && j["pin_count"].is_number_integer())
            {
                pinCount = j["pin_count"].get<int>();
            }
            if (j.contains("fp_filters") && j["fp_filters"].is_array())
            {
                for (const auto& item : j["fp_filters"])
                {
                    if (item.is_string())
                    {
                        const std::string tok = TrimAscii(item.get<std::string>());
                        if (!tok.empty()) fpFilters.push_back(tok);
                    }
                }
            }
        }
    }
    else if (!aSymbolNetlist.empty())
    {
        const std::size_t      e1    = aSymbolNetlist.find_first_of("\r\n");
        const std::string_view line1 = (e1 == std::string_view::npos)
                                           ? aSymbolNetlist
                                           : aSymbolNetlist.substr(0, e1);
        std::string_view       line2;
        if (e1 != std::string_view::npos)
        {
            std::size_t s2 = e1 + 1;
            if (aSymbolNetlist[e1] == '\r' && s2 < aSymbolNetlist.size() && aSymbolNetlist[s2] == '\n')
            {
                ++s2;
            }
            const std::size_t e2 = aSymbolNetlist.find_first_of("\r\n", s2);
            line2 = (e2 == std::string_view::npos)
                        ? aSymbolNetlist.substr(s2)
                        : aSymbolNetlist.substr(s2, e2 - s2);
        }

        const std::string l1Trim = TrimAscii(line1);
        if (e1 == std::string_view::npos &&
            l1Trim.find('\t') == std::string::npos &&
            l1Trim.find(' ') == std::string::npos &&
            LooksLikeBareReferenceDesignator(l1Trim))
        {
            ref = l1Trim;
        }
        else if (!l1Trim.empty())
        {
            int tabs = 0;
            for (const char ch : l1Trim)
            {
                if (ch == '\t') ++tabs;
            }
            pinCount = tabs + 1;
        }

        const std::string l2Trim = TrimAscii(line2);
        if (!l2Trim.empty())
        {
            std::string cur;
            for (const char ch : l2Trim)
            {
                if (std::isspace(static_cast<unsigned char>(ch)))
                {
                    if (!cur.empty())
                    {
                        fpFilters.push_back(cur);
                        cur.clear();
                    }
                }
                else
                {
                    cur.push_back(ch);
                }
            }
            if (!cur.empty()) fpFilters.push_back(cur);
        }
    }

    if (pinCount <= 0 && aDb && !libId.empty())
    {
        if (const auto* sym = aDb->FindSymbol(libId); sym && sym->pin_count > 0)
        {
            pinCount = sym->pin_count;
        }
    }

    auto spec = library::InferFootprintComponentFilter(ref, libId, value, curFp, fpFilters, pinCount);
    if (spec.component_kind.empty() && !categoryHint.empty())
    {
        const std::string cLow = LowerAscii(categoryHint);
        if (cLow == "capacitor" || cLow.rfind("capacitor/", 0) == 0) spec.component_kind = "capacitor";
        else if (cLow == "resistor" || cLow.rfind("resistor/", 0) == 0) spec.component_kind = "resistor";
        else if (cLow == "inductor" || cLow.rfind("inductor/", 0) == 0) spec.component_kind = "inductor";
        else if (cLow == "led" || cLow == "discrete/led") spec.component_kind = "led";
        else if (cLow == "diode") spec.component_kind = "diode";
        else if (cLow == "transistor") spec.component_kind = "transistor";
        else if (cLow == "ic" || cLow == "power_ic" || cLow == "mcu_mpu" || cLow == "analog_logic" ||
                 cLow.rfind("power_ic/", 0) == 0 || cLow.rfind("mcu_mpu/", 0) == 0 || cLow.rfind("analog_logic/", 0) == 0)
        {
            spec.component_kind = "ic";
        }
        else if (cLow == "connector" || cLow == "connector_mech" || cLow.rfind("connector_mech/", 0) == 0)
        {
            spec.component_kind = "connector";
        }
        else if (cLow == "crystal_clock" || cLow == "crystal") spec.component_kind = "crystal_clock";
        else if (cLow == "switch_relay") spec.component_kind = "switch_relay";
    }
    return spec;
}

inline int ParseHintPinCountFromNetlist(std::string_view aNetlist)
{
    return ParseFootprintPickerContext({}, aNetlist, nullptr).pin_count;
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