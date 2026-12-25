#include <lixteen_perf_scope.h>
#include "kicad_wb/lixteen_editor_bottom_strip.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/fs.h"

#include <json_common.h>
#include <kiway_player.h>
#include <lixteen_snap_runtime.h>
#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/toplevel.h>
#include <wx/weakref.h>

#include <algorithm>
#include <cmath>

namespace lixteen::wb
{

namespace
{

wxFont MakeStripFont(const wxWindow* aWin, const BottomStripMeasureDC& aDc, wxFontWeight aWeight, int aDeltaPt = 0)
{
    const wxFont base = LixteenMakeUiFont(aWeight, static_cast<double>(aDeltaPt) - 0.5);
#ifdef __WXOSX__
    (void)aWin;
    (void)aDc;
    return base;
#else
    if (const auto* fullDc = dynamic_cast<const wxDC*>(&aDc))
    {
        return LixteenScaleFontForMemoryDC(aWin, *fullDc, base);
    }
    return base;
#endif
}

wxColour BlendColours(const wxColour& aA, const wxColour& aB, double aT)
{
    const double t = std::clamp(aT, 0.0, 1.0);
    return wxColour(
        static_cast<unsigned char>(std::lround(aA.Red() + (aB.Red() - aA.Red()) * t)),
        static_cast<unsigned char>(std::lround(aA.Green() + (aB.Green() - aA.Green()) * t)),
        static_cast<unsigned char>(std::lround(aA.Blue() + (aB.Blue() - aA.Blue()) * t)));
}

void DrawChevronArrow(wxGraphicsContext& aGc,
                      double aCx,
                      double aCy,
                      double aSize,
                      bool aRight,
                      const wxColour& aCol)
{
    aGc.SetPen(aGc.CreatePen(
        wxGraphicsPenInfo(aCol, 1.65).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
    const double dx = aSize * 0.28;
    const double dy = aSize * 0.44;
    wxPoint2DDouble pts[3];
    if (aRight)
    {
        pts[0] = wxPoint2DDouble(aCx - dx, aCy - dy);
        pts[1] = wxPoint2DDouble(aCx + dx, aCy);
        pts[2] = wxPoint2DDouble(aCx - dx, aCy + dy);
    }
    else
    {
        pts[0] = wxPoint2DDouble(aCx + dx, aCy - dy);
        pts[1] = wxPoint2DDouble(aCx - dx, aCy);
        pts[2] = wxPoint2DDouble(aCx + dx, aCy + dy);
    }
    aGc.StrokeLines(3, pts);
}

void DrawPlusGlyph(wxGraphicsContext& aGc,
                   double aCx,
                   double aCy,
                   double aArm,
                   const wxColour& aCol)
{
    aGc.SetPen(aGc.CreatePen(wxGraphicsPenInfo(aCol, 1.75).Cap(wxCAP_ROUND)));
    aGc.StrokeLine(aCx - aArm, aCy, aCx + aArm, aCy);
    aGc.StrokeLine(aCx, aCy - aArm, aCx, aCy + aArm);
}

wxString PcbFilterLabel(int aMode)
{
    switch (aMode)
    {
        case 1: return wxString::FromUTF8("常用层");
        case 2: return wxString::FromUTF8("仅铜箔");
        case 3: return wxString::FromUTF8("工艺/机械");
        case 0:
        default: return wxString::FromUTF8("全部层");
    }
}

wxString MakeLoadDocStemDisplay(const wxString& aDocName)
{
    wxString clean = aDocName;
    clean.Trim(true).Trim(false);
    if (clean.IsEmpty())
        return wxString::FromUTF8("图纸");
    if (clean.length() > 26)
        clean = clean.Left(14) + wxString::FromUTF8("…") + clean.Right(9);
    return clean;
}

wxString ResolveLoadStageDisplay(const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap)
{
    if (aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready)
        return wxString::FromUTF8("就绪");

    wxString det = aSnap.detail;
    det.Trim(true).Trim(false);
    const wxString low = det.Lower();

    auto hasAny = [&](std::initializer_list<const char*> tokens) -> bool {
        for (const char* t : tokens)
        {
            if (low.Find(wxString::FromUTF8(t)) != wxNOT_FOUND)
                return true;
        }
        return false;
    };

    if (!det.IsEmpty())
    {
        if (hasAny({"就绪", "完成", "已打开", "ready", "done"}))
            return wxString::FromUTF8("就绪");
        if (hasAny({"覆铜", "铺铜", "多边形", "铜皮", "zone", "fill", "pour", "polygon", "triangul"}))
            return wxString::FromUTF8("恢复覆铜几何");
        if (hasAny({"连通", "飞线", "网络", "connect", "ratsnest", "netlist", "graph", "anchor"}))
            return wxString::FromUTF8("构建连通图");
        if (hasAny({"解析", "读取", "加载", "打开", "图纸", "板卡", "封装", "符号",
                    "read", "pars", "load", "open", "sheet", "symbol", "footprint", "board"}))
        {
            return wxString::FromUTF8("解析图纸");
        }

        // Preserve concise custom Chinese stage text directly when provided by host
        bool hasNonAscii = false;
        for (wxUniChar ch : det)
        {
            if (ch.GetValue() > 127)
            {
                hasNonAscii = true;
                break;
            }
        }
        if (hasNonAscii)
        {
            if (det.length() > 12)
                return det.Left(11) + wxString::FromUTF8("…");
            return det;
        }
    }

    if (aSnap.progress >= 0.72)
        return wxString::FromUTF8("恢复覆铜几何");
    if (aSnap.progress >= 0.38)
        return wxString::FromUTF8("构建连通图");
    return wxString::FromUTF8("解析图纸");
}

void DrawSequoiaFlowerSpinner(wxGraphicsContext& aGc,
                              double             aCx,
                              double             aCy,
                              double             aOuterR,
                              int                aStep,
                              const wxColour&    aBaseCol)
{
    constexpr int    kPetals = 12;
    constexpr double kTwoPi  = 6.28318530717958647692;
    const double     innerR  = std::max(1.8, aOuterR * 0.42);
    const double     strokeW = std::max(1.30, aOuterR * 0.23);
    const int        head    = ((aStep % kPetals) + kPetals) % kPetals;

    for (int i = 0; i < kPetals; ++i)
    {
        const int    trail = (head - i + kPetals) % kPetals;
        const double fade  = std::pow(0.79, static_cast<double>(trail));
        const int    alpha = std::clamp(static_cast<int>(std::lround(248.0 * fade)), 38, 248);
        const double ang   = -1.5707963267948966 + (kTwoPi * static_cast<double>(i)) / kPetals;
        const double cs    = std::cos(ang);
        const double sn    = std::sin(ang);

        const wxColour col(aBaseCol.Red(), aBaseCol.Green(), aBaseCol.Blue(),
                           static_cast<unsigned char>(alpha));
        aGc.SetPen(aGc.CreatePen(wxGraphicsPenInfo(col, strokeW).Cap(wxCAP_ROUND)));
        aGc.StrokeLine(aCx + cs * innerR, aCy + sn * innerR,
                       aCx + cs * aOuterR, aCy + sn * aOuterR);
    }
}

void DrawSequoiaReadyCheckGlyph(wxGraphicsContext& aGc,
                                double             aCx,
                                double             aCy,
                                double             aRadius,
                                const wxColour&    aGreenCol,
                                bool               aDark)
{
    const wxColour softBg(aGreenCol.Red(), aGreenCol.Green(), aGreenCol.Blue(),
                          static_cast<unsigned char>(aDark ? 52 : 34));
    aGc.SetPen(*wxTRANSPARENT_PEN);
    aGc.SetBrush(aGc.CreateBrush(wxBrush(softBg)));
    aGc.DrawEllipse(aCx - aRadius, aCy - aRadius, aRadius * 2.0, aRadius * 2.0);

    wxPoint2DDouble pts[3] = {
        wxPoint2DDouble(aCx - aRadius * 0.44, aCy + aRadius * 0.02),
        wxPoint2DDouble(aCx - aRadius * 0.10, aCy + aRadius * 0.36),
        wxPoint2DDouble(aCx + aRadius * 0.48, aCy - aRadius * 0.32),
    };
    aGc.SetPen(aGc.CreatePen(
        wxGraphicsPenInfo(aGreenCol, std::max(1.55, aRadius * 0.25))
            .Cap(wxCAP_ROUND)
            .Join(wxJOIN_ROUND)));
    aGc.StrokeLines(3, pts);
}

}  // namespace

int MeasureSequoiaBottomLoadPillWidth(wxWindow*                            aWin,
                                      BottomStripMeasureDC&                aDc,
                                      const LIXTEEN_BOTTOM_LOAD_SNAPSHOT&  aSnap)
{
    if (!aWin || (aSnap.phase != LIXTEEN_BOTTOM_LOAD_PHASE::Loading &&
                  aSnap.phase != LIXTEEN_BOTTOM_LOAD_PHASE::Ready))
    {
        return 0;
    }

    const wxFont f = MakeStripFont(aWin, aDc, wxFONTWEIGHT_SEMIBOLD, -1);
    aDc.SetFont(f);

    const wxString stem  = MakeLoadDocStemDisplay(aSnap.docName);
    const wxString stage = ResolveLoadStageDisplay(aSnap);
    // Reserve steady width across multi-stage Loading ("解析图纸 / 构建连通图 / 恢复覆铜几何 100%") so tabs never jitter!
    wxString probe;
    if (aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Loading)
    {
        const wxString stdLongest = stem + wxString::FromUTF8(" · 恢复覆铜几何 100%");
        const wxString curProbe   = stem + wxString::FromUTF8(" · ") + stage + wxString::FromUTF8(" 100%");
        probe = (curProbe.length() > stdLongest.length()) ? curProbe : stdLongest;
    }
    else
    {
        probe = stem + wxString::FromUTF8(" · 就绪");
    }
    int tw = 0, th = 0;
    aDc.GetTextExtent(probe, &tw, &th);
    const int rawW = aWin->FromDIP(28) + tw + aWin->FromDIP(12);
    return std::clamp(rawW,
                      aWin->FromDIP(LixteenScaleUiDip(144)),
                      aWin->FromDIP(LixteenScaleUiDip(324)));
}

void DrawSequoiaBottomLoadPill(wxWindow*                            aWin,
                               wxDC&                                aDc,
                               const wxRect&                        aRect,
                               const LIXTEEN_BOTTOM_LOAD_SNAPSHOT&  aSnap)
{
    if (!aWin || aRect.width <= 0 || aRect.height <= 0 ||
        (aSnap.phase != LIXTEEN_BOTTOM_LOAD_PHASE::Loading &&
         aSnap.phase != LIXTEEN_BOTTOM_LOAD_PHASE::Ready))
    {
        return;
    }

    const MacThemePalette pal     = GetMacPalette(LixteenGetActiveThemeMode());
    const bool            isReady = (aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready);
    const wxColour        greenFg = pal.dark ? wxColour(52, 211, 153) : wxColour(22, 163, 74);
    const wxColour        fillCol = isReady
                                        ? BlendColours(pal.btnCapsuleBg, pal.accentGreenSoftBg, 0.45)
                                        : BlendColours(pal.btnCapsuleBg, pal.accentBlueSoftBg, 0.48);
    const wxColour        rimCol  = isReady
                                        ? BlendColours(pal.btnCapsuleBorder, greenFg, 0.42)
                                        : BlendColours(pal.btnCapsuleBorder, pal.accentBlue, 0.42);
    const double          rad     = static_cast<double>(aWin->FromDIP(6));
    const double          iconCx  = aRect.x + aWin->FromDIP(14);
    const double          iconCy  = aRect.y + aRect.height * 0.5;
    const double          iconR   = static_cast<double>(aWin->FromDIP(6));

    {
        std::unique_ptr<wxGraphicsContext> gc;
        if (auto* memDc = dynamic_cast<wxMemoryDC*>(&aDc))
        {
            gc.reset(wxGraphicsContext::Create(*memDc));
        }
        else if (auto* winDc = dynamic_cast<wxWindowDC*>(&aDc))
        {
            gc.reset(wxGraphicsContext::Create(*winDc));
        }
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rimCol, 1.0)));
            gc->DrawRoundedRectangle(aRect.x + 0.5, aRect.y + 0.5,
                                     aRect.width - 1.0, aRect.height - 1.0, rad);

            if (isReady)
            {
                DrawSequoiaReadyCheckGlyph(*gc, iconCx, iconCy, iconR + 0.5, greenFg, pal.dark);
            }
            else
            {
                DrawSequoiaFlowerSpinner(*gc, iconCx, iconCy, iconR + 0.4,
                                         aSnap.spinnerStep, pal.accentBlue);
            }
        }
    }

    const wxFont f = MakeStripFont(aWin, aDc, wxFONTWEIGHT_SEMIBOLD, -1);
    aDc.SetFont(f);
    aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
    aDc.SetTextForeground(pal.textPrimary);

    const wxString stem  = MakeLoadDocStemDisplay(aSnap.docName);
    const wxString stage = ResolveLoadStageDisplay(aSnap);
    wxString       label;
    if (isReady)
    {
        label = stem + wxString::FromUTF8(" · ") + stage;
    }
    else if (aSnap.progress >= 0.02 && aSnap.progress < 0.995)
    {
        const int pct = std::clamp(static_cast<int>(std::lround(aSnap.progress * 100.0)), 1, 99);
        label = wxString::Format(wxString::FromUTF8("%s · %s %d%%"), stem, stage, pct);
    }
    else
    {
        label = stem + wxString::FromUTF8(" · ") + stage + wxString::FromUTF8("…");
    }

    const int textX = aRect.x + aWin->FromDIP(25);
    const int maxW  = std::max(16, aRect.GetRight() - textX - aWin->FromDIP(7));
    const wxString fitted = wxControl::Ellipsize(label, aDc, wxELLIPSIZE_END, maxW);
    int tw = 0, th = 0;
    aDc.GetTextExtent(fitted, &tw, &th);
    aDc.DrawText(fitted, textX, aRect.y + (aRect.height - th) / 2);
}

LIXTEEN_EDITOR_BOTTOM_STRIP::LIXTEEN_EDITOR_BOTTOM_STRIP(wxWindow* aParent,
                                                         FRAME_T aFrameType,
                                                         LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE),
        m_frameType(aFrameType),
        m_host(aHost),
        m_pollTimer(this),
        m_darkTheme(LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_ARROW));

    Bind(wxEVT_PAINT, &LIXTEEN_EDITOR_BOTTOM_STRIP::onPaint, this);
    Bind(wxEVT_SIZE, &LIXTEEN_EDITOR_BOTTOM_STRIP::onSize, this);
    Bind(wxEVT_MOTION, &LIXTEEN_EDITOR_BOTTOM_STRIP::onMouseMove, this);
    Bind(wxEVT_LEAVE_WINDOW, &LIXTEEN_EDITOR_BOTTOM_STRIP::onMouseLeave, this);
    Bind(wxEVT_LEFT_DOWN, &LIXTEEN_EDITOR_BOTTOM_STRIP::onLeftDown, this);
    Bind(wxEVT_LEFT_DCLICK, &LIXTEEN_EDITOR_BOTTOM_STRIP::onLeftDClick, this);
    Bind(wxEVT_MIDDLE_UP, &LIXTEEN_EDITOR_BOTTOM_STRIP::onMiddleUp, this);
    Bind(wxEVT_RIGHT_UP, &LIXTEEN_EDITOR_BOTTOM_STRIP::onRightUp, this);
    Bind(wxEVT_MOUSEWHEEL, &LIXTEEN_EDITOR_BOTTOM_STRIP::onMouseWheel, this);
    Bind(wxEVT_TIMER, &LIXTEEN_EDITOR_BOTTOM_STRIP::onPollTimer, this, m_pollTimer.GetId());
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt) {
        aEvt.Skip();
        HandleDpiChanged();
    });

    m_pollTimer.Start(120, wxTIMER_CONTINUOUS);
    m_loadSnap = LixteenGetBottomLoadStatusSnapshot();
}

LIXTEEN_EDITOR_BOTTOM_STRIP::~LIXTEEN_EDITOR_BOTTOM_STRIP()
{
    m_pollTimer.Stop();
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    SetBackgroundColour(pal.subBarBg);
    SetForegroundColour(pal.textPrimary);
    Refresh(false);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::HandleDpiChanged()
{
    recomputeLayout();
    Refresh(false);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::OnLoadStatusSnapshot(const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap)
{
    const bool prevActive = (m_loadSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Loading ||
                             m_loadSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready);
    const bool nextActive = (aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Loading ||
                             aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready);
    const bool layoutChanged = (prevActive != nextActive) ||
                               (m_loadSnap.phase != aSnap.phase) ||
                               (m_loadSnap.docName != aSnap.docName);
    m_loadSnap = aSnap;

    if (layoutChanged)
    {
        recomputeLayout();
        Refresh(false);
#ifdef __WXMSW__
        if (IsShownOnScreen())
        {
            if (HWND hwnd = static_cast<HWND>(GetHWND()))
                ::UpdateWindow(hwnd);
        }
#endif
        return;
    }

    if (nextActive && !m_loadStatusRect.IsEmpty())
    {
        wxRect dirty = m_loadStatusRect;
        dirty.Inflate(FromDIP(3), FromDIP(2));
        RefreshRect(dirty, false);
#ifdef __WXMSW__
        if (IsShownOnScreen())
        {
            if (HWND hwnd = static_cast<HWND>(GetHWND()))
                ::UpdateWindow(hwnd);
        }
#endif
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::RefreshContent(bool aForce)
{
    if (!m_host)
        return;

    if (m_frameType == FRAME_SCH)
    {
        rebuildSchematicModel(aForce);
    }
    else if (m_frameType == FRAME_PCB_EDITOR)
    {
        rebuildPcbModel(aForce);
    }
    refreshStatusReadout(aForce);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::refreshStatusReadout(bool aForce)
{
    if (!m_host)
        return;

    LIXTEEN_WORKBENCH_HOST::EditorStatusReadout rd;
    if (!m_host->QueryEditorStatusReadout(m_frameType, rd))
        return;

    wxString coordPart = rd.coords;
    if (!rd.zoom.IsEmpty())
    {
        if (!coordPart.IsEmpty())
            coordPart += wxS("  ") + rd.zoom;
        else
            coordPart = rd.zoom;
    }

    wxString gridPart = rd.grid;
    // Strip redundant leading "grid " / "栅格 " prefix if present so our pill shows clean "栅格 0.50mm"
    if (gridPart.StartsWith(wxS("grid ")))
        gridPart = gridPart.Mid(5);
    else if (gridPart.StartsWith(wxString::FromUTF8("栅格 ")))
        gridPart = gridPart.Mid(3);
    else if (gridPart.StartsWith(wxString::FromUTF8("栅格:")))
        gridPart = gridPart.Mid(3);
    gridPart.Trim(true).Trim(false);
    if (gridPart.IsEmpty() && !rd.units.IsEmpty())
        gridPart = rd.units;
    const wxString gridLabel = gridPart.IsEmpty()
                                   ? wxString::FromUTF8("栅格")
                                   : (wxString::FromUTF8("栅格 ") + gridPart);

    const bool     isPcbSnap  = (m_frameType == FRAME_PCB_EDITOR);
    const auto     snapCfg    = LixteenGetSnapConfig();
    const auto&    snapProf   = isPcbSnap ? snapCfg.pcb : snapCfg.sch;
    const int      snapCnt    = lixteen::contracts::CountEnabledObjectSnaps(snapProf, isPcbSnap);
    const uint64_t snapVer    = LixteenGetSnapConfigVersion();
    const wxString snapLabel  = snapCfg.master_enabled
                                    ? wxString::Format(wxString::FromUTF8("抓取点 · %d"), snapCnt)
                                    : wxString::FromUTF8("抓取点 · 关");

    const wxString key = coordPart + wxS("|") + gridLabel + wxS("|") + snapLabel;
    if (!aForce && key == m_lastStatusKey && snapVer == m_lastSnapVersion)
        return;

    const bool lenChanged = (gridLabel.size() != m_gridDisplay.size()) ||
                            (snapLabel.size() != m_snapDisplay.size()) ||
                            (std::abs(static_cast<int>(coordPart.size()) - static_cast<int>(m_coordDisplay.size())) > 10) ||
                            m_lastStatusKey.IsEmpty();
    const bool onlyCoordsChanged = (!aForce && !lenChanged && !m_coordTextRect.IsEmpty() &&
                                    gridLabel == m_gridDisplay && snapLabel == m_snapDisplay &&
                                    snapVer == m_lastSnapVersion);
    m_lastStatusKey   = key;
    m_lastSnapVersion = snapVer;
    m_snapMasterOn    = snapCfg.master_enabled;
    m_coordDisplay    = coordPart;
    m_snapDisplay     = snapLabel;
    m_gridDisplay     = gridLabel;

    if (lenChanged)
        recomputeLayout();
    if (onlyCoordsChanged)
    {
        wxRect dirty = m_coordTextRect;
        dirty.Inflate(FromDIP(6), FromDIP(2));
        RefreshRect(dirty, false);
    }
    else
    {
        Refresh(false);
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::rebuildSchematicModel(bool aForce)
{
    if (!m_host)
        return;

    const auto allSheets  = m_host->ListActiveProjectSchematics();
    auto       openSheets = m_host->ListActiveProjectOpenSchematics();
    std::string projName  = m_host->ActiveProjectDisplayName();
    if (projName.empty())
        projName = "原理图";
    const int projSlot = m_host->ActiveProjectColorSlot();

    wxString activeSheetPath;
    if (KIWAY_PLAYER* pl = m_host->ActivePlayer())
    {
        if (pl->GetFrameType() == FRAME_SCH)
            activeSheetPath = pl->GetActiveViewFileName();
    }
    if (activeSheetPath.IsEmpty())
    {
        if (const auto* proj = m_host->ActiveWorkspaceProject())
        {
            if (!proj->last_active_sch_file.empty())
                activeSheetPath = PathToWx(proj->last_active_sch_file);
        }
    }
    const wxFileName activeFn(activeSheetPath);

    if (openSheets.empty() && !activeSheetPath.IsEmpty())
    {
        openSheets.emplace_back(activeSheetPath.wc_str());
    }

    const size_t totalCount = std::max(allSheets.size(), openSheets.size());
    std::string  fp = projName + "|" + std::to_string(projSlot) + "|" +
                      std::to_string(totalCount) + "|" + SafeUtf8(activeSheetPath) + "|";
    for (const auto& sp : openSheets)
    {
        fp += lixteen::util::PathToUtf8(sp);
        fp.push_back(';');
    }

    if (!aForce && fp == m_lastSchFingerprint)
        return;

    const bool activeChanged = (fp != m_lastSchFingerprint);
    m_lastSchFingerprint = std::move(fp);
    m_projectLabel       = wxString::FromUTF8(projName);
    m_projectColorSlot   = projSlot;
    m_totalSheetCount    = totalCount;

    m_sheetTabs.clear();
    m_sheetTabs.reserve(openSheets.size());
    bool anyActive = false;
    for (size_t i = 0; i < openSheets.size(); ++i)
    {
        const auto& sp = openSheets[i];
        std::string stem = lixteen::util::PathToUtf8(
            sp.stem().empty() ? sp.filename() : sp.stem());
        const wxFileName fn(PathToWx(sp));
        const bool isAct = !activeSheetPath.IsEmpty() && activeFn.SameAs(fn);
        if (isAct)
            anyActive = true;

        int realIndex1 = static_cast<int>(i + 1);
        for (size_t k = 0; k < allSheets.size(); ++k)
        {
            if (wxFileName(PathToWx(allSheets[k])).SameAs(fn))
            {
                realIndex1 = static_cast<int>(k + 1);
                break;
            }
        }

        SheetTabItem item;
        item.path    = sp;
        item.index1  = realIndex1;
        item.label   = wxString::FromUTF8(stem);
        item.tooltip = wxString::FromUTF8(
            "原理图页 " + std::to_string(realIndex1) + "/" + std::to_string(totalCount) +
            ": " + lixteen::util::PathToUtf8(sp.filename()) +
            "\n左键切换 · 点击 × 或中键关闭此页 · 右键更多\n" + lixteen::util::PathToUtf8(sp));
        item.active  = isAct;
        m_sheetTabs.push_back(std::move(item));
    }
    if (!anyActive && !m_sheetTabs.empty())
        m_sheetTabs.front().active = true;

    recomputeLayout();
    if (activeChanged)
        ensureActiveTabVisible();
    Refresh(false);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::rebuildPcbModel(bool aForce, const nlohmann::json* aReply)
{
    if (!m_host)
        return;

    // Layer commands already return a complete strip snapshot. Only poll the
    // editor if the reply is absent or from an older editor without layers.
    nlohmann::json queried;
    if (!aReply || !aReply->contains("layers") || !(*aReply)["layers"].is_array())
    {
        if (!m_host->QueryPcbLayerStripJson(queried))
            return;
        aReply = &queried;
    }
    const auto& state = *aReply;
    if (!state.is_object() || !state.value("ok", false))
    {
        return;
    }

    const std::string fp = state.dump() + "|f=" + std::to_string(static_cast<int>(m_pcbFilterMode));
    if (!aForce && fp == m_lastPcbFingerprint)
        return;

    const int prevActive = m_pcbActiveLayer;
    m_lastPcbFingerprint = fp;
    m_pcbActiveLayer     = state.value("active_layer_id", 0);
    m_pcbHighContrast    = state.value("high_contrast", false);

    m_allPcbLayers.clear();
    if (state.contains("layers") && state["layers"].is_array())
    {
        for (const auto& lj : state["layers"])
        {
            if (!lj.is_object())
                continue;
            PcbLayerTabItem item;
            item.layerId   = lj.value("id", 0);
            item.copperIdx = lj.value("copper_idx", 0);
            item.rawName   = wxString::FromUTF8(lj.value("name", std::string()));
            item.category  = wxString::FromUTF8(lj.value("cat", std::string("copper")));
            item.visible   = lj.value("visible", true);
            item.active    = lj.value("active", false);
            item.color     = wxColour(
                static_cast<unsigned char>(std::clamp(lj.value("r", 160), 0, 255)),
                static_cast<unsigned char>(std::clamp(lj.value("g", 160), 0, 255)),
                static_cast<unsigned char>(std::clamp(lj.value("b", 160), 0, 255)));

            if (item.copperIdx > 0)
            {
                item.label = wxString::Format(wxS("[%d] %s"), item.copperIdx, item.rawName);
            }
            else
            {
                item.label = item.rawName;
            }
            m_allPcbLayers.push_back(std::move(item));
        }
    }

    // Selection, visibility and colour changes don't change text extents.
    // Check the actual filtered order too: a newly active, otherwise hidden
    // layer can enter or leave the strip even when the layer count is stable.
    auto previous = std::move(m_visiblePcbTabs);
    m_visiblePcbTabs.clear();
    for (const auto& layer : m_allPcbLayers)
    {
        bool keep = true;
        if (m_pcbFilterMode == PcbLayerFilterMode::Common)
        {
            keep = (layer.category == wxS("copper") ||
                    layer.category == wxS("silk_edge") ||
                    layer.active);
        }
        else if (m_pcbFilterMode == PcbLayerFilterMode::CopperOnly)
        {
            keep = (layer.category == wxS("copper") || layer.active);
        }
        else if (m_pcbFilterMode == PcbLayerFilterMode::TechOnly)
        {
            keep = (layer.category != wxS("copper") || layer.active);
        }
        if (keep)
            m_visiblePcbTabs.push_back(layer);
    }

    const bool reuseLayout = !aForce && previous.size() == m_visiblePcbTabs.size() &&
        std::equal(previous.begin(), previous.end(), m_visiblePcbTabs.begin(),
                   [](const auto& oldItem, const auto& newItem) {
                       return oldItem.layerId == newItem.layerId && oldItem.label == newItem.label;
                   });
    if (reuseLayout)
    {
        for (size_t i = 0; i < previous.size(); ++i)
        {
            m_visiblePcbTabs[i].rect = previous[i].rect;
            m_visiblePcbTabs[i].swatchRect = previous[i].swatchRect;
        }
    }
    else
        recomputeLayout();
    if (prevActive != m_pcbActiveLayer)
        ensureActiveTabVisible();
    Refresh(false);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::recomputeLayout()
{
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
        return;

    const int padX    = FromDIP(8);
    const int btnH    = FromDIP(LixteenScaleUiDip(24));
    const int btnY    = std::max(FromDIP(4), (sz.y - btnH - FromDIP(2)) / 2);
    const int gap     = FromDIP(4);
    const int scrollW = FromDIP(LixteenScaleUiDip(22));

    wxInfoDC dc(this);
    const wxFont boldF  = MakeStripFont(this, dc, wxFONTWEIGHT_BOLD, 0);
    const wxFont semiF  = MakeStripFont(this, dc, wxFONTWEIGHT_SEMIBOLD, 0);
    const wxFont smallF = MakeStripFont(this, dc, wxFONTWEIGHT_SEMIBOLD, -1);

    int leftX = padX;
    int rightX = sz.x - padX;
    m_loadStatusRect = wxRect();
    m_gridChipRect   = wxRect();
    m_snapChipRect   = wxRect();
    m_coordTextRect  = wxRect();

    // Far bottom-left non-blocking Sequoia flower load status pill ("xxx 加载中…" / "✓ xxx 已打开")
    const int loadPillW = MeasureSequoiaBottomLoadPillWidth(this, dc, m_loadSnap);
    if (loadPillW > 0 && leftX + loadPillW + FromDIP(120) < rightX)
    {
        m_loadStatusRect = wxRect(leftX, btnY, loadPillW, btnH);
        leftX += loadPillW + FromDIP(6);
    }

    // Far-right unified clickable Grid pill + Object Snap pill + live Coordinates/Zoom readout
    {
        dc.SetFont(smallF);
        const wxString gridTxt = m_gridDisplay.IsEmpty() ? wxString::FromUTF8("栅格") : m_gridDisplay;
        int gw = 0, gh = 0;
        dc.GetTextExtent(gridTxt, &gw, &gh);
        const int gridW = std::clamp(gw + FromDIP(22), FromDIP(LixteenScaleUiDip(60)), FromDIP(LixteenScaleUiDip(156)));
        if (rightX - gridW > leftX + FromDIP(220))
        {
            m_gridChipRect = wxRect(rightX - gridW, btnY, gridW, btnH);
            rightX -= gridW + FromDIP(6);
        }

        const wxString snapTxt = m_snapDisplay.IsEmpty() ? wxString::FromUTF8("抓取点") : m_snapDisplay;
        int sw = 0, sh = 0;
        dc.GetTextExtent(snapTxt, &sw, &sh);
        const int snapW = std::clamp(sw + FromDIP(30), FromDIP(LixteenScaleUiDip(74)), FromDIP(LixteenScaleUiDip(132)));
        if (rightX - snapW > leftX + FromDIP(210))
        {
            m_snapChipRect = wxRect(rightX - snapW, btnY, snapW, btnH);
            rightX -= snapW + FromDIP(6);
        }

        if (!m_coordDisplay.IsEmpty())
        {
            int cw = 0, ch = 0;
            dc.GetTextExtent(m_coordDisplay, &cw, &ch);
            const int minCoordW = FromDIP(LixteenScaleUiDip(206));
            const int maxCoordW = FromDIP(LixteenScaleUiDip(360));
            const int stepPx    = std::max(1, FromDIP(28));
            const int rawW      = std::max(minCoordW, cw + FromDIP(16));
            const int quantW    = minCoordW + ((rawW - minCoordW + stepPx - 1) / stepPx) * stepPx;
            const int coordW    = std::min(quantW, maxCoordW);
            if (rightX - coordW > leftX + FromDIP(240))
            {
                m_coordTextRect = wxRect(rightX - coordW, btnY, coordW, btnH);
                rightX -= coordW + FromDIP(8);
            }
        }
    }

    if (m_frameType == FRAME_SCH)
    {
        // Schematic bottom strip displays ONLY sheet tabs (no redundant left project pill).
        m_leftChipRect = wxRect();

        // Right: [+] button + page counter pill
        const int plusW = FromDIP(LixteenScaleUiDip(24));
        m_rightAction1Rect = wxRect(rightX - plusW, btnY, plusW, btnH);
        rightX -= plusW + gap;

        const size_t totalCnt = std::max(m_totalSheetCount, m_sheetTabs.size());
        const wxString cntTxt = m_sheetTabs.empty()
            ? wxString::FromUTF8("0 页")
            : wxString::Format(wxString::FromUTF8("%zu / %zu 页"), m_sheetTabs.size(), totalCnt);
        dc.SetFont(smallF);
        int cw = 0, ch = 0;
        dc.GetTextExtent(cntTxt, &cw, &ch);
        const int dotExtra = m_sheetTabs.empty() ? 0 : FromDIP(11);
        const int cntW = cw + FromDIP(16) + dotExtra;
        m_rightAction2Rect = wxRect(rightX - cntW, btnY, cntW, btnH);
        rightX -= cntW + FromDIP(6);
    }
    else
    {
        // PCB Left: filter pill ("全部层 ▾")
        dc.SetFont(semiF);
        int fw = 0, fh = 0;
        dc.GetTextExtent(PcbFilterLabel(static_cast<int>(m_pcbFilterMode)), &fw, &fh);
        const int chipW = fw + FromDIP(26);
        m_leftChipRect = wxRect(leftX, btnY, chipW, btnH);
        leftX += chipW + FromDIP(6);

        // PCB Right: [侧栏] dock toggle + [单层] high contrast toggle
        dc.SetFont(smallF);
        int w2 = 0, h2 = 0;
        dc.GetTextExtent(wxString::FromUTF8("侧栏外观"), &w2, &h2);
        const int dockW = w2 + FromDIP(18);
        m_rightAction2Rect = wxRect(rightX - dockW, btnY, dockW, btnH);
        rightX -= dockW + gap;

        int w1 = 0, h1 = 0;
        dc.GetTextExtent(wxString::FromUTF8("单层"), &w1, &h1);
        const int soloW = w1 + FromDIP(22);
        m_rightAction1Rect = wxRect(rightX - soloW, btnY, soloW, btnH);
        rightX -= soloW + FromDIP(6);
    }

    // Measure total natural width of tabs
    int totalW = 0;
    const int tabGap = FromDIP(4);
    if (m_frameType == FRAME_SCH)
    {
        dc.SetFont(boldF);
        const int closeReserve = FromDIP(LixteenScaleUiDip(18));
        for (size_t i = 0; i < m_sheetTabs.size(); ++i)
        {
            const wxString idxTxt = wxString::Format(wxS("%d"), m_sheetTabs[i].index1);
            int iw = 0, ih = 0, lw = 0, lh = 0;
            dc.GetTextExtent(idxTxt, &iw, &ih);
            dc.GetTextExtent(m_sheetTabs[i].label, &lw, &lh);
            const int tw = std::clamp(FromDIP(18) + iw + lw + closeReserve + FromDIP(10),
                                      FromDIP(LixteenScaleUiDip(86)), FromDIP(LixteenScaleUiDip(236)));
            m_sheetTabs[i].rect.width = tw;
            totalW += tw + (i + 1 < m_sheetTabs.size() ? tabGap : 0);
        }
    }
    else
    {
        dc.SetFont(boldF);
        for (size_t i = 0; i < m_visiblePcbTabs.size(); ++i)
        {
            int lw = 0, lh = 0;
            dc.GetTextExtent(m_visiblePcbTabs[i].label, &lw, &lh);
            const int tw = FromDIP(28) + lw + FromDIP(10);
            m_visiblePcbTabs[i].rect.width = tw;
            totalW += tw + (i + 1 < m_visiblePcbTabs.size() ? tabGap : 0);
        }
    }

    m_contentWidthPx = totalW;
    const int availRaw = std::max(0, rightX - leftX);
    m_showScrollBtns = (totalW > availRaw && availRaw > scrollW * 2 + FromDIP(40));

    if (m_showScrollBtns)
    {
        m_scrollLeftRect  = wxRect(leftX, btnY, scrollW, btnH);
        m_scrollRightRect = wxRect(rightX - scrollW, btnY, scrollW, btnH);
        m_viewportRect    = wxRect(leftX + scrollW + gap, btnY,
                                   std::max(0, rightX - leftX - (scrollW + gap) * 2), btnH);
    }
    else
    {
        m_scrollLeftRect  = wxRect();
        m_scrollRightRect = wxRect();
        m_viewportRect    = wxRect(leftX, btnY, availRaw, btnH);
    }

    const int maxScroll = std::max(0, m_contentWidthPx - m_viewportRect.width);
    m_scrollOffsetPx    = std::clamp(m_scrollOffsetPx, 0, maxScroll);

    int x = m_viewportRect.x - m_scrollOffsetPx;
    if (m_frameType == FRAME_SCH)
    {
        const int closeSz = FromDIP(LixteenScaleUiDip(15));
        for (auto& tab : m_sheetTabs)
        {
            const int tw = tab.rect.width;
            tab.rect      = wxRect(x, btnY, tw, btnH);
            tab.closeRect = wxRect(x + tw - closeSz - FromDIP(5),
                                   btnY + (btnH - closeSz) / 2, closeSz, closeSz);
            x += tw + tabGap;
        }
    }
    else
    {
        const int swSz = FromDIP(LixteenScaleUiDip(11));
        for (auto& tab : m_visiblePcbTabs)
        {
            const int tw = tab.rect.width;
            tab.rect       = wxRect(x, btnY, tw, btnH);
            tab.swatchRect = wxRect(x + FromDIP(8), btnY + (btnH - swSz) / 2, swSz, swSz);
            x += tw + tabGap;
        }
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::ensureActiveTabVisible()
{
    if (m_viewportRect.width <= 0)
        return;

    wxRect activeRect;
    if (m_frameType == FRAME_SCH)
    {
        for (const auto& t : m_sheetTabs)
            if (t.active) { activeRect = t.rect; break; }
    }
    else
    {
        for (const auto& t : m_visiblePcbTabs)
            if (t.active) { activeRect = t.rect; break; }
    }

    if (activeRect.IsEmpty())
        return;

    const int relLeft  = activeRect.x - m_viewportRect.x;
    const int relRight = relLeft + activeRect.width;
    if (relLeft < 0)
        scrollTabsBy(relLeft - FromDIP(12));
    else if (relRight > m_viewportRect.width)
        scrollTabsBy(relRight - m_viewportRect.width + FromDIP(12));
}

LIXTEEN_EDITOR_BOTTOM_STRIP::HitResult LIXTEEN_EDITOR_BOTTOM_STRIP::hitTest(const wxPoint& aPos) const
{
    if (m_leftChipRect.Contains(aPos))
        return {HitKind::LeftChip, -1};
    if (m_showScrollBtns && m_scrollLeftRect.Contains(aPos))
        return {HitKind::ScrollLeft, -1};
    if (m_showScrollBtns && m_scrollRightRect.Contains(aPos))
        return {HitKind::ScrollRight, -1};
    if (m_rightAction1Rect.Contains(aPos))
        return {HitKind::RightAction1, -1};
    if (m_rightAction2Rect.Contains(aPos))
        return {HitKind::RightAction2, -1};
    if (m_snapChipRect.Contains(aPos))
        return {HitKind::SnapChip, -1};
    if (m_gridChipRect.Contains(aPos))
        return {HitKind::GridChip, -1};

    if (m_viewportRect.Contains(aPos))
    {
        if (m_frameType == FRAME_SCH)
        {
            for (size_t i = 0; i < m_sheetTabs.size(); ++i)
            {
                if (m_sheetTabs[i].rect.Contains(aPos))
                {
                    wxRect closeHit = m_sheetTabs[i].closeRect;
                    closeHit.Inflate(FromDIP(2), FromDIP(2));
                    if (closeHit.Contains(aPos))
                        return {HitKind::TabClose, static_cast<int>(i)};
                    return {HitKind::TabBody, static_cast<int>(i)};
                }
            }
        }
        else
        {
            for (size_t i = 0; i < m_visiblePcbTabs.size(); ++i)
            {
                if (m_visiblePcbTabs[i].rect.Contains(aPos))
                {
                    wxRect swHit = m_visiblePcbTabs[i].swatchRect;
                    swHit.Inflate(FromDIP(3), FromDIP(4));
                    if (swHit.Contains(aPos))
                        return {HitKind::TabSwatch, static_cast<int>(i)};
                    return {HitKind::TabBody, static_cast<int>(i)};
                }
            }
        }
    }
    return {};
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::scrollTabsBy(int aDeltaPx)
{
    LIXTEEN_PERF_SCOPE perf( "strip.scroll" );
    const int maxScroll = std::max(0, m_contentWidthPx - m_viewportRect.width);
    const int next      = std::clamp(m_scrollOffsetPx + aDeltaPx, 0, maxScroll);
    if (next != m_scrollOffsetPx)
    {
        // A scroll changes neither the font nor the available width. Keep the
        // hit regions in lockstep with their labels without a second GDI pass.
        const int dx = m_scrollOffsetPx - next;
        m_scrollOffsetPx = next;
        for (auto& tab : m_sheetTabs)
        {
            tab.rect.Offset(dx, 0);
            tab.closeRect.Offset(dx, 0);
        }
        for (auto& tab : m_visiblePcbTabs)
        {
            tab.rect.Offset(dx, 0);
            tab.swatchRect.Offset(dx, 0);
        }
        Refresh(false);
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::showFilterOrProjectMenu()
{
    if (!m_host)
        return;

    if (m_frameType == FRAME_SCH)
    {
        m_host->ShowWorkspaceProjectsMenu(this, wxPoint(m_leftChipRect.x, 0));
        return;
    }

    std::vector<LixteenMenuEntry> items;
    wxWeakRef<LIXTEEN_EDITOR_BOTTOM_STRIP> selfWeak(this);
    auto addHdr = [&](const char* aText) {
        LixteenMenuEntry e;
        e.kind  = LixteenMenuEntry::Kind::SectionHeader;
        e.label = wxString::FromUTF8(aText);
        e.tint  = MacSemanticTint::Blue;
        items.push_back(std::move(e));
    };
    auto addFilter = [&](const char* aText, PcbLayerFilterMode aMode) {
        LixteenMenuEntry e;
        e.kind      = LixteenMenuEntry::Kind::Action;
        e.label     = wxString::FromUTF8(aText);
        e.checkable = true;
        e.radio     = true;
        e.checked   = (m_pcbFilterMode == aMode);
        e.action    = [selfWeak, aMode]() {
            if (auto* self = selfWeak.get())
            {
                self->m_pcbFilterMode = aMode;
                self->m_scrollOffsetPx = 0;
                self->rebuildPcbModel(true);
            }
        };
        items.push_back(std::move(e));
    };
    auto addSep = [&]() {
        LixteenMenuEntry s;
        s.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(s));
    };
    auto addAction = [&](const char* aText, MacIconId aIcon, std::function<void()> aFn) {
        LixteenMenuEntry e;
        e.kind   = LixteenMenuEntry::Kind::Action;
        e.label  = wxString::FromUTF8(aText);
        e.icon   = aIcon;
        e.action = std::move(aFn);
        items.push_back(std::move(e));
    };

    addHdr("底栏显示板层范围");
    addFilter("全部启用层 (铜箔 + 丝印 + 阻焊 + 工艺)", PcbLayerFilterMode::AllEnabled);
    addFilter("常用布线层 (铜箔 + 丝印 + 板框)", PcbLayerFilterMode::Common);
    addFilter("仅铜箔走线层", PcbLayerFilterMode::CopperOnly);
    addFilter("仅非铜箔工艺与机械层", PcbLayerFilterMode::TechOnly);
    addSep();
    addAction("显示全部常用层", MacIconId::LayersStack, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->ApplyPcbLayerStripPreset("show_all_common");
            self->RefreshContent(true);
        }
    });
    addAction("仅显示铜箔与板框", MacIconId::RouteTrack, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->ApplyPcbLayerStripPreset("show_copper_only");
            self->RefreshContent(true);
        }
    });
    addAction("切换单层高亮模式 (Shift+S)", MacIconId::HighContrast, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->ApplyPcbLayerStripPreset("toggle_high_contrast");
            self->RefreshContent(true);
        }
    });
    addSep();
    addAction("打开板层与叠构设置...", MacIconId::DesignRules, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->OpenBoardSetupDialog("layers");
    });
    addAction("展开 / 收起左侧 PCB 图层与外观面板", MacIconId::SidebarLeft, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->ToggleActiveLayersPane();
    });
    addAction("隐藏底部板层栏", MacIconId::SidebarBottom, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->SetPcbLayersAtBottom(false);
    });

    ShowLixteenPopupMenu(this, items, wxPoint(m_leftChipRect.x, 0));
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::showSheetContextMenu(int aIndex, const wxPoint& aPos)
{
    if (!m_host || aIndex < 0 || aIndex >= static_cast<int>(m_sheetTabs.size()))
        return;

    const auto sheetPath = m_sheetTabs[static_cast<size_t>(aIndex)].path;
    std::vector<LixteenMenuEntry> items;
    wxWeakRef<LIXTEEN_EDITOR_BOTTOM_STRIP> selfWeak(this);
    auto addAction = [&](const char* aText, MacIconId aIcon, std::function<void()> aFn) {
        LixteenMenuEntry e;
        e.kind   = LixteenMenuEntry::Kind::Action;
        e.label  = wxString::FromUTF8(aText);
        e.icon   = aIcon;
        e.action = std::move(aFn);
        items.push_back(std::move(e));
    };

    addAction("切换到此原理图页", MacIconId::Schematic, [selfWeak, sheetPath]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->NavigateToSchematicSheet(sheetPath);
            self->RefreshContent(true);
        }
    });
    {
        LixteenMenuEntry cl;
        cl.kind        = LixteenMenuEntry::Kind::Action;
        cl.label       = wxString::FromUTF8("关闭此原理图页");
        cl.icon        = MacIconId::DeleteEraser;
        cl.tint        = MacSemanticTint::Red;
        cl.destructive = true;
        cl.action      = [host = m_host, sheetPath]() {
            if (host)
            {
                const auto* act = host->ActiveWorkspaceProject();
                const auto  pf  = act ? act->project_file : std::filesystem::path();
                (void)host->CloseWorkspaceSchematicSheet(pf, sheetPath);
            }
        };
        items.push_back(std::move(cl));
    }
    if (m_sheetTabs.size() > 1)
    {
        addAction("关闭其他原理图页", MacIconId::DeleteEraser, [host = m_host, sheetPath]() {
            if (host)
                (void)host->CloseOtherActiveSchematicSheets(sheetPath);
        });
    }
    addAction("关闭全部原理图页", MacIconId::DeleteEraser, [host = m_host]() {
        if (host)
            (void)host->CloseAllActiveSchematicSheets();
    });
    {
        LixteenMenuEntry sep0;
        sep0.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(sep0);
    }
    addAction("新建原理图页...", MacIconId::DocumentSheet, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->PromptCreateNewSchematicSheet();
    });
    LixteenMenuEntry sep;
    sep.kind = LixteenMenuEntry::Kind::Separator;
    items.push_back(sep);
    addAction("导出全套原理图 PDF...", MacIconId::FabPackage, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->PromptExportSchematicPdf();
    });
    ShowLixteenPopupMenu(this, items, aPos);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::showLayerContextMenu(int aIndex, const wxPoint& aPos)
{
    if (!m_host || aIndex < 0 || aIndex >= static_cast<int>(m_visiblePcbTabs.size()))
        return;

    const auto layer = m_visiblePcbTabs[static_cast<size_t>(aIndex)];
    std::vector<LixteenMenuEntry> items;
    wxWeakRef<LIXTEEN_EDITOR_BOTTOM_STRIP> selfWeak(this);
    auto addAction = [&](const char* aText, MacIconId aIcon, std::function<void()> aFn) {
        LixteenMenuEntry e;
        e.kind   = LixteenMenuEntry::Kind::Action;
        e.label  = wxString::FromUTF8(aText);
        e.icon   = aIcon;
        e.action = std::move(aFn);
        items.push_back(std::move(e));
    };
    auto addSep = [&]() {
        LixteenMenuEntry s;
        s.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(s));
    };

    addAction("设为当前活跃层", MacIconId::LayersStack, [selfWeak, lid = layer.layerId]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->SetPcbActiveLayerById(lid);
            self->RefreshContent(true);
        }
    });
    addAction(layer.visible ? "隐藏该层" : "显示该层", MacIconId::Appearance,
              [selfWeak, lid = layer.layerId]() {
                  if (auto* self = selfWeak.get(); self && self->m_host)
                  {
                      self->m_host->TogglePcbLayerVisibleById(lid);
                      self->RefreshContent(true);
                  }
              });
    addAction("切换单层高亮模式 (Shift+S)", MacIconId::HighContrast, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->ApplyPcbLayerStripPreset("toggle_high_contrast");
            self->RefreshContent(true);
        }
    });
    addSep();
    addAction("显示全部常用层", MacIconId::LayersStack, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->ApplyPcbLayerStripPreset("show_all_common");
            self->RefreshContent(true);
        }
    });
    addAction("仅显示铜箔与板框", MacIconId::RouteTrack, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
        {
            self->m_host->ApplyPcbLayerStripPreset("show_copper_only");
            self->RefreshContent(true);
        }
    });
    addSep();
    addAction("打开板层与叠构设置...", MacIconId::DesignRules, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->OpenBoardSetupDialog("layers");
    });
    addAction("展开 / 收起左侧 PCB 图层与外观面板", MacIconId::SidebarLeft, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->ToggleActiveLayersPane();
    });
    addAction("隐藏底部板层栏", MacIconId::SidebarBottom, [selfWeak]() {
        if (auto* self = selfWeak.get(); self && self->m_host)
            self->m_host->SetPcbLayersAtBottom(false);
    });

    ShowLixteenPopupMenu(this, items, aPos);
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
        return;

    const wxRect updRect = GetUpdateRegion().GetBox();
    auto needsPaint = [&updRect](const wxRect& aRect) -> bool {
        if (aRect.IsEmpty())
            return false;
        if (updRect.IsEmpty())
            return true;
        wxRect padded = aRect;
        padded.Inflate(4, 4);
        return updRect.Intersects(padded);
    };

    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    dc.SetBackground(wxBrush(pal.subBarBg));
    dc.Clear();

    struct StripTextRun
    {
        wxString text;
        wxFont   font;
        wxColour color;
        int      x = 0;
        int      y = 0;
        bool     clipped = false;
    };
    std::vector<StripTextRun> textRuns;

    {
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc)
        return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    // Top 1px crisp hairline separating canvas from bottom bar
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
    gc->StrokeLine(0.0, 0.5, static_cast<double>(sz.x), 0.5);

    const wxFont boldF  = MakeStripFont(this, dc, wxFONTWEIGHT_BOLD, 0);
    const wxFont semiF  = MakeStripFont(this, dc, wxFONTWEIGHT_NORMAL, 0);
    const wxFont smallF = MakeStripFont(this, dc, wxFONTWEIGHT_NORMAL, -1);
    const double rad    = static_cast<double>(FromDIP(6));

    auto measureStrip = [&](const wxFont& aF, const wxString& aTxt, int& aOutW, int& aOutH) {
        dc.SetFont(aF);
        dc.GetTextExtent(aTxt, &aOutW, &aOutH);
    };

    auto drawPillBox = [&](const wxRect& aR, const wxColour& aFill, const wxColour& aBorder, double aRad) {
        if (aR.width <= 0 || aR.height <= 0)
            return;
        gc->SetBrush(gc->CreateBrush(wxBrush(aFill)));
        if (aBorder.IsOk())
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(aBorder, 1.0)));
        else
            gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(aR.x + 0.5, aR.y + 0.5, aR.width - 1.0, aR.height - 1.0, aRad);
    };

    // 1. Left chip (Project name in Schematic / Filter selector in PCB)
    if (needsPaint(m_leftChipRect))
    {
        const bool hov = (m_hoverHit.kind == HitKind::LeftChip);
        drawPillBox(m_leftChipRect, hov ? pal.btnHoverBg : pal.btnCapsuleBg, pal.btnCapsuleBorder, rad);

        if (m_frameType == FRAME_SCH)
        {
            const wxColour dotCol = GetProjectAccentColour(m_projectColorSlot, pal.dark);
            const double   dotD   = FromDIP(6);
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
            gc->DrawEllipse(m_leftChipRect.x + FromDIP(8),
                            m_leftChipRect.y + (m_leftChipRect.height - dotD) * 0.5,
                            dotD, dotD);

            const double textX = m_leftChipRect.x + FromDIP(19);
            const double maxW  = std::max(8.0, m_leftChipRect.GetRight() - textX - FromDIP(6));
            dc.SetFont(semiF);
            wxString lbl = wxControl::Ellipsize(m_projectLabel, dc, wxELLIPSIZE_END, static_cast<int>(maxW));
            int tw = 0, th = 0;
            measureStrip(semiF, lbl, tw, th);
            textRuns.push_back({lbl, semiF, pal.textPrimary,
                                static_cast<int>(std::lround(textX)),
                                static_cast<int>(std::lround(m_leftChipRect.y + (m_leftChipRect.height - th) * 0.5)),
                                false});
        }
        else
        {
            const wxString fLbl = PcbFilterLabel(static_cast<int>(m_pcbFilterMode));
            int tw = 0, th = 0;
            measureStrip(semiF, fLbl, tw, th);
            textRuns.push_back({fLbl, semiF, pal.textPrimary,
                                m_leftChipRect.x + FromDIP(8),
                                static_cast<int>(std::lround(m_leftChipRect.y + (m_leftChipRect.height - th) * 0.5)),
                                false});
            DrawMacChevronDown(*gc,
                               m_leftChipRect.GetRight() - FromDIP(9),
                               m_leftChipRect.y + m_leftChipRect.height * 0.5,
                               FromDIP(3), pal.textToolbarIdle, 1.45);
        }
    }

    // 2. Scroll buttons (< >)
    if (m_showScrollBtns && (needsPaint(m_scrollLeftRect) || needsPaint(m_scrollRightRect)))
    {
        const bool canLeft  = (m_scrollOffsetPx > 0);
        const bool canRight = (m_scrollOffsetPx < std::max(0, m_contentWidthPx - m_viewportRect.width));
        const bool hovL     = (m_hoverHit.kind == HitKind::ScrollLeft) && canLeft;
        const bool hovR     = (m_hoverHit.kind == HitKind::ScrollRight) && canRight;
        drawPillBox(m_scrollLeftRect, hovL ? pal.btnHoverBg : pal.pillSlotBg,
                    hovL ? pal.hairline : wxNullColour, FromDIP(5));
        drawPillBox(m_scrollRightRect, hovR ? pal.btnHoverBg : pal.pillSlotBg,
                    hovR ? pal.hairline : wxNullColour, FromDIP(5));
        const wxColour disabledCol = BlendColours(pal.textSecondary, pal.subBarBg, 0.30);
        DrawChevronArrow(*gc,
                         m_scrollLeftRect.x + m_scrollLeftRect.width * 0.5,
                         m_scrollLeftRect.y + m_scrollLeftRect.height * 0.5,
                         FromDIP(9), false, canLeft ? pal.textPrimary : disabledCol);
        DrawChevronArrow(*gc,
                         m_scrollRightRect.x + m_scrollRightRect.width * 0.5,
                         m_scrollRightRect.y + m_scrollRightRect.height * 0.5,
                         FromDIP(9), true, canRight ? pal.textPrimary : disabledCol);
    }

    // 3. Scrollable Tab Viewport (clipped)
    if (m_viewportRect.width > 0 && needsPaint(m_viewportRect))
    {
        gc->PushState();
        gc->Clip(m_viewportRect.x, 1, m_viewportRect.width, sz.y - 1);

        if (m_frameType == FRAME_SCH)
        {
            for (size_t i = 0; i < m_sheetTabs.size(); ++i)
            {
                const auto& tab = m_sheetTabs[i];
                if (tab.rect.GetRight() < m_viewportRect.x || tab.rect.x > m_viewportRect.GetRight())
                    continue;

                const bool hovBody  = (m_hoverHit.kind == HitKind::TabBody && m_hoverHit.index == static_cast<int>(i));
                const bool hovClose = (m_hoverHit.kind == HitKind::TabClose && m_hoverHit.index == static_cast<int>(i));
                const bool hov      = hovBody || hovClose;
                if (tab.active)
                {
                    drawPillBox(tab.rect, pal.pillActiveBg, pal.pillActiveBorder, rad);
                    // Crisp Apple Blue active indicator along bottom edge
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentBlue)));
                    const double barH = std::max(2.0, static_cast<double>(FromDIP(3)));
                    gc->DrawRoundedRectangle(tab.rect.x + FromDIP(6),
                                             tab.rect.GetBottom() - barH + 0.5,
                                             std::max(8.0, static_cast<double>(tab.rect.width - FromDIP(12))),
                                             barH, barH * 0.5);
                }
                else if (hov)
                {
                    drawPillBox(tab.rect, pal.btnHoverBg, wxNullColour, rad);
                }
                else
                {
                    drawPillBox(tab.rect, pal.pillSlotBg, wxNullColour, rad);
                }

                // Index chip + bold sheet name
                const wxString idxTxt = wxString::Format(wxS("%d"), tab.index1);
                int iw = 0, ih = 0;
                measureStrip(smallF, idxTxt, iw, ih);
                const double idxBoxW = std::max(static_cast<double>(FromDIP(16)),
                                                static_cast<double>(iw + FromDIP(8)));
                const double idxBoxH = FromDIP(16);
                const double idxX    = tab.rect.x + FromDIP(6);
                const double idxY    = tab.rect.y + (tab.rect.height - idxBoxH) * 0.5;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(
                    tab.active ? pal.accentBlueSoftBg : BlendColours(pal.subBarBg, pal.hairline, 0.45))));
                gc->DrawRoundedRectangle(idxX, idxY, idxBoxW, idxBoxH, FromDIP(4));
                textRuns.push_back({idxTxt, smallF, tab.active ? pal.accentBlueSoftFg : pal.textToolbarIdle,
                                    static_cast<int>(std::lround(idxX + (idxBoxW - iw) * 0.5)),
                                    static_cast<int>(std::lround(idxY + (idxBoxH - ih) * 0.5)),
                                    true});

                const double textX = idxX + idxBoxW + FromDIP(5);
                const double maxW  = std::max(8.0, static_cast<double>(tab.closeRect.x - FromDIP(4)) - textX);
                const wxFont& tabF = tab.active ? boldF : semiF;
                dc.SetFont(tabF);
                wxString disp = wxControl::Ellipsize(tab.label, dc, wxELLIPSIZE_END, static_cast<int>(maxW));
                int tw = 0, th = 0;
                measureStrip(tabF, disp, tw, th);
                textRuns.push_back({disp, tabF, tab.active ? pal.textPrimary : pal.textToolbarIdle,
                                    static_cast<int>(std::lround(textX)),
                                    static_cast<int>(std::lround(tab.rect.y + (tab.rect.height - th) * 0.5)),
                                    true});

                // Per-tab inline close ('×') button
                if (!tab.closeRect.IsEmpty() && (tab.active || hov))
                {
                    const wxRect& cr = tab.closeRect;
                    if (hovClose)
                    {
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentRed)));
                        gc->DrawRoundedRectangle(cr.x, cr.y, cr.width, cr.height,
                                                 static_cast<double>(cr.height) * 0.5);
                    }
                    else if (hov)
                    {
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->SetBrush(gc->CreateBrush(wxBrush(
                            pal.dark ? wxColour(255, 255, 255, 24) : wxColour(0, 0, 0, 18))));
                        gc->DrawRoundedRectangle(cr.x, cr.y, cr.width, cr.height,
                                                 static_cast<double>(cr.height) * 0.5);
                    }
                    const double mx  = cr.x + cr.width * 0.5;
                    const double my  = cr.y + cr.height * 0.5;
                    const double arm = FromDIP(2.9);
                    const wxColour xCol = hovClose ? *wxWHITE : pal.textSecondary;
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(xCol, 1.45).Cap(wxCAP_ROUND)));
                    gc->StrokeLine(mx - arm, my - arm, mx + arm, my + arm);
                    gc->StrokeLine(mx + arm, my - arm, mx - arm, my + arm);
                }
            }
        }
        else
        {
            // PCB Colored Layer Tabs (Altium-style × macOS Sequoia)
            for (size_t i = 0; i < m_visiblePcbTabs.size(); ++i)
            {
                const auto& tab = m_visiblePcbTabs[i];
                if (tab.rect.GetRight() < m_viewportRect.x || tab.rect.x > m_viewportRect.GetRight())
                    continue;

                const bool hovBody = (m_hoverHit.kind == HitKind::TabBody && m_hoverHit.index == static_cast<int>(i));
                const bool hovSw   = (m_hoverHit.kind == HitKind::TabSwatch && m_hoverHit.index == static_cast<int>(i));
                const bool hov     = hovBody || hovSw;

                if (tab.active)
                {
                    const wxColour actFill = BlendColours(pal.pillActiveBg, tab.color, pal.dark ? 0.16 : 0.10);
                    const wxColour actRim  = BlendColours(pal.pillActiveBorder, tab.color, 0.55);
                    drawPillBox(tab.rect, actFill, actRim, rad);

                    // Vivid bottom accent bar matching the exact PCB layer color
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(tab.color)));
                    const double barH = static_cast<double>(FromDIP(3));
                    gc->DrawRoundedRectangle(tab.rect.x + FromDIP(4),
                                             tab.rect.GetBottom() - barH + 1.0,
                                             std::max(10.0, static_cast<double>(tab.rect.width - FromDIP(8))),
                                             barH, barH * 0.5);
                }
                else if (hov)
                {
                    drawPillBox(tab.rect, pal.btnHoverBg, pal.hairline, rad);
                }
                else
                {
                    drawPillBox(tab.rect, pal.pillSlotBg, wxNullColour, rad);
                }

                // Color swatch (filled = visible, hollow = hidden)
                const wxRect& swR = tab.swatchRect;
                const double swRad = FromDIP(2.5);
                if (tab.visible)
                {
                    gc->SetBrush(gc->CreateBrush(wxBrush(tab.color)));
                    const wxColour rimCol = hovSw
                        ? pal.textPrimary
                        : (pal.dark ? wxColour(255, 255, 255, 70) : wxColour(0, 0, 0, 55));
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rimCol, hovSw ? 1.4 : 0.9)));
                    gc->DrawRoundedRectangle(swR.x + 0.5, swR.y + 0.5, swR.width - 1.0, swR.height - 1.0, swRad);
                }
                else
                {
                    gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(tab.color, 1.5)));
                    gc->DrawRoundedRectangle(swR.x + 0.75, swR.y + 0.75, swR.width - 1.5, swR.height - 1.5, swRad);
                }

                // Layer name
                const wxColour hiddenCol = pal.textSecondary;
                const wxColour txtCol = tab.active
                    ? pal.textPrimary
                    : (tab.visible ? pal.textToolbarIdle : hiddenCol);
                const wxFont& layerF = tab.active ? boldF : semiF;
                int tw = 0, th = 0;
                measureStrip(layerF, tab.label, tw, th);
                textRuns.push_back({tab.label, layerF, txtCol,
                                    swR.GetRight() + FromDIP(6),
                                    static_cast<int>(std::lround(tab.rect.y + (tab.rect.height - th) * 0.5)),
                                    true});
            }
        }

        gc->PopState();
    }

    // 4. Right controls
    if (m_frameType == FRAME_SCH)
    {
        // Page count pill (green dot + opened / total)
        if (needsPaint(m_rightAction2Rect))
        {
            const size_t totalCnt = std::max(m_totalSheetCount, m_sheetTabs.size());
            const wxString cntTxt = m_sheetTabs.empty()
                ? wxString::FromUTF8("0 页")
                : wxString::Format(wxString::FromUTF8("%zu / %zu 页"), m_sheetTabs.size(), totalCnt);
            const bool hovCnt = (m_hoverHit.kind == HitKind::RightAction2);
            drawPillBox(m_rightAction2Rect, hovCnt ? pal.btnHoverBg : pal.pillSlotBg, pal.hairline, rad);
            int tw = 0, th = 0;
            measureStrip(smallF, cntTxt, tw, th);
            if (!m_sheetTabs.empty())
            {
                const double dotD   = static_cast<double>(FromDIP(6));
                const double dotGap = static_cast<double>(FromDIP(5));
                const double groupW = dotD + dotGap + static_cast<double>(tw);
                const double startX = m_rightAction2Rect.x + (m_rightAction2Rect.width - groupW) * 0.5;
                const wxColour dotCol = pal.dark ? wxColour(52, 211, 153) : wxColour(22, 163, 74);
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
                gc->DrawEllipse(startX,
                                m_rightAction2Rect.y + (m_rightAction2Rect.height - dotD) * 0.5,
                                dotD, dotD);
                textRuns.push_back({cntTxt, smallF, pal.textToolbarIdle,
                                    static_cast<int>(std::lround(startX + dotD + dotGap)),
                                    static_cast<int>(std::lround(m_rightAction2Rect.y + (m_rightAction2Rect.height - th) * 0.5)),
                                    false});
            }
            else
            {
                textRuns.push_back({cntTxt, smallF, pal.textToolbarIdle,
                                    static_cast<int>(std::lround(m_rightAction2Rect.x + (m_rightAction2Rect.width - tw) * 0.5)),
                                    static_cast<int>(std::lround(m_rightAction2Rect.y + (m_rightAction2Rect.height - th) * 0.5)),
                                    false});
            }
        }
        // [+] New sheet button
        if (needsPaint(m_rightAction1Rect))
        {
            const bool hov = (m_hoverHit.kind == HitKind::RightAction1);
            drawPillBox(m_rightAction1Rect, hov ? pal.accentBlueSoftBg : pal.btnCapsuleBg,
                        hov ? pal.accentBlue : pal.btnCapsuleBorder, rad);
            DrawPlusGlyph(*gc,
                          m_rightAction1Rect.x + m_rightAction1Rect.width * 0.5,
                          m_rightAction1Rect.y + m_rightAction1Rect.height * 0.5,
                          FromDIP(4.5), hov ? pal.accentBlueSoftFg : pal.textPrimary);
        }
    }
    else
    {
        // PCB [单层] toggle pill — high-contrast Apple Sequoia active blue tint
        if (needsPaint(m_rightAction1Rect))
        {
            const bool hov   = (m_hoverHit.kind == HitKind::RightAction1);
            const bool isEye = (pal.mode == LIXTEEN_THEME_MODE::EYECARE);
            const wxColour actFill = pal.dark
                                         ? (hov ? wxColour(34, 74, 132) : wxColour(26, 60, 108))
                                         : (isEye ? (hov ? wxColour(186, 215, 242) : wxColour(200, 224, 246))
                                                  : (hov ? wxColour(200, 226, 255) : wxColour(216, 235, 255)));
            const wxColour actRim  = pal.dark
                                         ? wxColour(82, 160, 248)
                                         : (isEye ? wxColour(78, 146, 214) : wxColour(82, 156, 245));
            const wxColour actFg   = pal.dark
                                         ? wxColour(238, 246, 255)
                                         : (isEye ? wxColour(8, 56, 136) : wxColour(0, 58, 150));
            const wxColour fill = m_pcbHighContrast
                ? actFill
                : (hov ? pal.btnHoverBg : pal.btnCapsuleBg);
            const wxColour rim  = m_pcbHighContrast ? actRim : pal.btnCapsuleBorder;
            const wxColour fg   = m_pcbHighContrast ? actFg : pal.textPrimary;
            drawPillBox(m_rightAction1Rect, fill, rim, rad);
            const wxString txt = wxString::FromUTF8("单层");
            const wxFont& f1 = m_pcbHighContrast ? boldF : smallF;
            int tw = 0, th = 0;
            measureStrip(f1, txt, tw, th);
            textRuns.push_back({txt, f1, fg,
                                static_cast<int>(std::lround(m_rightAction1Rect.x + (m_rightAction1Rect.width - tw) * 0.5)),
                                static_cast<int>(std::lround(m_rightAction1Rect.y + (m_rightAction1Rect.height - th) * 0.5)),
                                false});
        }
        // PCB [侧栏外观] dock toggle pill
        if (needsPaint(m_rightAction2Rect))
        {
            const bool hov = (m_hoverHit.kind == HitKind::RightAction2);
            drawPillBox(m_rightAction2Rect, hov ? pal.btnHoverBg : pal.btnCapsuleBg,
                        pal.btnCapsuleBorder, rad);
            const wxString txt = wxString::FromUTF8("侧栏外观");
            int tw = 0, th = 0;
            measureStrip(smallF, txt, tw, th);
            textRuns.push_back({txt, smallF, pal.textPrimary,
                                static_cast<int>(std::lround(m_rightAction2Rect.x + (m_rightAction2Rect.width - tw) * 0.5)),
                                static_cast<int>(std::lround(m_rightAction2Rect.y + (m_rightAction2Rect.height - th) * 0.5)),
                                false});
        }
    }

    // 5. Unified Coordinates / Zoom readout + Clickable Grid selector pill
    if (needsPaint(m_coordTextRect) && !m_coordDisplay.IsEmpty())
    {
        // Subtle vertical divider separating actions from coordinates/grid
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        const double divX = static_cast<double>(m_coordTextRect.x - FromDIP(4)) + 0.5;
        gc->StrokeLine(divX, m_coordTextRect.y + FromDIP(3), divX, m_coordTextRect.GetBottom() - FromDIP(3));

        dc.SetFont(smallF);
        wxString fitted = wxControl::Ellipsize(m_coordDisplay, dc, wxELLIPSIZE_END, m_coordTextRect.width - FromDIP(4));
        int tw = 0, th = 0;
        measureStrip(smallF, fitted, tw, th);
        textRuns.push_back({fitted, smallF, pal.textToolbarIdle,
                            m_coordTextRect.x + std::max(0, (m_coordTextRect.width - tw) / 2),
                            static_cast<int>(std::lround(m_coordTextRect.y + (m_coordTextRect.height - th) * 0.5)),
                            false});
    }
    if (needsPaint(m_snapChipRect))
    {
        const bool hov = (m_hoverHit.kind == HitKind::SnapChip);
        drawPillBox(m_snapChipRect, hov ? pal.btnHoverBg : pal.btnCapsuleBg,
                    hov ? pal.accentBlue : pal.btnCapsuleBorder, rad);

        const double dotD = static_cast<double>(FromDIP(6));
        const double dotX = m_snapChipRect.x + FromDIP(8);
        const double dotY = m_snapChipRect.y + (m_snapChipRect.height - dotD) * 0.5;
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(gc->CreateBrush(wxBrush(m_snapMasterOn ? pal.accentBlue : pal.textSecondary)));
        gc->DrawEllipse(dotX, dotY, dotD, dotD);

        const wxString snapTxt = m_snapDisplay.IsEmpty() ? wxString::FromUTF8("抓取点") : m_snapDisplay;
        dc.SetFont(smallF);
        wxString fitted = wxControl::Ellipsize(snapTxt, dc, wxELLIPSIZE_END,
                                               std::max(12, m_snapChipRect.width - FromDIP(28)));
        int tw = 0, th = 0;
        measureStrip(smallF, fitted, tw, th);
        textRuns.push_back({fitted, smallF, m_snapMasterOn ? pal.textPrimary : pal.textSecondary,
                            static_cast<int>(std::lround(dotX + dotD + FromDIP(5))),
                            static_cast<int>(std::lround(m_snapChipRect.y + (m_snapChipRect.height - th) * 0.5)),
                            false});
        DrawMacChevronDown(*gc,
                           m_snapChipRect.GetRight() - FromDIP(8),
                           m_snapChipRect.y + m_snapChipRect.height * 0.5,
                           FromDIP(3), pal.textToolbarIdle, 1.45);
    }
    if (needsPaint(m_gridChipRect))
    {
        const bool hov = (m_hoverHit.kind == HitKind::GridChip);
        drawPillBox(m_gridChipRect, hov ? pal.btnHoverBg : pal.btnCapsuleBg,
                    pal.btnCapsuleBorder, rad);
        const wxString gridTxt = m_gridDisplay.IsEmpty() ? wxString::FromUTF8("栅格") : m_gridDisplay;
        dc.SetFont(smallF);
        wxString fitted = wxControl::Ellipsize(gridTxt, dc, wxELLIPSIZE_END,
                                               std::max(12, m_gridChipRect.width - FromDIP(18)));
        int tw = 0, th = 0;
        measureStrip(smallF, fitted, tw, th);
        textRuns.push_back({fitted, smallF, pal.textPrimary,
                            m_gridChipRect.x + FromDIP(7),
                            static_cast<int>(std::lround(m_gridChipRect.y + (m_gridChipRect.height - th) * 0.5)),
                            false});
        DrawMacChevronDown(*gc,
                           m_gridChipRect.GetRight() - FromDIP(8),
                           m_gridChipRect.y + m_gridChipRect.height * 0.5,
                           FromDIP(3), pal.textToolbarIdle, 1.45);
    }
    }

    dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
    const wxRect vpClip(m_viewportRect.x, 1, std::max(0, m_viewportRect.width), std::max(0, sz.y - 1));
    for (const auto& run : textRuns)
    {
        if (run.clipped && vpClip.width > 0)
            dc.SetClippingRegion(vpClip);
        dc.SetFont(run.font);
        dc.SetTextForeground(run.color);
        dc.DrawText(run.text, run.x, run.y);
        if (run.clipped && vpClip.width > 0)
            dc.DestroyClippingRegion();
    }

    if (needsPaint(m_loadStatusRect))
    {
        DrawSequoiaBottomLoadPill(this, dc, m_loadStatusRect, m_loadSnap);
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onSize(wxSizeEvent& aEvt)
{
    recomputeLayout();
    Refresh(false);
    aEvt.Skip();
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onMouseMove(wxMouseEvent& aEvt)
{
    const HitResult hit = hitTest(aEvt.GetPosition());
    if (hit.kind != m_hoverHit.kind || hit.index != m_hoverHit.index)
    {
        m_hoverHit = hit;
        SetCursor(hit.kind != HitKind::None ? wxCursor(wxCURSOR_HAND) : wxCursor(wxCURSOR_ARROW));

        wxString tip;
        if (hit.kind == HitKind::SnapChip)
        {
            tip = wxString::FromUTF8("对象抓取点设置（左键展开配置浮窗 · 右键快速开关 · 按住 Alt 临时屏蔽）");
        }
        else if (hit.kind == HitKind::GridChip)
        {
            tip = wxString::FromUTF8("点击快速切换画布栅格（已将坐标与栅格整合至底栏，释放画布高度）");
        }
        else if (m_frameType == FRAME_SCH)
        {
            if (hit.kind == HitKind::LeftChip)
                tip = wxString::FromUTF8("点击切换工作区项目或快速跳转图纸");
            else if (hit.kind == HitKind::RightAction1)
                tip = wxString::FromUTF8("在当前项目新建原理图页");
            else if (hit.kind == HitKind::RightAction2)
                tip = wxString::FromUTF8("点击展开项目全部原理图页，按需打开或关闭图纸");
            else if (hit.kind == HitKind::TabClose && hit.index >= 0 &&
                     hit.index < static_cast<int>(m_sheetTabs.size()))
                tip = wxString::FromUTF8("关闭此原理图页（中键也可关闭；仅关闭图纸，不关闭工程）");
            else if (hit.kind == HitKind::TabBody && hit.index >= 0 &&
                     hit.index < static_cast<int>(m_sheetTabs.size()))
                tip = m_sheetTabs[static_cast<size_t>(hit.index)].tooltip;
        }
        else
        {
            if (hit.kind == HitKind::LeftChip)
                tip = wxString::FromUTF8("筛选底部板层显示范围 / 快速层预设");
            else if (hit.kind == HitKind::RightAction1)
                tip = wxString::FromUTF8("切换单层高亮模式 (Shift+S)");
            else if (hit.kind == HitKind::RightAction2)
                tip = wxString::FromUTF8("展开 / 收起左侧 PCB 图层与外观面板（可与底部层栏同时显示）");
            else if ((hit.kind == HitKind::TabBody || hit.kind == HitKind::TabSwatch) &&
                     hit.index >= 0 && hit.index < static_cast<int>(m_visiblePcbTabs.size()))
            {
                const auto& l = m_visiblePcbTabs[static_cast<size_t>(hit.index)];
                tip = wxString::Format(
                    wxString::FromUTF8("%s（%s）\n左键切换活跃层 · 点击色块显隐 · 双击单层模式 · 右键更多"),
                    l.label,
                    wxString::FromUTF8(l.visible ? "当前可见" : "当前已隐藏"));
            }
        }
        if (tip != m_lastTooltip)
        {
            m_lastTooltip = tip;
            SetToolTip(tip);
        }
        Refresh(false);
    }
    aEvt.Skip();
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onMouseLeave(wxMouseEvent& aEvt)
{
    if (m_hoverHit.kind != HitKind::None)
    {
        m_hoverHit = {};
        SetCursor(wxCursor(wxCURSOR_ARROW));
        Refresh(false);
    }
    aEvt.Skip();
}


void LIXTEEN_EDITOR_BOTTOM_STRIP::onLeftDown(wxMouseEvent& aEvt)
{
    LIXTEEN_PERF_SCOPE perf( "strip.click" );
    if (!m_host)
        return;

    const HitResult hit = hitTest(aEvt.GetPosition());
    switch (hit.kind)
    {
        case HitKind::LeftChip:
            showFilterOrProjectMenu();
            break;
        case HitKind::ScrollLeft:
            scrollTabsBy(-FromDIP(140));
            break;
        case HitKind::ScrollRight:
            scrollTabsBy(+FromDIP(140));
            break;
        case HitKind::TabClose:
            if (m_frameType == FRAME_SCH && hit.index >= 0 &&
                hit.index < static_cast<int>(m_sheetTabs.size()))
            {
                const auto sp   = m_sheetTabs[static_cast<size_t>(hit.index)].path;
                const auto* act = m_host->ActiveWorkspaceProject();
                const auto pf   = act ? act->project_file : std::filesystem::path();
                auto* host      = m_host;
                if (wxTheApp)
                {
                    wxTheApp->CallAfter([host, pf, sp]()
                    {
                        if (host)
                            (void)host->CloseWorkspaceSchematicSheet(pf, sp);
                    });
                }
                else
                {
                    (void)host->CloseWorkspaceSchematicSheet(pf, sp);
                }
            }
            break;
        case HitKind::TabSwatch:
            if (m_frameType == FRAME_PCB_EDITOR && hit.index >= 0 &&
                hit.index < static_cast<int>(m_visiblePcbTabs.size()))
            {
                const int lid = m_visiblePcbTabs[static_cast<size_t>(hit.index)].layerId;
                nlohmann::json state;
                m_host->TogglePcbLayerVisibleById(lid, &state);
                rebuildPcbModel(false, &state);
                refreshStatusReadout(false);
            }
            break;
        case HitKind::TabBody:
            if (m_frameType == FRAME_SCH && hit.index >= 0 &&
                hit.index < static_cast<int>(m_sheetTabs.size()))
            {
                const auto sp = m_sheetTabs[static_cast<size_t>(hit.index)].path;
                m_host->NavigateToSchematicSheet(sp);
                RefreshContent(true);
            }
            else if (m_frameType == FRAME_PCB_EDITOR && hit.index >= 0 &&
                     hit.index < static_cast<int>(m_visiblePcbTabs.size()))
            {
                const int lid = m_visiblePcbTabs[static_cast<size_t>(hit.index)].layerId;
                nlohmann::json state;
                m_host->SetPcbActiveLayerById(lid, &state);
                rebuildPcbModel(false, &state);
                refreshStatusReadout(false);
            }
            break;
        case HitKind::RightAction1:
            if (m_frameType == FRAME_SCH)
            {
                m_host->PromptCreateNewSchematicSheet();
            }
            else
            {
                nlohmann::json state;
                m_host->ApplyPcbLayerStripPreset("toggle_high_contrast", &state);
                rebuildPcbModel(false, &state);
                refreshStatusReadout(false);
            }
            break;
        case HitKind::RightAction2:
            if (m_frameType == FRAME_SCH)
            {
                m_host->ShowProjectGroupedDocumentMenu(
                    this, wxPoint(m_rightAction2Rect.x, 0));
            }
            else
            {
                m_host->ToggleActiveLayersPane();
            }
            break;
        case HitKind::SnapChip:
            m_host->ShowEditorSnapPopover(m_frameType, this, wxPoint(m_snapChipRect.x, 0));
            break;
        case HitKind::GridChip:
            m_host->ShowEditorGridPickerMenu(m_frameType, this, wxPoint(m_gridChipRect.x, 0));
            break;
        case HitKind::None:
        default:
            break;
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onLeftDClick(wxMouseEvent& aEvt)
{
    if (!m_host || m_frameType != FRAME_PCB_EDITOR)
        return;

    const HitResult hit = hitTest(aEvt.GetPosition());
    if (hit.kind == HitKind::TabBody && hit.index >= 0 &&
        hit.index < static_cast<int>(m_visiblePcbTabs.size()))
    {
        const int lid = m_visiblePcbTabs[static_cast<size_t>(hit.index)].layerId;
        m_host->SetPcbActiveLayerById(lid);
        m_host->ApplyPcbLayerStripPreset("toggle_high_contrast");
        RefreshContent(true);
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onMiddleUp(wxMouseEvent& aEvt)
{
    if (!m_host || m_frameType != FRAME_SCH)
        return;

    const HitResult hit = hitTest(aEvt.GetPosition());
    if ((hit.kind == HitKind::TabBody || hit.kind == HitKind::TabClose) &&
        hit.index >= 0 && hit.index < static_cast<int>(m_sheetTabs.size()))
    {
        const auto  sp   = m_sheetTabs[static_cast<size_t>(hit.index)].path;
        const auto* act  = m_host->ActiveWorkspaceProject();
        const auto  pf   = act ? act->project_file : std::filesystem::path();
        auto*       host = m_host;
        if (wxTheApp)
        {
            wxTheApp->CallAfter([host, pf, sp]()
            {
                if (host)
                    (void)host->CloseWorkspaceSchematicSheet(pf, sp);
            });
        }
        else
        {
            (void)host->CloseWorkspaceSchematicSheet(pf, sp);
        }
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onRightUp(wxMouseEvent& aEvt)
{
    const HitResult hit = hitTest(aEvt.GetPosition());
    if (hit.kind == HitKind::SnapChip && m_host)
    {
        auto cfg = LixteenGetSnapConfig();
        cfg.master_enabled = !cfg.master_enabled;
        m_host->ApplyAndPersistSnapConfig(cfg, true);
        refreshStatusReadout(true);
        return;
    }
    if (m_frameType == FRAME_SCH && (hit.kind == HitKind::TabBody || hit.kind == HitKind::TabClose))
    {
        showSheetContextMenu(hit.index, aEvt.GetPosition());
    }
    else if (m_frameType == FRAME_PCB_EDITOR &&
             (hit.kind == HitKind::TabBody || hit.kind == HitKind::TabSwatch))
    {
        showLayerContextMenu(hit.index, aEvt.GetPosition());
    }
    else if (m_frameType == FRAME_PCB_EDITOR)
    {
        showFilterOrProjectMenu();
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onMouseWheel(wxMouseEvent& aEvt)
{
    if (!m_showScrollBtns)
    {
        aEvt.Skip();
        return;
    }
    const int rot = aEvt.GetWheelRotation();
    if (rot != 0)
    {
        scrollTabsBy(rot > 0 ? -FromDIP(90) : +FromDIP(90));
    }
}

void LIXTEEN_EDITOR_BOTTOM_STRIP::onPollTimer(wxTimerEvent&)
{
    if (!IsShownOnScreen() || !m_host)
        return;
    if (wxTheApp && !wxTheApp->IsActive())
        return;
    if (auto* tlw = dynamic_cast<wxTopLevelWindow*>(wxGetTopLevelParent(this)))
    {
        if (tlw->IsIconized())
            return;
    }
    // RefreshContent also reads the status bar. Poll at most once per tick.
    if (m_host->IsProjectSwitchInProgress())
        return;
    if ((++m_pollTickCount % 7) == 0)
        RefreshContent(false);
    else
        refreshStatusReadout(false);
}

}  // namespace lixteen::wb
