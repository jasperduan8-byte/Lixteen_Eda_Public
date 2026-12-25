#include "kicad_wb/lixteen_canvas_tool_dock.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/menu.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace
{
using lixteen::wb::DrawMacVectorIcon;
using lixteen::wb::GetMacPalette;
using lixteen::wb::MacIconId;
using lixteen::wb::MacThemePalette;
}  // namespace

LIXTEEN_CANVAS_TOOL_DOCK::LIXTEEN_CANVAS_TOOL_DOCK(wxWindow* aParent,
                                                   FRAME_T aFrameType,
                                                   LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
        m_frameType(aFrameType),
        m_host(aHost)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_ARROW));
    SetMinSize(wxSize(FromDIP(46), -1));
    SetMaxSize(wxSize(FromDIP(46), -1));

    buildToolsForFrame(aFrameType);

    Bind(wxEVT_PAINT, &LIXTEEN_CANVAS_TOOL_DOCK::onPaint, this);
    Bind(wxEVT_MOTION, &LIXTEEN_CANVAS_TOOL_DOCK::onMouseMove, this);
    Bind(wxEVT_LEAVE_WINDOW, &LIXTEEN_CANVAS_TOOL_DOCK::onMouseLeave, this);
    Bind(wxEVT_LEFT_DOWN, &LIXTEEN_CANVAS_TOOL_DOCK::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &LIXTEEN_CANVAS_TOOL_DOCK::onLeftUp, this);
    Bind(wxEVT_RIGHT_UP, &LIXTEEN_CANVAS_TOOL_DOCK::onRightUp, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &LIXTEEN_CANVAS_TOOL_DOCK::onCaptureLost, this);

    ApplyTheme(m_host ? m_host->IsDarkWorkbenchTheme() : true);
}

void LIXTEEN_CANVAS_TOOL_DOCK::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.subBarBg);
    Refresh();
}

void LIXTEEN_CANVAS_TOOL_DOCK::SyncState()
{
    buildToolsForFrame(m_frameType);
    Refresh();
}

void LIXTEEN_CANVAS_TOOL_DOCK::runActionOnCanvas(const std::string& aAction)
{
    if (!m_host || aAction.empty())
    {
        return;
    }
    if (aAction == "common.Interactive.cancel")
    {
        m_host->RunActiveEditorAction("common.Interactive.cancel");
        m_host->RunActiveEditorAction("common.Interactive.selectSetRect");
        return;
    }
    m_host->RunActiveEditorAction(aAction);
}

void LIXTEEN_CANVAS_TOOL_DOCK::buildToolsForFrame(FRAME_T aFrameType)
{
    m_tools.clear();

    auto makeHostItem = [](std::string aLabel, std::string aAction,
                           std::function<void()> aCb = {},
                           bool aSep = false, bool aCheckable = false,
                           std::function<bool()> aIsChecked = {}) -> SubMenuItemSpec
    {
        SubMenuItemSpec item;
        item.label            = std::move(aLabel);
        item.action           = std::move(aAction);
        item.callback         = std::move(aCb);
        item.separator_before = aSep;
        item.checkable        = aCheckable;
        item.is_checked       = std::move(aIsChecked);
        return item;
    };

    auto actKey = [this](const char* aActionName, const char* aFallback) -> std::string
    {
        return m_host ? m_host->GetEffectiveKicadActionShortcut(aActionName, aFallback)
                      : std::string(aFallback);
    };
    auto wbKey = [this](const char* aWbId, const char* aFallback) -> std::string
    {
        if (!m_host)
            return std::string(aFallback);
        const std::string k = m_host->GetEffectiveShortcut(aWbId);
        return k.empty() ? std::string(aFallback) : k;
    };
    auto withKey = [](const char* aBase, const std::string& aKey) -> std::string
    {
        return aKey.empty() ? std::string(aBase) : (std::string(aBase) + " (" + aKey + ")");
    };

    if (aFrameType == FRAME_SCH)
    {
        m_tools.push_back({
            "sch.select", MacIconId::CursorSelect,
            wxString::FromUTF8("选择与框选工具 (Esc)"),
            "common.Interactive.cancel", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.symbol", MacIconId::PlaceComponent,
            wxString::FromUTF8(withKey("从库放置器件符号", actKey("eeschema.InteractiveDrawing.placeSymbol", "A"))),
            "eeschema.InteractiveDrawing.placeSymbol", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.power", MacIconId::PowerPort,
            wxString::FromUTF8(withKey("放置电源 / GND 符号", actKey("eeschema.InteractiveDrawing.placePowerSymbol", "P"))),
            "eeschema.InteractiveDrawing.placePowerSymbol", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.wire", MacIconId::DrawWire,
            wxString::FromUTF8(withKey("绘制电气连线", actKey("eeschema.InteractiveDrawingLineWireBus.drawWires", "W"))),
            "eeschema.InteractiveDrawingLineWireBus.drawWires", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.bus", MacIconId::DrawBus,
            wxString::FromUTF8("总线、分支入口与电气结点 ▾"),
            "eeschema.InteractiveDrawingLineWireBus.drawBuses", {}, false, true, true, {},
            {
                makeHostItem(withKey("绘制总线", actKey("eeschema.InteractiveDrawingLineWireBus.drawBuses", "B")),
                             "eeschema.InteractiveDrawingLineWireBus.drawBuses"),
                makeHostItem(withKey("放置总线分支入口", actKey("eeschema.InteractiveDrawing.placeBusWireEntry", "U")),
                             "eeschema.InteractiveDrawing.placeBusWireEntry"),
                makeHostItem(withKey("放置电气连接结点", actKey("eeschema.InteractiveDrawing.placeJunction", "J")),
                             "eeschema.InteractiveDrawing.placeJunction"),
            }
        });
        m_tools.push_back({
            "sch.label", MacIconId::NetLabel,
            wxString::FromUTF8("网络标号（默认全局直连） / 差分对符号 ▾"),
            "eeschema.InteractiveDrawing.placeLabel", {}, false, true, true, {},
            {
                makeHostItem(withKey("网络标号 · 全局直连", actKey("eeschema.InteractiveDrawing.placeLabel", "N")),
                             "eeschema.InteractiveDrawing.placeLabel"),
                makeHostItem("差分对符号（点两条线）", "eeschema.InteractiveDrawing.placeDiffPairDirective"),
                makeHostItem(withKey("全局边框标签", actKey("eeschema.InteractiveDrawing.placeGlobalLabel", "Ctrl+L")),
                             "eeschema.InteractiveDrawing.placeGlobalLabel"),
                makeHostItem(withKey("层次端口标签", actKey("eeschema.InteractiveDrawing.placeHierarchicalLabel", "H")),
                             "eeschema.InteractiveDrawing.placeHierarchicalLabel"),
                makeHostItem("网络类指令标签", "eeschema.InteractiveDrawing.placeClassLabel"),
            }
        });
        m_tools.push_back({
            "sch.noconnect", MacIconId::NoConnect,
            wxString::FromUTF8(withKey("放置未连接标志 NC", actKey("eeschema.InteractiveDrawing.placeNoConnect", "Q"))),
            "eeschema.InteractiveDrawing.placeNoConnect", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.sheet", MacIconId::SubSheet,
            wxString::FromUTF8("层次子图框与图纸属性 ▾"),
            "eeschema.InteractiveDrawing.drawSheet", {}, false, true, true, {},
            {
                makeHostItem("绘制层次子图框 (S)", "eeschema.InteractiveDrawing.drawSheet"),
                makeHostItem("放置层次子图引脚", "eeschema.InteractiveDrawing.placeSheetPin"),
                makeHostItem("图纸幅面与标题栏设置...", "common.Control.pageSettings", {}, true),
            }
        });
        m_tools.push_back({
            "sch.shapes", MacIconId::GraphicShapes,
            wxString::FromUTF8("文本标注与几何图形 ▾"),
            "eeschema.InteractiveDrawing.placeSchematicText", {}, false, true, true, {},
            {
                makeHostItem("添加文本说明 (T)", "eeschema.InteractiveDrawing.placeSchematicText"),
                makeHostItem("添加多行文本框", "eeschema.InteractiveDrawing.drawTextBox"),
                makeHostItem("绘制图形折线", "eeschema.InteractiveDrawingLineWireBus.drawLines", {}, true),
                makeHostItem("绘制矩形框", "eeschema.InteractiveDrawing.drawRectangle"),
                makeHostItem("绘制圆形", "eeschema.InteractiveDrawing.drawCircle"),
                makeHostItem("绘制圆弧", "eeschema.InteractiveDrawing.drawArc"),
                makeHostItem("绘制规则约束区域", "eeschema.InteractiveDrawing.drawRuleArea", {}, true),
            }
        });
        m_tools.push_back({
            "sch.annotate", MacIconId::Annotate,
            wxString::FromUTF8("器件位号自动编号"),
            "eeschema.EditorControl.annotate", {}, false, false, false, {}, {}
        });
        m_tools.push_back({
            "sch.highlight", MacIconId::HighlightNet,
            wxString::FromUTF8("网络高亮追踪工具"),
            "eeschema.EditorControl.highlightNetTool", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.delete", MacIconId::DeleteEraser,
            wxString::FromUTF8("删除工具（点击图元删除）"),
            "common.Interactive.deleteTool", {}, false, true, false, {}, {}
        });
        m_tools.push_back({
            "sch.measure", MacIconId::MeasureRuler,
            wxString::FromUTF8(withKey("2D 测量工具", actKey("common.Interactive.measureTool", "Ctrl+Shift+M"))),
            "common.Interactive.measureTool", {}, false, true, false, {}, {}
        });

        // Bottom utility & inspector cluster
        m_tools.push_back({
            "sch.find", MacIconId::SearchSpotlight,
            wxString::FromUTF8(withKey("快捷查找器件、网络、引脚与图纸", wbKey("lixteen.quick_find", "Ctrl+F"))),
            "",
            [this]()
            {
                if (m_host)
                {
                    m_host->ShowQuickFindDialog();
                }
            },
            true, false, false, {}, {}
        });
        m_tools.push_back({
            "sch.grid", MacIconId::GridUnit,
            wxString::FromUTF8("栅格显示与单位切换 ▾"),
            "common.Control.toggleGrid", {}, true, false, true, {},
            {
                makeHostItem("显示 / 隐藏画布栅格", "common.Control.toggleGrid"),
                makeHostItem("切换单位：mil (英制密耳)", "common.Control.mils", {}, true),
                makeHostItem("切换单位：mm (公制毫米)", "common.Control.metricUnits"),
                makeHostItem("编辑栅格步距定义...", "common.Control.editGrids", {}, true),
            }
        });
        m_tools.push_back({
            "sch.zoomfit", MacIconId::ZoomFit,
            wxString::FromUTF8("缩放适配整张图纸 (Home)"),
            "common.Control.zoomFitScreen", {}, true, false, false, {}, {}
        });
        m_tools.push_back({
            "sch.inspector", MacIconId::Properties,
            wxString::FromUTF8("展开/收起属性检查器（右键筛选器 / Spotlight）"),
            "",
            [this]()
            {
                if (m_host)
                {
                    m_host->ToggleActivePropertiesPane();
                    SyncState();
                }
            },
            true, false, false,
            [this]() { return m_host && m_host->IsActivePropertiesPaneShown(); },
            {
                makeHostItem("属性检查器面板", "",
                             [this]() { if (m_host) { m_host->ToggleActivePropertiesPane(); SyncState(); } },
                             false, true,
                             [this]() { return m_host && m_host->IsActivePropertiesPaneShown(); }),
                makeHostItem("对象选择筛选器面板", "",
                             [this]() { if (m_host) { m_host->ToggleActiveSelectionFilter(); SyncState(); } },
                             false, true,
                             [this]() { return m_host && m_host->IsActiveSelectionFilterShown(); }),
                makeHostItem("打开全局 Spotlight 命令面板 (Ctrl+K)", "",
                             [this]() { if (m_host) { m_host->ShowCommandPaletteDialog(); } },
                             true),
            }
        });
        return;
    }

    // PCB Editor tool dock (15 tools: 10 authoring + 5 utility/inspector)
    m_tools.push_back({
        "pcb.select", MacIconId::CursorSelect,
        wxString::FromUTF8("选择与框选工具 (Esc)"),
        "common.Interactive.cancel", {}, false, true, false, {}, {}
    });
    m_tools.push_back({
        "pcb.route", MacIconId::RouteTrack,
        wxString::FromUTF8("单线推挤交互布线 (X) · 右键布线模式与设置"),
        "pcbnew.InteractiveRouter.SingleTrack", {}, false, true, false, {},
        {
            makeHostItem("单线交互布线 (X)", "pcbnew.InteractiveRouter.SingleTrack"),
            makeHostItem("推挤模式 (Shove)", "pcbnew.InteractiveRouter.ShoveMode", {}, true),
            makeHostItem("绕障模式 (Walkaround)", "pcbnew.InteractiveRouter.WalkaroundMode"),
            makeHostItem("高亮碰撞模式 (Highlight)", "pcbnew.InteractiveRouter.HighlightMode"),
            makeHostItem("交互布线器参数设置...", "pcbnew.InteractiveRouter.SettingsDialog", {}, true),
        }
    });
    m_tools.push_back({
        "pcb.diffpair", MacIconId::DiffPair,
        wxString::FromUTF8("差分对布线与蛇形等长调谐 ▾"),
        "pcbnew.InteractiveRouter.DiffPair", {}, false, true, true, {},
        {
            makeHostItem("差分对交互布线 (6)", "pcbnew.InteractiveRouter.DiffPair"),
            makeHostItem("单线等长蛇形调谐 (7)", "pcbnew.LengthTuner.TuneSingleTrack", {}, true),
            makeHostItem("差分对等长蛇形调谐 (8)", "pcbnew.LengthTuner.TuneDiffPair"),
            makeHostItem("差分对相位偏斜调谐 (9)", "pcbnew.LengthTuner.TuneDiffPairSkew"),
        }
    });
    m_tools.push_back({
        "pcb.via", MacIconId::PlaceVia,
        wxString::FromUTF8("放置独立过孔 (V / Ctrl+Shift+X · 右侧锁定网络与孔径模板)"),
        "pcbnew.InteractiveDrawing.via", {}, false, true, false, {}, {}
    });
    m_tools.push_back({
        "pcb.footprint", MacIconId::PlaceComponent,
        wxString::FromUTF8("从封装库放置器件封装 (A)"),
        "pcbnew.EditorControl.placeFootprint", {}, false, true, false, {}, {}
    });
    m_tools.push_back({
        "pcb.zone", MacIconId::CopperZone,
        wxString::FromUTF8("动/静态覆铜、挖空净空与显隐 ▾"),
        "pcbnew.InteractiveDrawing.zone", {}, false, true, true, {},
        {
            makeHostItem("绘制动态覆铜区 (Ctrl+Shift+Z)", "pcbnew.InteractiveDrawing.zone"),
            makeHostItem("绘制静态实心铜皮 (Solid Region)", "pcbnew.InteractiveDrawing.graphicPolygon"),
            makeHostItem("挖空铜皮 (Zone Cutout · Shift+C)", "pcbnew.InteractiveDrawing.zoneCutout"),
            makeHostItem("绘制规则 / 禁布区 (Keepout · Ctrl+Shift+K)", "pcbnew.InteractiveDrawing.ruleArea"),
            makeHostItem("一键重填全部覆铜 (B)", "pcbnew.ZoneFiller.zoneFillAll", {}, true),
            makeHostItem("切换覆铜实心/仅线框显示 (不破连通)", "pcbnew.Control.zoneDisplayToggle"),
        }
    });
    m_tools.push_back({
        "pcb.shapes", MacIconId::GraphicShapes,
        wxString::FromUTF8("板框 (Edge.Cuts) 与图形绘制 ▾"),
        "pcbnew.InteractiveDrawing.line", {}, false, true, true, {},
        {
            makeHostItem("绘制图形线段 / 板框", "pcbnew.InteractiveDrawing.line"),
            makeHostItem("绘制圆弧", "pcbnew.InteractiveDrawing.arc"),
            makeHostItem("绘制矩形", "pcbnew.InteractiveDrawing.rectangle"),
            makeHostItem("绘制圆形", "pcbnew.InteractiveDrawing.circle"),
            makeHostItem("绘制多边形", "pcbnew.InteractiveDrawing.graphicPolygon"),
        }
    });
    m_tools.push_back({
        "pcb.text_dim", MacIconId::TextLabel,
        wxString::FromUTF8("丝印文字、尺寸标注与坐标原点 ▾"),
        "pcbnew.InteractiveDrawing.text", {}, false, true, true, {},
        {
            makeHostItem("放置丝印 / 图层文字", "pcbnew.InteractiveDrawing.text"),
            makeHostItem("正交尺寸标注", "pcbnew.InteractiveDrawing.orthogonalDimension", {}, true),
            makeHostItem("对齐尺寸标注", "pcbnew.InteractiveDrawing.alignedDimension"),
            makeHostItem("设置钻孔与坐标原点", "pcbnew.EditorControl.drillOrigin", {}, true),
        }
    });
    m_tools.push_back({
        "pcb.ratsnest", MacIconId::HighlightNet,
        wxString::FromUTF8("网络高亮、飞线与高对比图层模式 ▾"),
        "pcbnew.EditorControl.toggleNetHighlight", {}, false, true, true, {},
        {
            makeHostItem("高亮 / 取消高亮选中网络", "pcbnew.EditorControl.toggleNetHighlight"),
            makeHostItem("显示 / 隐藏全板飞线", "pcbnew.Control.showRatsnest"),
            makeHostItem("高对比度图层聚焦模式", "common.Control.highContrastMode", {}, true),
        }
    });
    m_tools.push_back({
        "pcb.delete", MacIconId::DeleteEraser,
        wxString::FromUTF8("删除工具（点击图元删除）"),
        "common.Interactive.deleteTool", {}, false, true, false, {}, {}
    });

    m_tools.push_back({
        "pcb.measure", MacIconId::MeasureRuler,
        wxString::FromUTF8(withKey("2D 测量工具", actKey("common.Interactive.measureTool", "Ctrl+Shift+M"))),
        "common.Interactive.measureTool", {}, false, true, false, {}, {}
    });

    // Bottom utility & inspector cluster
    m_tools.push_back({
        "pcb.find", MacIconId::SearchSpotlight,
        wxString::FromUTF8(withKey("快捷查找封装、焊盘与网络", wbKey("lixteen.quick_find", "Ctrl+F"))),
        "",
        [this]()
        {
            if (m_host)
            {
                m_host->ShowQuickFindDialog();
            }
        },
        true, false, false, {}, {}
    });
    m_tools.push_back({
        "pcb.grid", MacIconId::GridUnit,
        wxString::FromUTF8("栅格、单位与线宽/过孔档位 ▾"),
        "common.Control.toggleGrid", {}, true, false, true, {},
        {
            makeHostItem("显示 / 隐藏画布栅格", "common.Control.toggleGrid"),
            makeHostItem("切换单位：mm (公制毫米)", "common.Control.metricUnits", {}, true),
            makeHostItem("切换单位：mil (英制密耳)", "common.Control.mils"),
            makeHostItem("增大走线宽度档位", "pcbnew.EditorControl.trackWidthInc", {}, true),
            makeHostItem("减小走线宽度档位", "pcbnew.EditorControl.trackWidthDec"),
            makeHostItem("增大过孔尺寸档位", "pcbnew.EditorControl.viaSizeInc"),
            makeHostItem("减小过孔尺寸档位", "pcbnew.EditorControl.viaSizeDec"),
            makeHostItem("电路板叠层与设计规则设置...", "pcbnew.EditorControl.boardSetup", {}, true),
        }
    });
    m_tools.push_back({
        "pcb.zoomfit", MacIconId::ZoomFit,
        wxString::FromUTF8("缩放适配整块电路板 (Home)"),
        "common.Control.zoomFitScreen", {}, true, false, false, {}, {}
    });
    m_tools.push_back({
        "pcb.layers", MacIconId::LayersStack,
        wxString::FromUTF8("展开/收起图层与外观面板"),
        "",
        [this]()
        {
            if (m_host)
            {
                m_host->ToggleActiveLayersPane();
                SyncState();
            }
        },
        true, false, false,
        [this]() { return m_host && m_host->IsActiveLayersPaneShown(); },
        {}
    });
    m_tools.push_back({
        "pcb.inspector", MacIconId::Properties,
        wxString::FromUTF8("展开/收起属性检查器（右键图层 / 筛选器）"),
        "",
        [this]()
        {
            if (m_host)
            {
                m_host->ToggleActivePropertiesPane();
                SyncState();
            }
        },
        true, false, false,
        [this]() { return m_host && m_host->IsActivePropertiesPaneShown(); },
        {
            makeHostItem("属性检查器面板", "",
                         [this]() { if (m_host) { m_host->ToggleActivePropertiesPane(); SyncState(); } },
                         false, true,
                         [this]() { return m_host && m_host->IsActivePropertiesPaneShown(); }),
            makeHostItem("图层与外观面板", "",
                         [this]() { if (m_host) { m_host->ToggleActiveLayersPane(); SyncState(); } },
                         false, true,
                         [this]() { return m_host && m_host->IsActiveLayersPaneShown(); }),
            makeHostItem("对象选择筛选器面板", "",
                         [this]() { if (m_host) { m_host->ToggleActiveSelectionFilter(); SyncState(); } },
                         false, true,
                         [this]() { return m_host && m_host->IsActiveSelectionFilterShown(); }),
            makeHostItem("网络检查器面板", "pcbnew.Control.showNetInspector", {}, true),
        }
    });
}

std::vector<wxRect> LIXTEEN_CANVAS_TOOL_DOCK::computeSlotRects(
    wxRect& aOutCapsuleRect, int& aOutDividerY) const
{
    std::vector<wxRect> rects(m_tools.size());
    const wxSize        sz = GetClientSize();
    const int           capX = FromDIP(4);
    const int           capY = FromDIP(6);
    const int           capW = std::max(FromDIP(28), sz.x - FromDIP(9));
    const int           capH = std::max(FromDIP(80), sz.y - FromDIP(12));
    aOutCapsuleRect          = wxRect(capX, capY, capW, capH);

    int topCount = 0;
    int botCount = 0;
    for (const auto& t : m_tools)
    {
        if (t.bottom_group)
        {
            ++botCount;
        }
        else
        {
            ++topCount;
        }
    }

    const int padY    = FromDIP(6);
    const int divBand = (topCount > 0 && botCount > 0) ? FromDIP(9) : 0;
    const int count   = static_cast<int>(m_tools.size());
    const int gaps    = std::max(0, topCount - 1) + std::max(0, botCount - 1);
    const int availH  = std::max(count * FromDIP(16), capH - padY * 2 - divBand);

    int slotGap = FromDIP(2);
    int slotH   = FromDIP(28);
    if (count > 0 && count * slotH + gaps * slotGap > availH)
    {
        slotGap = 1;
        slotH   = std::clamp((availH - gaps * slotGap) / count, FromDIP(18), FromDIP(28));
    }

    const int slotX = capX + FromDIP(3);
    const int slotW = std::max(FromDIP(20), capW - FromDIP(6));

    int curY = capY + padY;
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        if (m_tools[i].bottom_group)
        {
            break;
        }
        rects[i] = wxRect(slotX, curY, slotW, slotH);
        curY += slotH + slotGap;
    }

    const int botTotalH = botCount * slotH + std::max(0, botCount - 1) * slotGap;
    int       botStartY = capY + capH - padY - botTotalH;
    const int minBotY   = curY + divBand - slotGap;
    if (botStartY < minBotY)
    {
        botStartY = minBotY;
    }

    aOutDividerY = (topCount > 0 && botCount > 0)
                       ? ((curY - slotGap + botStartY) / 2)
                       : -1;

    int by = botStartY;
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        if (!m_tools[i].bottom_group)
        {
            continue;
        }
        rects[i] = wxRect(slotX, by, slotW, slotH);
        by += slotH + slotGap;
    }

    return rects;
}

int LIXTEEN_CANVAS_TOOL_DOCK::hitTestSlot(const wxPoint& aPos) const
{
    wxRect                    capRc;
    int                       divY = -1;
    const std::vector<wxRect> rects = computeSlotRects(capRc, divY);
    for (size_t i = 0; i < rects.size(); ++i)
    {
        if (rects[i].Contains(aPos))
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool LIXTEEN_CANVAS_TOOL_DOCK::isToolActive(size_t aIdx) const
{
    if (aIdx >= m_tools.size())
    {
        return false;
    }
    const DockToolSpec& t = m_tools[aIdx];
    if (t.is_toggled)
    {
        return t.is_toggled();
    }
    return t.selectable && (static_cast<int>(aIdx) == m_activeIndex);
}

void LIXTEEN_CANVAS_TOOL_DOCK::showToolSubMenu(size_t aIdx, const wxRect& aSlotRect)
{
    if (aIdx >= m_tools.size() || m_tools[aIdx].menu_items.empty())
    {
        return;
    }

    const DockToolSpec& tool = m_tools[aIdx];
    wxMenu              menu;
    std::vector<int>    cmdIds;
    cmdIds.reserve(tool.menu_items.size());

    for (size_t k = 0; k < tool.menu_items.size(); ++k)
    {
        const SubMenuItemSpec& spec = tool.menu_items[k];
        if (spec.separator_before && k > 0)
        {
            menu.AppendSeparator();
        }
        const int id = wxNewId();
        cmdIds.push_back(id);
        if (spec.checkable)
        {
            wxMenuItem* mi = menu.AppendCheckItem(id, wxString::FromUTF8(spec.label));
            if (spec.is_checked)
            {
                mi->Check(spec.is_checked());
            }
        }
        else
        {
            menu.Append(id, wxString::FromUTF8(spec.label));
        }

        menu.Bind(wxEVT_MENU,
                  [this, aIdx, spec](wxCommandEvent&)
                  {
                      if (m_tools[aIdx].selectable)
                      {
                          m_activeIndex = static_cast<int>(aIdx);
                      }
                      if (spec.callback)
                      {
                          spec.callback();
                      }
                      else if (!spec.action.empty())
                      {
                          runActionOnCanvas(spec.action);
                      }
                      Refresh();
                  },
                  id);
    }

    const wxPoint anchor(GetClientSize().x - FromDIP(2), aSlotRect.y);
    PopupMenu(&menu, anchor);
}

void LIXTEEN_CANVAS_TOOL_DOCK::invokeTool(size_t aIdx, bool aFromRightClick)
{
    if (aIdx >= m_tools.size())
    {
        return;
    }

    wxRect                    capRc;
    int                       divY = -1;
    const std::vector<wxRect> rects = computeSlotRects(capRc, divY);
    const DockToolSpec&       t = m_tools[aIdx];

    if ((aFromRightClick || t.left_opens_menu) && !t.menu_items.empty())
    {
        showToolSubMenu(aIdx, rects[aIdx]);
        return;
    }

    if (t.selectable)
    {
        m_activeIndex = static_cast<int>(aIdx);
    }
    if (t.primary_callback)
    {
        t.primary_callback();
    }
    else if (!t.primary_action.empty())
    {
        runActionOnCanvas(t.primary_action);
    }
    Refresh();
}

void LIXTEEN_CANVAS_TOOL_DOCK::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    std::uint64_t activeMask = 0;
    for (size_t i = 0; i < m_tools.size() && i < 64; ++i)
    {
        if (isToolActive(i))
        {
            activeMask |= (1ULL << i);
        }
    }

    DockPaintCache& slot = m_paintCache[m_darkTheme ? 1 : 0];
#ifdef __WXOSX__
    const double contentScale = std::max(1.0, GetContentScaleFactor());
    if (!slot.valid || !slot.bmp.IsOk() || slot.sz != sz ||
        std::abs(slot.bmp.GetScaleFactor() - contentScale) > 0.01 ||
        slot.activeMask != activeMask || slot.hoverIdx != m_hoverIndex ||
        slot.pressIdx != m_pressedIndex)
    {
        slot.bmp.CreateWithDIPSize(sz, contentScale, wxBITMAP_SCREEN_DEPTH);
#else
    if (!slot.valid || !slot.bmp.IsOk() || slot.sz != sz ||
        slot.activeMask != activeMask || slot.hoverIdx != m_hoverIndex ||
        slot.pressIdx != m_pressedIndex)
    {
        slot.bmp = wxBitmap(sz.x, sz.y, 24);
#endif
        if (!slot.bmp.IsOk())
        {
            return;
        }
        const MacThemePalette pal      = GetMacPalette(m_darkTheme);
        bool                  rendered = false;
        wxMemoryDC            memDc(slot.bmp);
        memDc.SetBackground(wxBrush(pal.chromeBg));
        memDc.Clear();
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(memDc));
            if (gc)
            {
                rendered = true;

                // Right hairline separator against editor frame
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                gc->StrokeLine(sz.x - 0.5, 0.0, sz.x - 0.5, static_cast<double>(sz.y));

                wxRect                    capRc;
                int                       divY = -1;
                const std::vector<wxRect> rects = computeSlotRects(capRc, divY);

                // Floating macOS capsule shell
                const wxColour capsuleBg = m_darkTheme ? wxColour(36, 36, 40) : pal.surfaceBg;
                gc->SetBrush(gc->CreateBrush(wxBrush(capsuleBg)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.btnCapsuleBorder, 1.0)));
                gc->DrawRoundedRectangle(capRc.x + 0.5, capRc.y + 0.5,
                                         capRc.width - 1.0, capRc.height - 1.0,
                                         static_cast<double>(FromDIP(10)));

                if (divY > capRc.y && divY < capRc.GetBottom())
                {
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                    gc->StrokeLine(capRc.x + FromDIP(7), divY + 0.5,
                                   capRc.GetRight() - FromDIP(6), divY + 0.5);
                }

                const double radius = static_cast<double>(FromDIP(7));
                for (size_t i = 0; i < m_tools.size(); ++i)
                {
                    const wxRect& rc = rects[i];
                    if (rc.width <= 4 || rc.height <= 4)
                    {
                        continue;
                    }

                    const bool active  = (i < 64) ? ((activeMask & (1ULL << i)) != 0ULL)
                                                    : isToolActive(i);
                    const bool hovered = (static_cast<int>(i) == m_hoverIndex);
                    const bool pressed = (static_cast<int>(i) == m_pressedIndex);

                    if (active || hovered || pressed)
                    {
                        wxColour fillCol = pal.btnHoverBg;
                        wxColour edgeCol;
                        bool     drawEdge = false;
                        if (active)
                        {
                            fillCol  = pal.accentSoftBg;
                            edgeCol  = pal.pillActiveBorder;
                            drawEdge = true;
                        }
                        else if (pressed)
                        {
                            fillCol = pal.btnPressBg;
                        }

                        gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
                        if (drawEdge)
                        {
                            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(edgeCol, 1.0)));
                        }
                        else
                        {
                            gc->SetPen(*wxTRANSPARENT_PEN);
                        }
                        gc->DrawRoundedRectangle(rc.x + 0.5, rc.y + 0.5,
                                                 rc.width - 1.0, rc.height - 1.0, radius);
                    }

                    const double iconSz = (rc.height >= FromDIP(24))
                                              ? static_cast<double>(FromDIP(15))
                                              : static_cast<double>(FromDIP(13));
                    const wxColour iconCol = active
                                                 ? pal.accent
                                                 : (hovered ? pal.textPrimary : pal.textSecondary);
                    const double ix = rc.x + (rc.width - iconSz) * 0.5;
                    const double iy = rc.y + (rc.height - iconSz) * 0.5;
                    DrawMacVectorIcon(*gc, m_tools[i].icon, ix, iy, iconSz, iconCol, 1.6);

                    if (!m_tools[i].menu_items.empty())
                    {
                        const double   tx = rc.GetRight() - FromDIP(4);
                        const double   ty = rc.GetBottom() - FromDIP(4);
                        const double   d  = static_cast<double>(FromDIP(3));
                        wxGraphicsPath tri = gc->CreatePath();
                        tri.MoveToPoint(tx, ty - d);
                        tri.AddLineToPoint(tx, ty);
                        tri.AddLineToPoint(tx - d, ty);
                        tri.CloseSubpath();
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->SetBrush(gc->CreateBrush(wxBrush(pal.textSecondary)));
                        gc->FillPath(tri);
                    }
                }
            }
        }
        memDc.SelectObject(wxNullBitmap);
        slot.sz         = sz;
        slot.activeMask = activeMask;
        slot.hoverIdx   = m_hoverIndex;
        slot.pressIdx   = m_pressedIndex;
        slot.valid      = rendered;
        if (!rendered)
        {
            return;
        }
    }

    paintDc.DrawBitmap(slot.bmp, 0, 0, false);
}

void LIXTEEN_CANVAS_TOOL_DOCK::onMouseMove(wxMouseEvent& aEvent)
{
    const int idx = hitTestSlot(aEvent.GetPosition());
    if (idx != m_hoverIndex)
    {
        m_hoverIndex = idx;
        if (idx >= 0 && static_cast<size_t>(idx) < m_tools.size())
        {
            SetToolTip(m_tools[static_cast<size_t>(idx)].tooltip);
        }
        else
        {
            UnsetToolTip();
        }
        Refresh();
    }
}

void LIXTEEN_CANVAS_TOOL_DOCK::onMouseLeave(wxMouseEvent&)
{
    if (m_hoverIndex != -1)
    {
        m_hoverIndex = -1;
        Refresh();
    }
}

void LIXTEEN_CANVAS_TOOL_DOCK::onLeftDown(wxMouseEvent& aEvent)
{
    const int idx = hitTestSlot(aEvent.GetPosition());
    if (idx >= 0)
    {
        m_pressedIndex = idx;
        if (!HasCapture())
        {
            CaptureMouse();
        }
        Refresh();
    }
}

void LIXTEEN_CANVAS_TOOL_DOCK::onLeftUp(wxMouseEvent& aEvent)
{
    const int wasPressed = m_pressedIndex;
    m_pressedIndex = -1;
    if (HasCapture())
    {
        ReleaseMouse();
    }
    Refresh();

    const int hit = hitTestSlot(aEvent.GetPosition());
    if (wasPressed >= 0 && hit == wasPressed)
    {
        invokeTool(static_cast<size_t>(hit), false);
    }
}

void LIXTEEN_CANVAS_TOOL_DOCK::onRightUp(wxMouseEvent& aEvent)
{
    const int hit = hitTestSlot(aEvent.GetPosition());
    if (hit >= 0)
    {
        invokeTool(static_cast<size_t>(hit), true);
    }
}

void LIXTEEN_CANVAS_TOOL_DOCK::onCaptureLost(wxMouseCaptureLostEvent&)
{
    m_pressedIndex = -1;
    Refresh();
}
