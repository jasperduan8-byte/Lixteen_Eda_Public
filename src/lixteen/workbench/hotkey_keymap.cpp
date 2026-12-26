#include "lixteen/workbench/hotkey_keymap.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <string>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace lixteen::workbench
{

namespace
{

using lixteen::util::TrimAscii;
inline std::string LowerAscii(std::string_view aText) { return lixteen::util::ToLowerAscii(aText); }

std::string NormalizeBaseKey(std::string_view aBaseRaw)
{
    const std::string trimmed = TrimAscii(aBaseRaw);
    if (trimmed.empty())
    {
        return {};
    }

    const std::string low = LowerAscii(trimmed);

    // Reject standalone modifiers with no base key
    if (low == "ctrl" || low == "control" || low == "cmd" ||
        low == "alt" || low == "option" || low == "opt" ||
        low == "shift" || low == "meta" || low == "win" || low == "super")
    {
        return {};
    }

    if (low == "space" || low == "spc" || low == "spacebar")
    {
        return "Space";
    }
    if (low == "esc" || low == "escape")
    {
        return "Esc";
    }
    if (low == "del" || low == "delete")
    {
        return "Del";
    }
    if (low == "enter" || low == "return")
    {
        return "Return";
    }
    if (low == "backspace" || low == "back")
    {
        return "Back";
    }
    if (low == "tab")
    {
        return "Tab";
    }
    if (low == "pageup" || low == "pgup")
    {
        return "PgUp";
    }
    if (low == "pagedown" || low == "pgdn")
    {
        return "PgDn";
    }
    if (low == "insert" || low == "ins")
    {
        return "Ins";
    }
    if (low == "home")
    {
        return "Home";
    }
    if (low == "end")
    {
        return "End";
    }
    if (low == "up")
    {
        return "Up";
    }
    if (low == "down")
    {
        return "Down";
    }
    if (low == "left")
    {
        return "Left";
    }
    if (low == "right")
    {
        return "Right";
    }

    // Function keys F1..F24
    if (low.size() >= 2 && low.size() <= 3 && low[0] == 'f')
    {
        bool digits = true;
        for (std::size_t i = 1; i < low.size(); ++i)
        {
            if (!std::isdigit(static_cast<unsigned char>(low[i])))
            {
                digits = false;
                break;
            }
        }
        if (digits)
        {
            const int fnum = std::stoi(low.substr(1));
            if (fnum >= 1 && fnum <= 24)
            {
                return "F" + std::to_string(fnum);
            }
        }
    }

    // Numpad keys ("Num Pad X" or compact aliases)
    if (low == "num pad +" || low == "numpad +" || low == "num+")
    {
        return "Num Pad +";
    }
    if (low == "num pad -" || low == "numpad -" || low == "num-")
    {
        return "Num Pad -";
    }
    if (low == "num pad *" || low == "numpad *" || low == "num*")
    {
        return "Num Pad *";
    }
    if (low == "num pad /" || low == "numpad /" || low == "num/")
    {
        return "Num Pad /";
    }
    if (low == "num pad ." || low == "numpad ." || low == "num.")
    {
        return "Num Pad .";
    }
    if (low == "num pad enter" || low == "numpad enter" || low == "numenter")
    {
        return "Num Pad Enter";
    }
    for (int d = 0; d <= 9; ++d)
    {
        const std::string ds = std::to_string(d);
        if (low == ("num pad " + ds) || low == ("numpad " + ds) || low == ("num" + ds))
        {
            return "Num Pad " + ds;
        }
    }
    for (int fn = 1; fn <= 4; ++fn)
    {
        const std::string fs = std::to_string(fn);
        if (low == ("num pad f" + fs) || low == ("numpad f" + fs))
        {
            return "Num Pad F" + fs;
        }
    }

    if (trimmed.size() == 1)
    {
        const unsigned char ch = static_cast<unsigned char>(trimmed[0]);
        if (ch >= 'a' && ch <= 'z')
        {
            return std::string(1, static_cast<char>(ch - 'a' + 'A'));
        }
        if (ch > ' ' && ch < 0x7F)
        {
            return trimmed;
        }
        return {};
    }

    return {};
}

}  // namespace

const std::vector<WorkbenchHotkeyDef>& BuiltinWorkbenchHotkeys()
{
    static const std::vector<WorkbenchHotkeyDef> defs = {
        {
            "lixteen.command_palette",
            HotkeyScope::Global,
            "全局与查找",
            "全局命令面板 (Spotlight)",
            "打开全局命令与快速动作检索面板",
            "spotlight command palette 命令面板 全局",
            "Ctrl+K",
            "Ctrl+K",
            true,
            true,
        },
        {
            "lixteen.quick_find",
            HotkeyScope::Global,
            "全局与查找",
            "快捷查找器件 / 网络 / 引脚",
            "跨多页原理图与 PCB 检索并雷达高亮定位",
            "find search 查找 搜索 器件 网络 引脚",
            "Ctrl+F",
            "Ctrl+F",
            false,
            true,
        },
        {
            "lixteen.quick_find_next",
            HotkeyScope::Global,
            "全局与查找",
            "查找定位下一个命中项",
            "在最近一次快捷查找结果中步进到下一处",
            "find next 下一个 步进",
            "F3",
            "F3",
            false,
            true,
        },
        {
            "lixteen.quick_find_prev",
            HotkeyScope::Global,
            "全局与查找",
            "查找定位上一个命中项",
            "在最近一次快捷查找结果中回退到上一处",
            "find prev 上一个 回退",
            "Shift+F3",
            "Shift+F3",
            false,
            true,
        },
        {
            "lixteen.toggle_global_net_pane",
            HotkeyScope::Global,
            "全局与查找",
            "打开 / 收起全局网络查找侧边栏",
            "在侧边栏跨页检索全项目原理图网络并双击直达跳转",
            "global net search sidebar 全局 网络 查找 侧边栏",
            "Ctrl+Alt+N",
            "Ctrl+Alt+N",
            true,
            true,
        },
        {
            "lixteen.cross_probe_shuttle",
            HotkeyScope::Global,
            "全局与查找",
            "原理图 ⇄ PCB 对侧定位跳转",
            "立即切换到对应原理图或 PCB 并锁定高亮当前目标",
            "cross probe shuttle 联动 跳转 对侧 原理图 pcb",
            "F4",
            "F4",
            true,
            true,
        },
        {
            "lixteen.switch_sch",
            HotkeyScope::Global,
            "视图与面板",
            "快速切换到原理图画布",
            "立即切换到当前工程的原理图编辑器标签页",
            "switch schematic sch 原理图 切换 跳转",
            "Alt+1",
            "Alt+1",
            true,
            true,
        },
        {
            "lixteen.switch_pcb",
            HotkeyScope::Global,
            "视图与面板",
            "快速切换到 PCB 画布",
            "立即切换到当前工程的 PCB 编辑器标签页",
            "switch pcb board 布局 切换 跳转",
            "Alt+2",
            "Alt+2",
            true,
            true,
        },
        {
            "lixteen.open_3d_viewer",
            HotkeyScope::Global,
            "视图与面板",
            "打开 3D PCB 装配预览",
            "三维查看当前 PCB 与器件实体装配效果",
            "3d viewer preview 三维 预览 装配",
            "Alt+3",
            "Alt+3",
            true,
            true,
        },
        {
            "lixteen.sync_sch_to_pcb",
            HotkeyScope::Global,
            "同步与检查",
            "原理图 → PCB 同步与变更审查 (ECO)",
            "打开 ECO 同步菜单栏：勾选同步项、先执行审查（绿/红点）再点击执行同步至 PCB",
            "eco sync update pcb review validate 同步 更新 审查",
            "F8",
            "F8",
            false,
            true,
        },
        {
            "lixteen.sync_sch_to_pcb_dialog",
            HotkeyScope::Global,
            "同步与检查",
            "打开原理图 → PCB 同步审查窗口 (ECO)",
            "打开 ECO 变更清单与审查对话框，逐项勾选与验证后同步至 PCB",
            "eco sync preview dialog review 同步 预览 审查 弹窗",
            "Shift+F8",
            "Shift+F8",
            false,
            true,
        },
        {
            "lixteen.run_erc_drc",
            HotkeyScope::Global,
            "同步与检查",
            "运行全工程 ERC + DRC 联合检查",
            "执行电气规则与板级设计规则检查并汇总诊断",
            "erc drc check 检查 规则 诊断",
            "F7",
            "F7",
            false,
            true,
        },
        {
            "lixteen.toggle_check_inspector_pane",
            HotkeyScope::Global,
            "同步与检查",
            "打开 / 收起规则与 AI 检查侧边栏",
            "在侧边栏按规则分组查看 ERC / DRC / AI 审查结果并逐项定位",
            "inspector check erc drc ai 检查器 侧边栏 分组",
            "Ctrl+Alt+C",
            "Ctrl+Alt+C",
            true,
            true,
        },
        {
            "lixteen.ai_design_review",
            HotkeyScope::Global,
            "AI 协同与制造",
            "运行 AI 智能设计规范审查",
            "对当前工程执行 22 项硬件规范与 AI 设计审查",
            "ai review check 智能 审查 规范",
            "Ctrl+Alt+A",
            "Ctrl+Alt+A",
            false,
            true,
        },
        {
            "lixteen.toggle_ai_pane",
            HotkeyScope::Global,
            "AI 协同与制造",
            "打开 / 收起右侧 AI 设计助手",
            "显示或隐藏右侧 AI Agent 交互对话栏",
            "ai agent pane chat 助手 对话栏",
            "Ctrl+Shift+I",
            "Ctrl+Shift+I",
            false,
            true,
        },
        {
            "lixteen.export_fab_package",
            HotkeyScope::Global,
            "AI 协同与制造",
            "一键导出制板与贴片包",
            "导出嘉立创 / 通用厂 Gerber ZIP、钻孔、BOM 与 CPL",
            "fab gerber bom cpl jlcpcb 制板 导出 嘉立创",
            "Ctrl+Alt+M",
            "Ctrl+Alt+M",
            false,
            true,
        },
        {
            "lixteen.cycle_next_project",
            HotkeyScope::Global,
            "工程与文档",
            "切换到下一个已打开工程",
            "在多项目工作区中循环切换当前活动项目",
            "switch project next 切换 项目 工程",
            "Ctrl+Alt+P",
            "Ctrl+Alt+P",
            false,
            true,
        },
        {
            "lixteen.save_active_doc",
            HotkeyScope::Global,
            "工程与文档",
            "保存当前激活文档",
            "保存当前正在编辑的原理图或 PCB 文档",
            "save 保存 文档",
            "Ctrl+S",
            "Ctrl+S",
            false,
            true,
        },
        {
            "lixteen.save_all_docs",
            HotkeyScope::Global,
            "工程与文档",
            "全部保存 (原理图 + PCB)",
            "保存工作区中全部已修改的原理图与 PCB",
            "save all 全部保存",
            "Ctrl+Alt+S",
            "Ctrl+Alt+S",
            false,
            true,
        },
        {
            "lixteen.open_hotkeys_dialog",
            HotkeyScope::Global,
            "全局与设置",
            "打开自定义快捷键中心",
            "查看、搜索并一键录制修改全局与原理图/PCB 快捷键",
            "hotkeys shortcuts keymap 快捷键 自定义 按键",
            "Ctrl+Alt+K",
            "Ctrl+Alt+K",
            true,
            true,
        },
        {
            "lixteen.open_help_center",
            HotkeyScope::Global,
            "全局与设置",
            "打开帮助中心与交互教程",
            "打开离线全模块功能说明、可视化交互演示与实时快捷键速查中心",
            "help guide manual tutorial demo shortcuts 帮助 教程 指南 演示 快捷键 新手",
            "F1",
            "F1",
            true,
            true,
        },
        {
            "lixteen.toggle_theme",
            HotkeyScope::Global,
            "全局与设置",
            "循环切换工作台外观主题",
            "在 Pro 暗色、澄明浅色与远山青灰护眼三套主题间无感切换",
            "theme dark light eyecare 外观 主题 深色 浅色 护眼",
            "",
            "",
            false,
            true,
        },
        {
            "lixteen.toggle_split_view",
            HotkeyScope::Global,
            "视图与面板",
            "开启 / 退出原理图 ⇄ PCB 左右分屏",
            "一键并排对照原理图与实时 PCB 画布，或恢复单视图全屏",
            "split dual compare pcb schematic 分屏 对照 并排",
            "Ctrl+\\",
            "Ctrl+\\",
            true,
            true,
        },
        {
            "lixteen.open_active_setup",
            HotkeyScope::Global,
            "全局与设置",
            "打开当前文档规则设置",
            "在原理图打开原理图规则设置，在 PCB 打开板级设计规则",
            "setup rules 规则 设置 原理图 pcb",
            "F6",
            "F6",
            false,
            true,
        },
        {
            "lixteen.open_engineering_calculator",
            HotkeyScope::Global,
            "全局与设置",
            "硬件工程计算器",
            "打开工程计算器，选择电路或单位换算工具",
            "calculator calc jsq 计算器",
            "F11",
            "F11",
            false,
            true,
        },
        {
            "lixteen.sch.ad_rotate",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "器件 / 符号逆时针旋转 90°",
            "旋转当前悬停、拖动或选中的原理图器件与标号",
            "rotate 旋转 原理图 space",
            "Space",
            "",
            false,
            true,
        },
        {
            "lixteen.pcb.ad_rotate",
            HotkeyScope::Pcb,
            "PCB 高频操作",
            "封装 / 图元顺时针旋转 90°",
            "旋转当前移动或选中的 PCB 封装、过孔与文本",
            "rotate 旋转 pcb space",
            "Space",
            "",
            false,
            true,
        },
        {
            "lixteen.sch.ad_draw_wire",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "快速绘制电气连线副键",
            "快速进入原理图电气导线绘制模式",
            "wire draw 连线 导线 原理图",
            "Ctrl+W",
            "",
            false,
            true,
        },
        {
            "lixteen.pcb.ad_route_track",
            HotkeyScope::Pcb,
            "PCB 高频操作",
            "快速单路推挤布线副键",
            "快速进入 PCB 单路交互推挤布线",
            "route track 布线 走线 推挤 pcb",
            "Ctrl+W",
            "",
            false,
            true,
        },
        {
            "lixteen.open_parts_db",
            HotkeyScope::Global,
            "封装与器件库",
            "打开统一封装与元器件数据库中心",
            "浏览 2D 矢量焊盘、多维筛选封装并按 LCSC/MPN 物料编码放置器件",
            "footprint database parts library 封装库 器件库 数据库",
            "Ctrl+Shift+L",
            "Ctrl+Shift+L",
            false,
            true,
        },
        {
            "lixteen.open_param_manager",
            HotkeyScope::Global,
            "封装与器件库",
            "原理图器件参数批量更新与 BOM 核验",
            "批量匹配数据库封装/LCSC/MPN、同值联动改参并导出精准 BOM",
            "bom parameters update footprint 器件参数 批量更新 物料清单",
            "Ctrl+Shift+B",
            "Ctrl+Shift+B",
            false,
            true,
        },
        {
            "lixteen.sch.distribute_h",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "横向等距分布选中器件 / 标号",
            "将选中的原理图器件、网络标号或文本沿水平方向按 50 mil 电气格点等距排布",
            "align distribute horizontal 等距 分布 横向 对齐 原理图",
            "Alt+Shift+H",
            "Alt+Shift+H",
            false,
            true,
        },
        {
            "lixteen.sch.distribute_v",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "纵向等距分布选中器件 / 标号",
            "将选中的原理图器件、网络标号或文本沿垂直方向按 50 mil 电气格点等距排布",
            "align distribute vertical 等距 分布 纵向 对齐 原理图",
            "Alt+Shift+V",
            "Alt+Shift+V",
            false,
            true,
        },
        {
            "lixteen.sch.auto_pin_stubs",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "一键连续引线与自动增量标号",
            "按引脚朝向或鼠标方位一键引出导线并自动增量命名网络标号 (PA0..PA15 / D0..D7)",
            "bus fanout stub label auto increment 引线 连续 总线 标号 自动命名",
            "Alt+B",
            "Alt+B",
            false,
            true,
        },
        {
            "lixteen.sch.custom_pin_stubs",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "自定义连续引线 / 总线增量标号 (D0..D7)...",
            "指定标号范围模板、引线方向、长度与汇总总线 Bus，一键批量生成并支持单步撤销",
            "bus fanout pattern custom D0 PA0 总线 模板 连续引线",
            "Ctrl+Alt+B",
            "Ctrl+Alt+B",
            false,
            true,
        },
        {
            "lixteen.sch.quick_swap_part",
            HotkeyScope::Schematic,
            "原理图高频操作",
            "快速替换封装与 LCSC 料号 (零断线)...",
            "双击器件或快捷键原位替换 Value、封装与 LCSC/MPN 料号，100% 保留原有连线",
            "swap footprint lcsc mpn quick edit 换封装 换料号 零断线 双击",
            "Alt+Q",
            "Alt+Q",
            false,
            true,
        },
        {
            "lixteen.pcb.fanout_footprint",
            HotkeyScope::Pcb,
            "PCB 高频操作",
            "一键扇出封装 (BGA / QFN + 电源地就近打孔)",
            "对选中 BGA/QFN/LQFP 自动规划四象限狗骨或外扩扇出、电源地加粗过孔与 EP 散热过孔",
            "fanout bga qfn via power gnd escape 扇出 过孔 打孔 狗骨",
            "Alt+F",
            "Alt+F",
            false,
            true,
        },
        {
            "lixteen.pcb.zone_refill_region",
            HotkeyScope::Pcb,
            "PCB 高频操作",
            "局部重灌选区铜皮",
            "仅对与当前选区或光标所在区域相交的覆铜执行快速重灌，无需等待全板重铺",
            "zone refill local region copper 局部 重灌 覆铜 选区",
            "Alt+B",
            "Alt+B",
            false,
            true,
        },
        {
            "lixteen.pcb.zone_clear_region",
            HotkeyScope::Pcb,
            "PCB 高频操作",
            "局部清除选区铜皮",
            "仅清除与当前选区或光标所在区域相交的覆铜填充，便于局部改线",
            "zone clear unfill local region copper 局部 清除 隐藏 覆铜 选区",
            "Ctrl+Alt+B",
            "Ctrl+Alt+B",
            false,
            true,
        },
        {
            "lixteen.pcb.dxf_outline_origin",
            HotkeyScope::Pcb,
            "PCB 高频操作",
            "非正交 DXF 板框导入与原点精确定位...",
            "导入含斜边/圆弧/槽孔的非正交 DXF 至 Edge.Cuts，并一键将辅助/网格原点对齐板框基准点",
            "dxf outline edge cuts origin align 非正交 板框 导入 原点 定位",
            "Ctrl+Shift+O",
            "Ctrl+Shift+O",
            false,
            true,
        },
        // ---- 封装编辑器高频快捷键 (Footprint Studio) ----
        {
            "lixteen.fp.place_pad",
            HotkeyScope::Footprint,
            "封装编辑器 · 放置与焊盘栈",
            "放置焊盘",
            "进入封装焊盘放置模式，途中按 Tab 即改尺寸与编号并自动递增",
            "pad place 放焊盘 封装",
            "P",
            "P",
            false,
            true,
        },
        {
            "lixteen.fp.padstack_manager",
            HotkeyScope::Footprint,
            "封装编辑器 · 放置与焊盘栈",
            "可复用命名焊盘栈管理器...",
            "管理可复用焊盘栈模板并实时计算阻焊桥，改一处同步全封装同类焊盘",
            "padstack template 焊盘栈 模板 阻焊桥 联动",
            "Shift+P",
            "Shift+P",
            false,
            true,
        },
        {
            "lixteen.fp.multi_array",
            HotkeyScope::Footprint,
            "封装编辑器 · 阵列与重编号",
            "一焊盘智能多边阵列...",
            "由单个母焊盘一次生成双排 SOP、四边 QFN+EP、BGA 镂空网格或单排阵列",
            "array batch copy sop qfn bga step repeat 批量 复制 阵列 焊盘",
            "A",
            "A",
            false,
            true,
        },
        {
            "lixteen.fp.renumber_pads",
            HotkeyScope::Footprint,
            "封装编辑器 · 阵列与重编号",
            "一键扫线 / 点选重编号焊盘...",
            "按顺序点击焊盘快速重新编号，支持顺逆时针与 BGA 球号",
            "renumber enumerate pins 重编号 编号 焊盘",
            "N",
            "Shift+N",
            false,
            true,
        },
        {
            "lixteen.fp.ep_stencil_vias",
            HotkeyScope::Footprint,
            "封装编辑器 · 阵列与重编号",
            "中心散热焊盘 EP 钢网分窗 + 散热过孔",
            "自动生成 62% 矩阵钢网开窗与防漏锡散热过孔阵列",
            "ep thermal pad paste stencil via 散热焊盘 钢网 分窗 过孔",
            "Shift+V",
            "Shift+V",
            false,
            true,
        },
        {
            "lixteen.fp.pad_table",
            HotkeyScope::Footprint,
            "封装编辑器 · 阵列与重编号",
            "表格化焊盘坐标全表编辑...",
            "以表格方式批量查看与修改焊盘坐标、尺寸与阻焊开窗",
            "pad table spreadsheet 焊盘 表格 批量 坐标",
            "Ctrl+Shift+P",
            "Ctrl+Shift+P",
            false,
            true,
        },
        {
            "lixteen.fp.origin_snap",
            HotkeyScope::Footprint,
            "封装编辑器 · 一键规范化",
            "一键封装原点归位（SMD 质心 / THT 1 脚）",
            "将封装原点一键对齐至焊盘几何中心或 1 脚中心，防止贴片坐标偏移",
            "origin anchor center pin1 原点 质心 归位 居中",
            "Shift+O",
            "Shift+O",
            false,
            true,
        },
        {
            "lixteen.fp.silk_clip",
            HotkeyScope::Footprint,
            "封装编辑器 · 一键规范化",
            "一键丝印避让焊盘裁切 + 细丝印 + 1 脚点",
            "自动裁切压在焊盘上的丝印（保留 >=0.15mm 净距）、统一 0.10mm 线宽并补齐 1 脚标识",
            "silkscreen clip trim pin1 丝印 裁切 避让 极性",
            "S",
            "S",
            false,
            true,
        },
        {
            "lixteen.fp.courtyard_fab",
            HotkeyScope::Footprint,
            "封装编辑器 · 一键规范化",
            "一键生成标准 Courtyard 占位框与 Fab 外框",
            "按标准余量自动生成防碰撞 Courtyard 与带 1 脚斜角的 Fab 装配框",
            "courtyard fab outline 占位框 装配框 外框",
            "C",
            "C",
            false,
            true,
        },
        {
            "lixteen.fp.density_cycle",
            HotkeyScope::Footprint,
            "封装编辑器 · 一键规范化",
            "切换封装密度（高密 _HD / 标准 N / 手焊 M）",
            "一键缩放焊盘与 Courtyard 至高密、标准或手焊密度并实时校验阻焊桥",
            "density hd nominal hand solder 高密 密度 缩放",
            "Alt+H",
            "Alt+H",
            false,
            true,
        },
        {
            "lixteen.fp.clean_all",
            HotkeyScope::Footprint,
            "封装编辑器 · 一键规范化",
            "一键全自动封装规范修复",
            "一次完成原点归位、丝印避让裁切、Courtyard/Fab 生成、EP 分窗与位号规范化",
            "clean standardize fix all 一键 规范 修复 体检",
            "Ctrl+Shift+K",
            "Ctrl+Shift+K",
            false,
            true,
        },
        {
            "lixteen.fp.toggle_dims",
            HotkeyScope::Footprint,
            "封装编辑器 · 测距与核查",
            "显隐实时关键尺寸标尺",
            "在画布实时叠加外跨距 Z、内净距 G、间距 e 与阻焊桥宽度，便于对照规格书",
            "dimension overlay span pitch bridge 尺寸 标尺 跨距 阻焊桥",
            "D",
            "D",
            false,
            true,
        },
        {
            "lixteen.fp.unit_toggle",
            HotkeyScope::Footprint,
            "封装编辑器 · 测距与核查",
            "瞬切毫米 / 密耳单位（mm <-> mil）",
            "一键在毫米与密耳单位之间切换并实时刷新画布与属性数值",
            "unit mm mil 单位 切换 毫米 密耳",
            "Q",
            "Q",
            false,
            true,
        },
        {
            "lixteen.fp.grid_cycle",
            HotkeyScope::Footprint,
            "封装编辑器 · 测距与核查",
            "智能格点快速循环",
            "在 0.05 / 0.10 / 0.25 / 0.50 / 0.65 / 1.27 mm 常用封装格点间快速循环",
            "grid cycle pitch 格点 栅格 循环",
            "G",
            "G",
            false,
            true,
        },
        {
            "lixteen.fp.lrc_check",
            HotkeyScope::Footprint,
            "封装编辑器 · 测距与核查",
            "运行实时 10 项封装规范体检 (LRC)",
            "实时核查阻焊桥、焊盘重叠、丝印压焊盘、Courtyard、原点与 EP 钢网分窗",
            "lrc check audit 体检 核查 规则 阻焊桥",
            "F9",
            "F9",
            false,
            true,
        },
        // ---- 符号编辑器高频快捷键 (Symbol Studio) ----
        {
            "lixteen.sym.batch_place_pins",
            HotkeyScope::Symbol,
            "符号编辑器 · 批量建引脚与表格",
            "批量步进放置整排引脚...",
            "按前缀、序号范围、BGA 球号序列与可选差分对一键落下整排 100mil 等距引脚",
            "batch pin array bga diff pair 批量 放置 引脚 总线",
            "A",
            "A",
            false,
            true,
        },
        {
            "lixteen.sym.excel_pin_update",
            HotkeyScope::Symbol,
            "符号编辑器 · 批量建引脚与表格",
            "外部 Excel / CSV 导入一键更改引脚定义...",
            "导入外部 .xlsx/.csv 表格按球号 Diff 精准更新引脚名、电气类型与分区",
            "excel xlsx csv import diff pin table 表格 导入 引脚 定义 更改",
            "Shift+T",
            "Shift+T",
            false,
            true,
        },
        {
            "lixteen.sym.die_length_import",
            HotkeyScope::Symbol,
            "符号编辑器 · 批量建引脚与表格",
            "导入芯片内部封装线长 / 延时表...",
            "导入原厂芯片内部打线长度/延时（自动按球号和网络名匹配），更新 PCB 自动计入等长",
            "die length delay package excel ibis 封装线长 打线 延时 等长",
            "Alt+D",
            "Alt+D",
            false,
            true,
        },
        {
            "lixteen.sym.topology_arrange",
            HotkeyScope::Symbol,
            "符号编辑器 · 拓扑与美学",
            "一键按原理图拓扑智能重排引脚",
            "按电源/地/输入/输出/差分对自动归组重排并留白，告别机械顺序排脚",
            "topology arrange group pins 拓扑 重排 分组 引脚",
            "Alt+R",
            "Alt+R",
            false,
            true,
        },
        {
            "lixteen.sym.fit_body_box",
            HotkeyScope::Symbol,
            "符号编辑器 · 拓扑与美学",
            "一键自动拟合零重叠最佳矩形外框",
            "根据左右最长引脚名称精确计算矩形外框尺寸并吸附 100mil 格点",
            "fit box rectangle overlap 自动 拟合 外框 防重叠",
            "B",
            "B",
            false,
            true,
        },
        {
            "lixteen.sym.toggle_active_low",
            HotkeyScope::Symbol,
            "符号编辑器 · 拓扑与美学",
            "一键切换低有效上划线与反相小圆圈",
            "为选中引脚快速切换 ~NAME 低有效上划线与反相小圆圈图形",
            "active low overbar invert 低有效 上划线 反相",
            "I",
            "I",
            false,
            true,
        },
        {
            "lixteen.sym.clean_all",
            HotkeyScope::Symbol,
            "符号编辑器 · 拓扑与美学",
            "一键全自动符号规范美化",
            "一次执行 100mil 格点吸附、拓扑重排、统一引脚长度与自动拟合防重叠外框",
            "clean beautify grid snap 一键 美化 规范 格点",
            "Ctrl+Shift+K",
            "Ctrl+Shift+K",
            false,
            true,
        },
        {
            "lixteen.sym.src_check",
            HotkeyScope::Symbol,
            "符号编辑器 · 核查与同步",
            "运行实时 8 项符号规则体检 (SRC)",
            "核查 100mil 格点对齐、文字防重叠、重号、电气类型与芯片片内线长配置",
            "src check footprint pin match 体检 核查 对账",
            "F9",
            "F9",
            false,
            true,
        },
    };
    return defs;
}

const WorkbenchHotkeyDef* FindWorkbenchHotkeyDef(std::string_view aId)
{
    for (const auto& def : BuiltinWorkbenchHotkeys())
    {
        if (def.id == aId)
        {
            return &def;
        }
    }
    return nullptr;
}

const std::vector<CuratedKicadActionMeta>& CuratedCoreKicadActions()
{
    static const std::vector<CuratedKicadActionMeta> metas = {
        {"eeschema.InteractiveDrawing.placeSymbol", HotkeyScope::Schematic, "放置原理图器件符号", "打开器件库选择并放置原理图器件", "place symbol component 放置 器件 符号 原理图"},
        {"eeschema.InteractiveDrawingLineWireBus.drawWires", HotkeyScope::Schematic, "绘制原理图电气连线", "开始绘制原理图节点之间的电气连接导线", "draw wire net 连线 导线 原理图"},
        {"eeschema.InteractiveDrawing.placePowerSymbol", HotkeyScope::Schematic, "放置电源 / GND 符号", "放置 VCC / 3V3 / GND 等电源地符号", "power gnd vcc 电源 地 符号"},
        {"eeschema.InteractiveDrawing.placeLabel", HotkeyScope::Schematic, "放置网络标号（全局直连）", "在原理图放置全局直连网络标号 (快捷键 N / L)", "label net 网络 标签 标号"},
        {"eeschema.InteractiveDrawing.placeGlobalLabel", HotkeyScope::Schematic, "放置全局跨页标签", "放置跨多页原理图互联的全局网络标签", "global label 全局 标签 跨页"},
        {"eeschema.InteractiveDrawing.placeNoConnect", HotkeyScope::Schematic, "放置未连接标志 (NC)", "标记悬空引脚以消除 ERC 误报", "no connect nc 未连接"},
        {"eeschema.InteractiveDrawingLineWireBus.drawBuses", HotkeyScope::Schematic, "绘制多线总线 (Bus)", "绘制信号总线群组", "bus 总线"},
        {"eeschema.InteractiveDrawing.placeBusWireEntry", HotkeyScope::Schematic, "放置总线分支入口 (Bus Entry)", "在导线与总线之间放置 45° 斜线总线分支入口", "bus entry 总线 分支 入口"},
        {"eeschema.InteractiveDrawing.placeJunction", HotkeyScope::Schematic, "放置电气连接结点", "在十字交叉导线上显式放置连接结点", "junction 结点"},
        {"eeschema.InteractiveMove.drag", HotkeyScope::Schematic, "带线正交拖动器件 (保持连线跟随)", "拖动原理图器件并保持相连的正交导线自动跟随拉伸", "drag wire 拖动 连线 跟随"},
        {"eeschema.EditorControl.setDNP", HotkeyScope::Schematic, "一键切换不贴装 (DNP / NC)", "快速标记或取消器件不贴装状态，并同步至 PCB/3D/BOM", "dnp nc 不贴装 屏蔽"},
        {"eeschema.InteractiveEdit.rotateCCW", HotkeyScope::Schematic, "旋转原理图器件 (90°)", "围绕锚点旋转当前选中或悬停的原理图对象", "rotate 旋转 原理图 器件"},
        {"eeschema.InteractiveEdit.mirrorH", HotkeyScope::Schematic, "水平镜像翻转器件", "沿垂直轴左右镜像翻转原理图符号", "mirror horizontal 水平 镜像 翻转"},
        {"eeschema.InteractiveEdit.mirrorV", HotkeyScope::Schematic, "垂直镜像翻转器件", "沿水平轴上下镜像翻转原理图符号", "mirror vertical 垂直 镜像 翻转"},
        {"common.Control.saveAs", HotkeyScope::Global, "当前文档另存为...", "将当前活动工程或图纸另存为新文件", "save as 另存为"},
        {"common.Interactive.measureTool", HotkeyScope::Global, "2D 尺寸与间距测量标尺", "在原理图或 PCB 画布上交互测量两点距离、dx/dy 与角度", "measure distance ruler 测量 测距 标尺"},
        {"common.Interactive.properties", HotkeyScope::Global, "编辑选中对象属性", "打开当前选中器件、导线或焊盘的属性对话框", "properties edit 属性 编辑"},
        {"eeschema.EditorControl.annotate", HotkeyScope::Schematic, "原理图器件自动编号", "批量检查并重排原理图器件位号", "annotate reference 位号 自动编号"},
        {"pcbnew.InteractiveRouter.SingleTrack", HotkeyScope::Pcb, "PCB 单路推挤交互布线", "启动推挤 / 绕障单路交互布线工具", "route track shove 单路 布线 走线 推挤"},
        {"pcbnew.InteractiveRouter.DiffPair", HotkeyScope::Pcb, "PCB 差分对交互布线", "沿等距规则布设 USB / MIPI / LVDS 差分对", "diff pair 差分 布线"},
        {"pcbnew.LengthTuner.TuneSingleTrack", HotkeyScope::Pcb, "单线蛇形等长调谐", "绘制蛇形绕线以匹配走线长度预算", "tune meander length 蛇形 等长 调谐"},
        {"pcbnew.InteractiveDrawing.via", HotkeyScope::Pcb, "放置独立过孔 (Via · 右侧可锁网络)", "进入独立放孔模式，右侧面板可锁定目标网络（如 GND）、一键选孔径模板与通孔/盲埋/微孔", "via 过孔 锁网 模板"},
        {"pcbnew.InteractiveDrawing.zone", HotkeyScope::Pcb, "绘制动态铜皮铺铜区 (免弹窗)", "在右侧属性栏直接预设网络/形态/热焊盘并绘制动态铜皮（支持多边形/矩形/圆形）", "zone pour copper 铺铜 覆铜 动态"},
        {"pcbnew.InteractiveDrawing.staticCopper", HotkeyScope::Pcb, "绘制静态实心铜皮 (Solid Region)", "在铜层绘制静态实心铜皮，支持自动拾取接触焊盘网络与阻焊开窗加锡", "static copper solid region 静态 铜皮 实心"},
        {"pcbnew.InteractiveDrawing.zoneCutout", HotkeyScope::Pcb, "挖空铜皮 (Zone Cutout)", "在覆铜区域内挖空多边形/矩形/圆形无铜区", "cutout void 挖空 铜皮"},
        {"pcbnew.Control.zoneDisplayToggle", HotkeyScope::Pcb, "切换覆铜实心 / 仅线框显示 (不破连通)", "纯视觉切换覆铜实心填充与仅轮廓线框显示，不破坏铺铜几何与飞线连接", "zone display toggle 显隐 覆铜 线框"},
        {"pcbnew.ZoneFiller.zoneFillAll", HotkeyScope::Pcb, "一键重新填充所有铺铜", "按设计规则计算并灌注全板所有覆铜区域", "fill zones 重铺 填充 铺铜"},
        {"pcbnew.ZoneFiller.zoneUnfillAll", HotkeyScope::Pcb, "彻底清空全部铺铜填充", "清空所有覆铜填充几何（需按 B 重灌）", "unfill zones 清除 清空 铺铜"},
        {"pcbnew.InteractiveEdit.rotateCw", HotkeyScope::Pcb, "旋转 PCB 封装 / 图元", "旋转当前选中或移动中的 PCB 封装、焊盘或文本", "rotate 旋转 pcb 封装"},
        {"pcbnew.InteractiveMove.move", HotkeyScope::Pcb, "移动器件 / 过孔 (左下角命令行 ix/iy)", "按下 M 进入移动指令，左下角弹出输入栏，点击器件或过孔显示位号/过孔并输入 ix/iy 精确定位", "move m ix iy 移动 中心 命令行 过孔"},
        {"pcbnew.InteractiveEdit.flip", HotkeyScope::Pcb, "翻面换层 (Top ⇄ Bottom)", "将选中 PCB 封装在顶层与底层之间镜像翻转", "flip top bottom 翻面 换层"},
        {"common.Control.show3DViewer", HotkeyScope::Pcb, "打开 3D 板卡装配预览", "启动硬件加速 3D PCB 渲染窗口", "3d viewer 预览 立体"},
        {"pcbnew.Interactive.measureTool", HotkeyScope::Pcb, "PCB 尺寸与间距测量工具", "在电路板画布上交互测量两点距离、dx/dy 与角度", "measure distance ruler 测量 测距"},
        {"eeschema.Align.distributeHorizontally", HotkeyScope::Schematic, "原理图横向等距分布", "沿水平方向按电气格点等距排布选中原理图对象", "distribute horizontal align 横向 等距 分布"},
        {"eeschema.Align.distributeVertically", HotkeyScope::Schematic, "原理图纵向等距分布", "沿垂直方向按电气格点等距排布选中原理图对象", "distribute vertical align 纵向 等距 分布"},
        {"eeschema.InteractiveEdit.lixteenAutoPinStubs", HotkeyScope::Schematic, "一键连续引线与增量标号", "按方向一键引出引脚短线并自动增量命名网络标号", "pin stub bus label 引线 连续 标号"},
        {"eeschema.InteractiveEdit.lixteenQuickSwapPart", HotkeyScope::Schematic, "快速替换封装与 LCSC 料号", "零断线原位替换器件封装、参数值与 LCSC 料号", "quick swap footprint lcsc 换封装 料号"},
        {"pcbnew.InteractiveEdit.lixteenFanoutFootprint", HotkeyScope::Pcb, "BGA / QFN 一键扇出与电源地打孔", "自动规划 BGA/QFN 逃逸扇出、电源地就近过孔与散热过孔", "fanout bga qfn via 扇出 打孔"},
        {"pcbnew.ZoneFiller.lixteenZoneRefillRegion", HotkeyScope::Pcb, "选区局部重灌铜皮", "仅重灌与当前选区相交的覆铜区域", "zone refill region 局部 重灌 覆铜"},
        {"pcbnew.ZoneFiller.lixteenZoneClearRegion", HotkeyScope::Pcb, "选区局部清除铜皮", "仅清除与当前选区相交的覆铜填充", "zone clear region 局部 清除 覆铜"},
        {"pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", HotkeyScope::Pcb, "非正交 DXF 板框与原点精确定位", "导入非正交 DXF 轮廓至 Edge.Cuts 并对齐辅助/网格原点", "dxf outline origin 板框 原点"},
        {"pcbnew.InteractiveDrawing.text", HotkeyScope::Pcb, "放置 PCB 图层文本 (当前活动层)", "直接在当前活动层放置 PCB 文本并在右侧属性栏实时编辑内容与所在层", "text label pcb 文本 文字 图层"},
        {"pcbnew.InteractiveDrawing.arc", HotkeyScope::Pcb, "绘制圆弧 (Arc)", "在当前图层绘制几何圆弧或圆弧板框", "arc draw 圆弧 绘制"},
        {"pcbnew.InteractiveDrawing.textSilk", HotkeyScope::Pcb, "放置丝印层文本 (T.Silk / B.Silk)", "快捷在丝印层 (T.Silk / B.Silk) 放置文本并在右侧属性栏编辑属性", "silk silkscreen text 丝印 文本 文字"},
        {"pcbnew.InteractiveDrawing.textComments", HotkeyScope::Pcb, "放置 PCB 说明文本 (User.Comments)", "快捷在 PCB 说明层 (User.Comments) 放置注释与说明文本", "comments note text 说明 注释 文本"},
        {"pcbnew.InteractiveDrawing.textbox", HotkeyScope::Pcb, "放置多行文本框 (Text Box)", "在 PCB 画布绘制带边框与换行排版的多行文本框", "textbox text box 文本框"},
        {"pcbnew.InteractiveDrawing.boardOutline", HotkeyScope::Pcb, "绘制板框外轮廓 (Edge.Cuts)", "自动切换至 Edge.Cuts 层绘制连续多边形/线段板框外轮廓", "board outline edge cuts 板框 边框"},
        {"pcbnew.InteractiveDrawing.boardOutlineRect", HotkeyScope::Pcb, "绘制矩形板框 / 矩形挖槽 (Edge.Cuts)", "自动切换至 Edge.Cuts 层绘制矩形板框或矩形镂空挖槽", "board outline rect cutout 矩形 板框 挖槽"},
        {"pcbnew.InteractiveDrawing.boardCutout", HotkeyScope::Pcb, "绘制板内挖槽 / 镂空轮廓 (Edge.Cuts)", "自动切换至 Edge.Cuts 层绘制多边形板内挖槽与开槽镂空", "board cutout slot milling 挖槽 开槽 镂空"},
        {"pcbnew.InteractiveDrawing.boardCutoutCircle", HotkeyScope::Pcb, "绘制圆形定位孔 / 圆形挖槽 (Edge.Cuts)", "自动切换至 Edge.Cuts 层绘制圆形机械孔或圆形挖槽", "board hole circle cutout 圆形 定位孔 挖槽"},
        {"pcbnew.InteractiveEdit.lixteenZoneEditBoundary", HotkeyScope::Pcb, "自由修边铜皮 (Edit Boundary)", "在铜皮边界起笔外扩或内切，落回边界自动融合或裁剪", "edit boundary copper zone 修边 铜皮 裁剪"},
        {"pcbnew.InteractiveEdit.lixteenZoneSlice", HotkeyScope::Pcb, "一刀切分铜皮 (Slice Polygon)", "沿画线一刀切分铜皮为两块独立铜皮（如 AGND / DGND 分地）", "slice split copper zone 切分 铜皮 分地"},
        {"pcbnew.InteractiveEdit.lixteenZoneConvertDynamicStatic", HotkeyScope::Pcb, "动态 ⇄ 静态铜皮一键互转", "将动态覆铜与静态实心铜皮 (Solid Region) 无损互转", "convert dynamic static solid copper 互转 铜皮"},
        {"pcbnew.InteractiveEdit.lixteenZoneToggleFreezeFill", HotkeyScope::Pcb, "冻结 / 解冻铜皮填充 (跳过 B 重铺)", "冻结选中的动态铜皮填充，全板按 B 重铺时自动跳过", "freeze lock zone fill 冻结 铜皮"},
        {"pcbnew.InteractiveEdit.lixteenZoneBooleanSubtract", HotkeyScope::Pcb, "铜皮布尔相减 (第 2 块裁第 1 块)", "用第 2 块铜皮布尔裁剪第 1 块铜皮（兼容动态/静态铜皮）", "boolean subtract copper zone 布尔 相减 铜皮"},
        {"pcbnew.InteractiveEdit.lixteenViaStitching", HotkeyScope::Pcb, "区域自动缝合过孔阵列 (Via Stitching)", "在铜皮或全板内按交错/正交网格自动避让 DRC 生成缝合过孔", "via stitching array grid 缝合 过孔 地孔"},
        {"pcbnew.InteractiveEdit.lixteenViaShielding", HotkeyScope::Pcb, "沿走线 / 板边屏蔽地孔墙 (Via Shielding)", "沿高速走线/差分对双侧或板框边缘生成屏蔽地孔墙", "via shielding fence guard 屏蔽 地孔 走线 板边"},
        {"pcbnew.InteractiveEdit.lixteenPlaceSlot", HotkeyScope::Pcb, "放置参数化挖槽 / 槽孔 (NPTH / PTH Slot)", "参数化放置合规闭合 NPTH 隔离铣槽或 PTH 金属化槽孔", "slot cutout npth pth 挖槽 槽孔 隔离槽"},
        {"pcbnew.InteractiveEdit.lixteenBoardOutlineWizard", HotkeyScope::Pcb, "参数化板框向导与一键倒角 (Fillet / Chamfer)", "参数化生成矩形/选区外扩板框或对板框一键圆角/45°/不等距倒角", "board outline chamfer fillet 板框 倒角 圆角"},
        {"pcbnew.InteractiveEdit.lixteenRotateIndividually", HotkeyScope::Pcb, "原地各自旋转 90° (Rotate Individually)", "将多选器件绕各自原点独立旋转 90°", "rotate individually 各自 旋转 原地"},
        {"pcbnew.InteractiveEdit.lixteenPackSelectionRect", HotkeyScope::Pcb, "一键矩形聚拢排布选中器件 (Pack in Rect)", "将多选器件紧凑整齐排布成矩形网格", "pack rect arrange 聚拢 排布 布局"},
        {"pcbnew.InteractiveEdit.lixteenAlignQuickBar", HotkeyScope::Pcb, "光标处快速对齐与排布浮条 (Align Quick Bar)", "在光标位置弹出对齐/等距/旋转/聚拢快捷菜单", "align quick bar popup 对齐 分布 快捷"},
        {"pcbnew.InteractiveEdit.lixteenGlossSelected", HotkeyScope::Pcb, "选中走线一键光滑整理 (Gloss Selected)", "合并选中走线共线折点并清理微小毛刺短线", "gloss smooth cleanup trace 光滑 整理 走线"},
        {"pcbnew.InteractiveEdit.lixteenPanelizeBoard", HotkeyScope::Pcb, "Lixteen 智能拼板工作台 (V-Cut / 邮票孔 / 工艺边)", "实时预览并导出非破坏性 M×N 拼板 _panel.kicad_pcb（含工艺边、定位孔、Mark 点）", "panelize vcut mouse bites 拼板 工艺边 邮票孔"},
        {"common.Control.gridNext", HotkeyScope::Global, "快捷循环切换画布栅格 (G)", "在原理图或 PCB 中快速循环切换预设栅格间距并同步底栏显示", "grid next cycle 栅格 格点 切换 步进"},
        {"common.Control.editGrids", HotkeyScope::Global, "快捷栅格属性与自定义 (Shift+G)", "呼出快捷栅格属性浮窗，设置栅格显隐、点状/线状样式及自定义 X/Y 间距", "grid properties custom settings 栅格 属性 自定义 网格"},
        {"pcbnew.PadTool.placePad", HotkeyScope::Footprint, "放置封装焊盘", "进入封装焊盘放置工具，放置中可调整尺寸与编号", "pad place 焊盘 放置 封装"},
        {"pcbnew.PadTool.enumeratePads", HotkeyScope::Footprint, "一键扫线重编号焊盘", "按顺序点击焊盘快速重新编号", "pad renumber enumerate 重编号 焊盘"},
        {"pcbnew.ModuleEditor.padTable", HotkeyScope::Footprint, "打开焊盘全表编辑", "表格化批量查看与修改封装焊盘尺寸、坐标与片内线长", "pad table 焊盘 表格 批量"},
        {"pcbnew.ModuleEditor.checkFootprint", HotkeyScope::Footprint, "封装规则体检", "执行封装规范与焊盘合法性检查", "check footprint lrc 体检 检查 封装"},
        {"eeschema.SymbolEditor.placePin", HotkeyScope::Symbol, "放置原理图符号引脚", "在符号画布上放置电气引脚并自动递增编号", "pin place 引脚 放置 符号"},
        {"eeschema.SymbolEditor.pinTable", HotkeyScope::Symbol, "打开符号引脚全表", "以电子表格形式查看并批量修改符号引脚定义", "pin table 引脚 表格 符号"},
        {"eeschema.SymbolEditor.checkSymbol", HotkeyScope::Symbol, "符号规则体检", "执行符号格点对齐、重号与电气属性核查", "check symbol src 体检 检查 符号"},
    };
    return metas;
}

const CuratedKicadActionMeta* FindCuratedCoreKicadAction(std::string_view aActionName)
{
    for (const auto& meta : CuratedCoreKicadActions())
    {
        if (meta.action_name == aActionName)
        {
            return &meta;
        }
    }
    return nullptr;
}

std::string NormalizeShortcutString(std::string_view aRaw)
{
    std::string rem = TrimAscii(aRaw);
    if (rem.empty())
    {
        return {};
    }

    if (rem == "+" || LowerAscii(rem) == "spacebar")
    {
        return NormalizeBaseKey(rem);
    }

    bool hasCtrl  = false;
    bool hasAlt   = false;
    bool hasShift = false;
    bool hasMeta  = false;

    while (true)
    {
        const std::size_t plusPos = rem.find('+');
        if (plusPos == std::string::npos || plusPos == 0)
        {
            break;
        }
        const std::string prefix = LowerAscii(TrimAscii(std::string_view(rem).substr(0, plusPos)));
        bool matchedModifier = true;
        if (prefix == "ctrl" || prefix == "control" || prefix == "cmd")
        {
            hasCtrl = true;
        }
        else if (prefix == "alt" || prefix == "option" || prefix == "opt")
        {
            hasAlt = true;
        }
        else if (prefix == "shift")
        {
            hasShift = true;
        }
        else if (prefix == "meta" || prefix == "win" || prefix == "super")
        {
            hasMeta = true;
        }
        else
        {
            matchedModifier = false;
        }

        if (!matchedModifier)
        {
            break;
        }

        rem = TrimAscii(std::string_view(rem).substr(plusPos + 1));
    }

    const std::string base = NormalizeBaseKey(rem);
    if (base.empty())
    {
        return {};
    }

    std::string out;
    if (hasCtrl)
    {
        out += "Ctrl+";
    }
    if (hasAlt)
    {
        out += "Alt+";
    }
    if (hasShift)
    {
        out += "Shift+";
    }
    if (hasMeta)
    {
        out += "Meta+";
    }
    out += base;
    return out;
}

bool IsReservedSystemShortcut(std::string_view aCanonical)
{
    const std::string norm = NormalizeShortcutString(aCanonical);
    return norm == "Alt+F4" || norm == "Ctrl+Tab" || norm == "Ctrl+Shift+Tab";
}

bool IsSafeMenuAcceleratorShortcut(std::string_view aCanonical)
{
    const std::string norm = NormalizeShortcutString(aCanonical);
    if (norm.empty() || IsReservedSystemShortcut(norm))
    {
        return false;
    }

    // Never place bare text-editing shortcuts into wxMenu accelerators because
    // MSW intercepts them before embedded rich-edit/search controls receive them.
    if (norm == "Ctrl+A" || norm == "Ctrl+C" || norm == "Ctrl+V" ||
        norm == "Ctrl+X" || norm == "Ctrl+Z" || norm == "Ctrl+Y" ||
        norm == "Del" || norm == "Back")
    {
        return false;
    }

    if (norm.rfind("Ctrl+", 0) == 0 || norm.rfind("Alt+", 0) == 0)
    {
        return true;
    }

    if (norm.size() >= 2 && norm[0] == 'F' && std::isdigit(static_cast<unsigned char>(norm[1])))
    {
        return true;
    }

    return false;
}

bool ScopesCanConflict(HotkeyScope aFirst, HotkeyScope aSecond)
{
    return aFirst == aSecond ||
           aFirst == HotkeyScope::Global ||
           aSecond == HotkeyScope::Global;
}

std::string NormalizeHotkeyProfileName(std::string_view aRaw)
{
    const std::string low = LowerAscii(TrimAscii(aRaw));
    if (low == "allegro" || low == "cadence" || low == "orcad")
        return "allegro";
    if (low == "pads" || low == "mentor")
        return "pads";
    if (low == "lceda" || low == "easyeda" || low == "jlc")
        return "lceda";
    if (low == "kicad")
        return "kicad";
    return "ad";
}

const std::map<std::string, std::string>& GetProfileKicadActionPreset(std::string_view aProfile)
{
    const std::string prof = NormalizeHotkeyProfileName(aProfile);

    static const std::map<std::string, std::string> kEmpty;
    static const std::map<std::string, std::string> kAd = {
        {"eeschema.InteractiveDrawingLineWireBus.drawWires", "W"},
        {"eeschema.InteractiveDrawing.placeLabel", "N"},
        {"eeschema.InteractiveDrawing.placeBusWireEntry", "U"},
        {"common.Control.gridNext", "G"},
        {"common.Control.editGrids", "Shift+G"},
        {"eeschema.InteractiveMove.drag", "Shift+D"},
        {"eeschema.EditorControl.setDNP", "Alt+D"},
        {"pcbnew.InteractiveRouter.DragFreeAngle", "Shift+D"},
        {"eeschema.InteractiveEdit.rotateCCW", "Space"},
        {"pcbnew.InteractiveRouter.SingleTrack", "X"},
        {"pcbnew.InteractiveEdit.rotateCw", "Space"},
        {"pcbnew.InteractiveEdit.flip", "L"},
        {"pcbnew.InteractiveEdit.moveExact", "Shift+M"},
        {"common.Interactive.measureTool", "Ctrl+Shift+M"},
        {"pcbnew.ZoneFiller.zoneFillAll", "B"},
        {"pcbnew.Control.zoneDisplayToggle", "Shift+B"},
        {"pcbnew.InteractiveDrawing.via", "V"},
        {"pcbnew.InteractiveDrawing.text", "Ctrl+Shift+T"},
        {"pcbnew.InteractiveDrawing.textSilk", "Alt+T"},
        {"pcbnew.InteractiveDrawing.textComments", "Alt+Shift+T"},
        {"pcbnew.InteractiveEdit.lixteenAlignQuickBar", "Shift+A"},
        {"pcbnew.InteractiveEdit.lixteenRotateIndividually", "Alt+R"},
        {"pcbnew.InteractiveEdit.lixteenGlossSelected", "Ctrl+Alt+G"},
        {"eeschema.EditorControl.annotate", "Shift+A"},
        {"pcbnew.InteractiveDrawing.zone", "Alt+Z"},
        {"pcbnew.InteractiveDrawing.staticCopper", "Alt+P"},
        {"pcbnew.InteractiveEdit.lixteenZoneEditBoundary", "Alt+E"},
        {"pcbnew.InteractiveEdit.lixteenZoneToggleFreezeFill", "Shift+Z"},
        {"pcbnew.InteractiveEdit.lixteenZoneSlice", "Alt+X"},
        {"pcbnew.InteractiveEdit.lixteenViaStitching", "Alt+V"},
        {"pcbnew.InteractiveEdit.lixteenViaShielding", "Alt+Y"},
        {"pcbnew.InteractiveDrawing.boardOutline", "Alt+O"},
        {"pcbnew.InteractiveDrawing.boardCutout", "Alt+U"},
    };
    static const std::map<std::string, std::string> kAllegro = {
        {"eeschema.InteractiveDrawingLineWireBus.drawWires", "W"},
        {"eeschema.InteractiveDrawing.placeSymbol", "P"},
        {"eeschema.InteractiveDrawing.placePowerSymbol", "F"},
        {"eeschema.InteractiveDrawing.placeLabel", "N"},
        {"eeschema.InteractiveDrawing.placeBusWireEntry", "U"},
        {"common.Control.gridNext", "G"},
        {"common.Control.editGrids", "Shift+G"},
        {"eeschema.InteractiveMove.drag", "Shift+D"},
        {"eeschema.EditorControl.setDNP", "Alt+D"},
        {"pcbnew.InteractiveRouter.DragFreeAngle", "Shift+D"},
        {"eeschema.InteractiveEdit.rotateCCW", "R"},
        {"pcbnew.InteractiveRouter.SingleTrack", "F3"},
        {"pcbnew.InteractiveMove.move", "F4"},
        {"pcbnew.InteractiveRouter.Slide", "F5"},
        {"pcbnew.InteractiveEdit.rotateCw", "R"},
        {"pcbnew.InteractiveEdit.flip", "F"},
        {"pcbnew.InteractiveEdit.moveExact", "Shift+M"},
        {"common.Interactive.measureTool", "Ctrl+Shift+M"},
        {"pcbnew.InteractiveDrawing.text", "Ctrl+Shift+T"},
        {"pcbnew.InteractiveDrawing.textSilk", "Alt+T"},
        {"pcbnew.InteractiveDrawing.textComments", "Alt+Shift+T"},
        {"pcbnew.InteractiveEdit.lixteenAlignQuickBar", "Shift+A"},
        {"pcbnew.InteractiveEdit.lixteenRotateIndividually", "Alt+R"},
        {"pcbnew.InteractiveEdit.lixteenGlossSelected", "Ctrl+Alt+G"},
    };
    static const std::map<std::string, std::string> kPads = {
        {"eeschema.InteractiveDrawingLineWireBus.drawWires", "F2"},
        {"eeschema.InteractiveDrawing.placeSymbol", "A"},
        {"eeschema.InteractiveDrawing.placeLabel", "N"},
        {"eeschema.InteractiveDrawing.placeBusWireEntry", "U"},
        {"common.Control.gridNext", "G"},
        {"common.Control.editGrids", "Shift+G"},
        {"eeschema.InteractiveMove.drag", "Shift+D"},
        {"eeschema.EditorControl.setDNP", "Alt+D"},
        {"pcbnew.InteractiveRouter.DragFreeAngle", "Shift+D"},
        {"eeschema.InteractiveEdit.rotateCCW", "Ctrl+R"},
        {"pcbnew.InteractiveRouter.SingleTrack", "F2"},
        {"pcbnew.InteractiveMove.move", "Ctrl+E"},
        {"pcbnew.InteractiveEdit.rotateCw", "Ctrl+R"},
        {"pcbnew.InteractiveEdit.flip", "F"},
        {"pcbnew.InteractiveEdit.moveExact", "Shift+M"},
        {"pcbnew.Interactive.measureTool", "Q"},
        {"pcbnew.InteractiveDrawing.text", "Ctrl+Shift+T"},
        {"pcbnew.InteractiveDrawing.textSilk", "Alt+T"},
        {"pcbnew.InteractiveDrawing.textComments", "Alt+Shift+T"},
        {"pcbnew.InteractiveEdit.lixteenAlignQuickBar", "Shift+A"},
        {"pcbnew.InteractiveEdit.lixteenRotateIndividually", "Alt+R"},
        {"pcbnew.InteractiveEdit.lixteenGlossSelected", "Ctrl+Alt+G"},
    };
    static const std::map<std::string, std::string> kLceda = {
        {"eeschema.InteractiveDrawingLineWireBus.drawWires", "W"},
        {"eeschema.InteractiveDrawing.placeLabel", "N"},
        {"eeschema.InteractiveDrawing.placeBusWireEntry", "U"},
        {"common.Control.gridNext", "G"},
        {"common.Control.editGrids", "Shift+G"},
        {"eeschema.InteractiveMove.drag", "Shift+D"},
        {"eeschema.EditorControl.setDNP", "Alt+D"},
        {"pcbnew.InteractiveRouter.DragFreeAngle", "Shift+D"},
        {"eeschema.InteractiveDrawing.placePowerSymbol", "Alt+P"},
        {"eeschema.InteractiveEdit.rotateCCW", "Space"},
        {"eeschema.InteractiveEdit.mirrorH", "X"},
        {"eeschema.InteractiveEdit.mirrorV", "Y"},
        {"pcbnew.InteractiveRouter.SingleTrack", "Alt+W"},
        {"pcbnew.InteractiveRouter.DiffPair", "Alt+D"},
        {"pcbnew.InteractiveEdit.rotateCw", "Space"},
        {"pcbnew.InteractiveEdit.flip", "F"},
        {"pcbnew.ZoneFiller.zoneFillAll", "Shift+B"},
        {"common.Interactive.measureTool", "Alt+M"},
        {"pcbnew.InteractiveDrawing.text", "Ctrl+Shift+T"},
        {"pcbnew.InteractiveDrawing.textSilk", "Alt+T"},
        {"pcbnew.InteractiveDrawing.textComments", "Alt+Shift+T"},
        {"pcbnew.InteractiveEdit.lixteenAlignQuickBar", "Shift+A"},
        {"pcbnew.InteractiveEdit.lixteenRotateIndividually", "Alt+R"},
        {"pcbnew.InteractiveEdit.lixteenGlossSelected", "Ctrl+Alt+G"},
    };

    if (prof == "ad")      return kAd;
    if (prof == "allegro") return kAllegro;
    if (prof == "pads")    return kPads;
    if (prof == "lceda")   return kLceda;
    return kEmpty;
}

std::string GetDefaultWorkbenchHotkey(std::string_view aId, std::string_view aProfile)
{
    const WorkbenchHotkeyDef* def = FindWorkbenchHotkeyDef(aId);
    if (!def)
    {
        return {};
    }
    const std::string prof = NormalizeHotkeyProfileName(aProfile);
    if (prof == "kicad")
        return def->default_kicad_key;

    if (prof == "allegro")
    {
        // Keep F3 (Add Connect) & F4 (Move) conflict-free in Allegro mode
        if (aId == "lixteen.quick_find_next")     return "Ctrl+G";
        if (aId == "lixteen.cross_probe_shuttle") return "Ctrl+Shift+X";
        if (aId == "lixteen.sch.ad_rotate")       return "R";
        if (aId == "lixteen.pcb.ad_rotate")       return "R";
        if (aId == "lixteen.sch.ad_draw_wire")    return "W";
        if (aId == "lixteen.pcb.ad_route_track")  return "F3";
    }
    else if (prof == "pads")
    {
        if (aId == "lixteen.sch.ad_rotate")       return "Ctrl+R";
        if (aId == "lixteen.pcb.ad_rotate")       return "Ctrl+R";
        if (aId == "lixteen.sch.ad_draw_wire")    return "F2";
        if (aId == "lixteen.pcb.ad_route_track")  return "F2";
    }
    else if (prof == "lceda")
    {
        if (aId == "lixteen.sch.ad_draw_wire")    return "W";
        if (aId == "lixteen.pcb.ad_route_track")  return "Alt+W";
    }

    return def->default_ad_key;
}

// A new factory shortcut must not take over an existing user assignment on upgrade.
static bool claimedByUser(const HotkeyCustomConfig& config, HotkeyScope scope,
                          const std::string& key)
{
    if (key.empty())
        return false;
    for (const auto& [id, value] : config.workbench_overrides)
    {
        const auto* def = FindWorkbenchHotkeyDef(id);
        if (def && ScopesCanConflict(scope, def->scope) && key == NormalizeShortcutString(value))
            return true;
    }
    for (const auto& [id, value] : config.kicad_action_overrides)
    {
        if (ScopesCanConflict(scope, InferKicadActionScope(id)) && key == NormalizeShortcutString(value))
            return true;
    }
    return false;
}

std::string ResolveWorkbenchHotkey(std::string_view aId,
                                   std::string_view aProfile,
                                   const HotkeyCustomConfig& aCfg)
{
    const auto it = aCfg.workbench_overrides.find(std::string(aId));
    if (it != aCfg.workbench_overrides.end())
    {
        return NormalizeShortcutString(it->second);
    }
    const auto key = GetDefaultWorkbenchHotkey(aId, aProfile);
    const auto* def = FindWorkbenchHotkeyDef(aId);
    return def && claimedByUser(aCfg, def->scope, key) ? std::string() : key;
}

HotkeyScope InferKicadActionScope(std::string_view aActionName)
{
    if (const CuratedKicadActionMeta* meta = FindCuratedCoreKicadAction(aActionName))
    {
        return meta->scope;
    }
    if (aActionName.rfind("eeschema.SymbolEditor.", 0) == 0 ||
        aActionName.rfind("symboleditor.", 0) == 0)
    {
        return HotkeyScope::Symbol;
    }
    if (aActionName.rfind("pcbnew.ModuleEditor.", 0) == 0 ||
        aActionName.rfind("pcbnew.PadTool.", 0) == 0 ||
        aActionName.rfind("fpedit.", 0) == 0)
    {
        return HotkeyScope::Footprint;
    }
    if (aActionName.rfind("eeschema.", 0) == 0)
    {
        return HotkeyScope::Schematic;
    }
    if (aActionName.rfind("pcbnew.", 0) == 0)
    {
        return HotkeyScope::Pcb;
    }
    return HotkeyScope::Global;
}

std::string LookupUpstreamKicadActionDefaultHotkey(std::string_view aActionName)
{
    static const std::map<std::string_view, std::string_view> kUpstreamDefaults = {
        {"common.Control.save", "Ctrl+S"},
        {"common.Control.saveAs", "Ctrl+Shift+S"},
        {"common.Interactive.measureTool", "Ctrl+Shift+M"},
        {"common.Interactive.properties", "E"},
        {"common.Control.gridNext", "N"},
        {"common.Control.zoomCenter", "F4"},
        {"eeschema.InteractiveDrawing.placeSymbol", "A"},
        {"eeschema.InteractiveDrawingLineWireBus.drawWires", "W"},
        {"eeschema.InteractiveDrawing.placePowerSymbol", "P"},
        {"eeschema.InteractiveDrawing.placeLabel", "L"},
        {"eeschema.InteractiveDrawing.placeGlobalLabel", "Ctrl+L"},
        {"eeschema.InteractiveDrawing.placeNoConnect", "Q"},
        {"eeschema.InteractiveDrawingLineWireBus.drawBuses", "B"},
        {"eeschema.InteractiveDrawing.placeBusWireEntry", "Z"},
        {"eeschema.InteractiveDrawing.placeJunction", "J"},
        {"eeschema.InteractiveMove.move", "M"},
        {"eeschema.InteractiveMove.drag", "G"},
        {"eeschema.EditorControl.setDNP", "Shift+D"},
        {"eeschema.InteractiveEdit.rotateCCW", "R"},
        {"eeschema.InteractiveEdit.mirrorH", "X"},
        {"eeschema.InteractiveEdit.mirrorV", "Y"},
        {"eeschema.Align.distributeHorizontally", "Alt+Shift+H"},
        {"eeschema.Align.distributeVertically", "Alt+Shift+V"},
        {"eeschema.InteractiveEdit.lixteenAutoPinStubs", "Alt+B"},
        {"eeschema.InteractiveEdit.lixteenQuickSwapPart", "Alt+Q"},
        {"pcbnew.InteractiveRouter.SingleTrack", "X"},
        {"pcbnew.InteractiveRouter.DiffPair", "6"},
        {"pcbnew.LengthTuner.TuneSingleTrack", "7"},
        {"pcbnew.InteractiveDrawing.via", "Ctrl+Shift+X"},
        {"pcbnew.InteractiveDrawing.zone", "Ctrl+Shift+Z"},
        {"pcbnew.InteractiveDrawing.zoneCutout", "Shift+C"},
        {"pcbnew.InteractiveDrawing.arc", "Ctrl+Shift+A"},
        {"pcbnew.InteractiveDrawing.line", "Ctrl+Shift+L"},
        {"pcbnew.InteractiveDrawing.bezier", "Ctrl+Shift+B"},
        {"pcbnew.ZoneFiller.zoneFillAll", "B"},
        {"pcbnew.InteractiveEdit.rotateCw", "R"},
        {"pcbnew.InteractiveMove.move", "M"},
        {"pcbnew.InteractiveEdit.flip", "F"},
        {"common.Control.show3DViewer", "Alt+3"},
        {"pcbnew.InteractiveEdit.lixteenFanoutFootprint", "Alt+F"},
        {"pcbnew.ZoneFiller.lixteenZoneRefillRegion", "Alt+B"},
        {"pcbnew.ZoneFiller.lixteenZoneClearRegion", "Ctrl+Alt+B"},
        {"pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", "Ctrl+Shift+O"},
    };
    const auto it = kUpstreamDefaults.find(aActionName);
    return (it != kUpstreamDefaults.end()) ? NormalizeShortcutString(it->second) : std::string();
}

namespace
{

int ActionClaimDomain(std::string_view aActionName)
{
    if (aActionName.rfind("eeschema.", 0) == 0)
        return 1;
    if (aActionName.rfind("pcbnew.", 0) == 0)
        return 2;
    return 0;
}

bool DomainsOverlap(int aDomA, int aDomB)
{
    return aDomA == 0 || aDomB == 0 || aDomA == aDomB;
}

}  // namespace

std::string ResolveProfileDefaultKicadActionHotkey(std::string_view aActionName,
                                                   std::string_view aProfile,
                                                   std::string_view aUpstreamDefaultKey)
{
    const std::string prof   = NormalizeHotkeyProfileName(aProfile);
    const auto&       preset = GetProfileKicadActionPreset(prof);
    if (const auto pit = preset.find(std::string(aActionName)); pit != preset.end())
    {
        return NormalizeShortcutString(pit->second);
    }

    const std::string upDef = !aUpstreamDefaultKey.empty()
                                  ? NormalizeShortcutString(aUpstreamDefaultKey)
                                  : LookupUpstreamKicadActionDefaultHotkey(aActionName);
    if (upDef.empty())
    {
        return {};
    }

    const int myDom = ActionClaimDomain(aActionName);

    // 1. Check if claimed by another action in GetProfileKicadActionPreset(prof)
    for (const auto& [otherAct, otherKey] : preset)
    {
        if (otherAct == aActionName)
            continue;
        if (DomainsOverlap(myDom, ActionClaimDomain(otherAct)) &&
            NormalizeShortcutString(otherKey) == upDef)
        {
            return {};
        }
    }

    // 2. Check if claimed by a reserved global BuiltinWorkbenchHotkeys() default
    // (excluding Ctrl+S save_active_doc which intentionally coexists with common.Control.save).
    for (const auto& wb : BuiltinWorkbenchHotkeys())
    {
        if (wb.scope != HotkeyScope::Global || wb.id == "lixteen.save_active_doc")
            continue;
        const std::string wbDef = NormalizeShortcutString(GetDefaultWorkbenchHotkey(wb.id, prof));
        if (!wbDef.empty() && wbDef == upDef)
        {
            return {};
        }
    }

    return upDef;
}

std::string ResolveEffectiveKicadActionHotkey(std::string_view          aActionName,
                                              std::string_view          aProfile,
                                              const HotkeyCustomConfig& aCfg,
                                              std::string_view          aUpstreamDefaultKey)
{
    const auto it = aCfg.kicad_action_overrides.find(std::string(aActionName));
    if (it != aCfg.kicad_action_overrides.end())
    {
        return NormalizeShortcutString(it->second);
    }
    const auto key = ResolveProfileDefaultKicadActionHotkey(aActionName, aProfile, aUpstreamDefaultKey);
    return claimedByUser(aCfg, InferKicadActionScope(aActionName), key) ? std::string() : key;
}

std::size_t CountCustomizedHotkeys(std::string_view aProfile, const HotkeyCustomConfig& aCfg)
{
    const std::string prof = NormalizeHotkeyProfileName(aProfile);
    std::size_t       cnt  = 0;

    for (const auto& [wbId, rawKey] : aCfg.workbench_overrides)
    {
        if (!FindWorkbenchHotkeyDef(wbId))
            continue;
        const std::string curKey = NormalizeShortcutString(rawKey);
        const std::string defKey = NormalizeShortcutString(GetDefaultWorkbenchHotkey(wbId, prof));
        if (curKey != defKey)
        {
            ++cnt;
        }
    }

    for (const auto& [actName, rawKey] : aCfg.kicad_action_overrides)
    {
        if (actName.empty())
            continue;
        const std::string curKey = NormalizeShortcutString(rawKey);
        const std::string defKey = ResolveProfileDefaultKicadActionHotkey(actName, prof);
        if (curKey != defKey)
        {
            ++cnt;
        }
    }

    return cnt;
}

bool IsMirroredWorkbenchKicadActionPair(std::string_view aWorkbenchId, std::string_view aKicadActionName)
{
    static constexpr std::pair<std::string_view, std::string_view> kMirrors[] = {
        {"lixteen.sch.ad_rotate", "eeschema.InteractiveEdit.rotateCCW"},
        {"lixteen.pcb.ad_rotate", "pcbnew.InteractiveEdit.rotateCw"},
        {"lixteen.sch.ad_draw_wire", "eeschema.InteractiveDrawingLineWireBus.drawWires"},
        {"lixteen.pcb.ad_route_track", "pcbnew.InteractiveRouter.SingleTrack"},
        {"lixteen.sch.distribute_h", "eeschema.Align.distributeHorizontally"},
        {"lixteen.sch.distribute_v", "eeschema.Align.distributeVertically"},
        {"lixteen.sch.auto_pin_stubs", "eeschema.InteractiveEdit.lixteenAutoPinStubs"},
        {"lixteen.sch.quick_swap_part", "eeschema.InteractiveEdit.lixteenQuickSwapPart"},
        {"lixteen.pcb.fanout_footprint", "pcbnew.InteractiveEdit.lixteenFanoutFootprint"},
        {"lixteen.pcb.zone_refill_region", "pcbnew.ZoneFiller.lixteenZoneRefillRegion"},
        {"lixteen.pcb.zone_clear_region", "pcbnew.ZoneFiller.lixteenZoneClearRegion"},
        {"lixteen.pcb.dxf_outline_origin", "pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin"},
        {"lixteen.fp.grid_cycle", "common.Control.gridNext"},
    };
    for (const auto& [wbId, actName] : kMirrors)
    {
        if (wbId == aWorkbenchId && actName == aKicadActionName)
            return true;
    }
    return false;
}

std::string ResolveContextualPartsDbTab(bool aIsPcbActive)
{
    return aIsPcbActive ? "footprints" : "parts";
}

bool IsSerifFontUnsuitableForPcbSilkscreen(std::string_view aFontName)
{
    const std::string low = LowerAscii(TrimAscii(aFontName));
    return low == "times new roman" || low == "times" || low == "georgia" ||
           low == "simsun" || low == "nsimsun" || low == "fangsong";
}

std::string SanitizePcbSilkscreenDefaultFont(std::string_view aRequestedFont)
{
    const std::string trimmed = TrimAscii(aRequestedFont);
    if (trimmed.empty() || IsSerifFontUnsuitableForPcbSilkscreen(trimmed))
    {
        return "KiCad Font";
    }
    return trimmed;
}

namespace
{

bool StartsWithBracketedIdentifier(std::string_view aText)
{
    const std::string t = TrimAscii(aText);
    return !t.empty() && t.front() == '[' && t.find(']') != std::string::npos;
}

bool LooksLikeLeadingCoordText(std::string_view aText)
{
    const std::string t = TrimAscii(aText);
    if (t.empty())
        return false;
    if (t.front() == '@' || t.front() == '(')
    {
        return t.find("mm") != std::string::npos || t.find("mil") != std::string::npos;
    }
    return false;
}

std::string StripLeadingCoordPrefix(std::string_view aText)
{
    std::string t = TrimAscii(aText);
    if (!LooksLikeLeadingCoordText(t))
        return t;
    const std::size_t closeParen = t.find(')');
    if (closeParen != std::string::npos && closeParen + 1 < t.size())
    {
        std::string rest = TrimAscii(std::string_view(t).substr(closeParen + 1));
        while (!rest.empty() && (rest.front() == ':' || rest.front() == '-' || rest.front() == '/'))
        {
            rest.erase(rest.begin());
            rest = TrimAscii(rest);
        }
        if (!rest.empty())
            return rest;
    }
    return t;
}

struct ParsedDiagSide
{
    std::string ref;
    std::string pin;
    std::string pin_name;
    std::string net;
};

ParsedDiagSide ParseDiagDetailLine(std::string_view aRawLine)
{
    ParsedDiagSide out;
    std::string    line = TrimAscii(aRawLine);
    if (line.empty())
        return out;

    // Strip leading @(x, y mm): prefix if present
    if (line.front() == '@')
    {
        const std::size_t colonPos = line.find(':');
        if (colonPos != std::string::npos && colonPos + 1 < line.size())
        {
            line = TrimAscii(std::string_view(line).substr(colonPos + 1));
        }
    }

    auto isRefToken = [](std::string_view tok) -> bool
    {
        if (tok.size() < 2 || tok.size() > 16)
            return false;
        if (!std::isalpha(static_cast<unsigned char>(tok.front())))
            return false;
        bool hasDigitOrQ = false;
        for (char c : tok)
        {
            const unsigned char uc = static_cast<unsigned char>(c);
            if (std::isdigit(uc) || c == '?')
                hasDigitOrQ = true;
            else if (!std::isalpha(uc) && c != '_' && c != '-')
                return false;
        }
        return hasDigitOrQ;
    };

    // 1. Schematic ERC format: "Symbol U1 [Pin 5 (VDD, Power input)]" or "符号 U1 [引脚 5 (VDD, ...)]"
    for (const char* symKw : {"Symbol ", "符号 "})
    {
        const std::size_t kwPos = line.find(symKw);
        if (kwPos != std::string::npos)
        {
            const std::size_t refStart = kwPos + std::char_traits<char>::length(symKw);
            std::size_t       refEnd   = refStart;
            while (refEnd < line.size() && line[refEnd] != ' ' && line[refEnd] != '[')
                ++refEnd;
            const std::string cand = line.substr(refStart, refEnd - refStart);
            if (isRefToken(cand))
                out.ref = cand;
            break;
        }
    }

    // 2. PCB DRC Pad format: "Pad 5 [VDD] of U1 on F.Cu" or "U1 的焊盘 5 [VDD]"
    if (out.ref.empty())
    {
        const std::size_t ofPos = line.find(" of ");
        if (ofPos != std::string::npos)
        {
            const std::size_t rs = ofPos + 4;
            std::size_t       re = rs;
            while (re < line.size() && line[re] != ' ' && line[re] != ',' && line[re] != ')')
                ++re;
            const std::string cand = line.substr(rs, re - rs);
            if (isRefToken(cand))
                out.ref = cand;
        }
    }
    if (out.ref.empty())
    {
        const std::size_t dePad = line.find(" 的焊盘 ");
        if (dePad != std::string::npos)
        {
            const std::string cand = TrimAscii(std::string_view(line).substr(0, dePad));
            if (isRefToken(cand))
                out.ref = cand;
        }
    }

    for (const char* padKw : {"Pad ", "焊盘 "})
    {
        const std::size_t pPos = line.find(padKw);
        if (pPos != std::string::npos)
        {
            const std::size_t ns = pPos + std::char_traits<char>::length(padKw);
            std::size_t       ne = ns;
            while (ne < line.size() && line[ne] != ' ' && line[ne] != '[' && line[ne] != '(')
                ++ne;
            if (ne > ns)
                out.pin = "Pad " + line.substr(ns, ne - ns);
            break;
        }
    }

    // 3. Bracketed token: "[Pin 5 (VDD, Power input)]" or "[引脚 5 (VDD, ...)]" or "[NetName]"
    const std::size_t lb = line.find('[');
    const std::size_t rb = (lb != std::string::npos) ? line.find(']', lb + 1) : std::string::npos;
    if (lb != std::string::npos && rb != std::string::npos && rb > lb + 1)
    {
        const std::string inside = TrimAscii(std::string_view(line).substr(lb + 1, rb - lb - 1));
        bool              isPinBracket = false;
        for (const char* pinKw : {"Pin ", "引脚 "})
        {
            if (inside.rfind(pinKw, 0) == 0)
            {
                isPinBracket = true;
                const std::size_t ps = std::char_traits<char>::length(pinKw);
                std::size_t       pe = ps;
                while (pe < inside.size() && inside[pe] != ' ' && inside[pe] != '(')
                    ++pe;
                if (pe > ps)
                    out.pin = "Pin " + inside.substr(ps, pe - ps);
                const std::size_t op = inside.find('(', pe);
                const std::size_t cp = (op != std::string::npos) ? inside.find(')', op + 1) : std::string::npos;
                if (op != std::string::npos && cp != std::string::npos && cp > op + 1)
                {
                    const std::string pinfo = inside.substr(op + 1, cp - op - 1);
                    const std::size_t comma = pinfo.find(',');
                    const std::string pname = TrimAscii(comma != std::string::npos
                                                            ? std::string_view(pinfo).substr(0, comma)
                                                            : std::string_view(pinfo));
                    if (!pname.empty() && pname != "~" &&
                        pname.find("input") == std::string::npos &&
                        pname.find("output") == std::string::npos &&
                        pname.find("输入") == std::string::npos &&
                        pname.find("输出") == std::string::npos)
                    {
                        out.pin_name = pname;
                    }
                }
                break;
            }
        }
        if (!isPinBracket && inside != "<no net>" && inside != "<无网络>")
        {
            out.net = inside;
        }
    }

    // 4. Label / Net quotes: "Label 'SPI_CLK'" or "标号 \"SPI_CLK\""
    if (out.net.empty() && out.ref.empty())
    {
        const std::size_t q1 = line.find_first_of("'\"");
        if (q1 != std::string::npos)
        {
            const char        qc = line[q1];
            const std::size_t q2 = line.find(qc, q1 + 1);
            if (q2 != std::string::npos && q2 > q1 + 1 && (q2 - q1 - 1) <= 40)
            {
                out.net = TrimAscii(std::string_view(line).substr(q1 + 1, q2 - q1 - 1));
            }
        }
    }

    return out;
}

std::string FormatSingleSideBadge(const ParsedDiagSide& aSide)
{
    if (!aSide.ref.empty())
    {
        std::string s = aSide.ref;
        if (!aSide.pin.empty())
        {
            s += " · " + aSide.pin;
            if (!aSide.pin_name.empty())
                s += " (" + aSide.pin_name + ")";
            else if (!aSide.net.empty())
                s += " (" + aSide.net + ")";
        }
        else if (!aSide.net.empty())
        {
            s += " (" + aSide.net + ")";
        }
        return s;
    }
    return aSide.net;
}

}  // namespace

std::string ExtractDiagnosticEntityLead(std::string_view aTitle, std::string_view aDetail)
{
    if (StartsWithBracketedIdentifier(aTitle))
    {
        const std::string t  = TrimAscii(aTitle);
        const std::size_t rb = t.find(']');
        return t.substr(0, rb + 1);
    }

    std::vector<ParsedDiagSide> sides;
    std::size_t                 pos = 0;
    while (pos < aDetail.size())
    {
        const std::size_t nl   = aDetail.find('\n', pos);
        const std::string_view line = (nl == std::string_view::npos)
                                          ? aDetail.substr(pos)
                                          : aDetail.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? aDetail.size() : (nl + 1);
        const ParsedDiagSide parsed = ParseDiagDetailLine(line);
        if (!parsed.ref.empty() || !parsed.net.empty())
        {
            sides.push_back(parsed);
            if (sides.size() >= 2)
                break;
        }
    }

    if (sides.empty())
    {
        return {};
    }

    if (sides.size() >= 2)
    {
        // Two distinct nets interacting (short / clearance / conflict): [NetA ∩ NetB]
        if (!sides[0].net.empty() && !sides[1].net.empty() && sides[0].net != sides[1].net &&
            (sides[0].ref.empty() || sides[1].ref.empty()))
        {
            return "[" + sides[0].net + " ∩ " + sides[1].net + "]";
        }
        const std::string b0 = FormatSingleSideBadge(sides[0]);
        const std::string b1 = FormatSingleSideBadge(sides[1]);
        if (!b0.empty() && !b1.empty() && b0 != b1)
        {
            if (!sides[0].net.empty() && !sides[1].net.empty() && sides[0].net != sides[1].net &&
                sides[0].pin.empty() && sides[1].pin.empty())
            {
                return "[" + sides[0].net + " ∩ " + sides[1].net + "]";
            }
            return "[" + b0 + " ∩ " + b1 + "]";
        }
    }

    const std::string single = FormatSingleSideBadge(sides[0]);
    return single.empty() ? std::string() : ("[" + single + "]");
}

std::string FormatSemanticDiagnosticTitle(std::string_view aRuleOrRawTitle, std::string_view aDetail)
{
    const std::string cleanTitle = StripLeadingCoordPrefix(aRuleOrRawTitle);
    if (StartsWithBracketedIdentifier(cleanTitle))
    {
        return cleanTitle;
    }
    const std::string lead = ExtractDiagnosticEntityLead(cleanTitle, aDetail);
    if (lead.empty())
    {
        return cleanTitle;
    }
    return cleanTitle.empty() ? lead : (lead + " " + cleanTitle);
}

std::string SerializeHotkeyCustomConfigJson(const HotkeyCustomConfig& aCfg)
{
    nlohmann::json wbObj = nlohmann::json::object();
    for (const auto& [k, v] : aCfg.workbench_overrides)
    {
        if (!k.empty())
        {
            wbObj[k] = v.empty() ? std::string() : NormalizeShortcutString(v);
        }
    }

    nlohmann::json kcObj = nlohmann::json::object();
    for (const auto& [k, v] : aCfg.kicad_action_overrides)
    {
        if (!k.empty())
        {
            kcObj[k] = v.empty() ? std::string() : NormalizeShortcutString(v);
        }
    }

    const nlohmann::json root = {
        {"version", 1},
        {"workbench", std::move(wbObj)},
        {"kicad_actions", std::move(kcObj)},
    };
    return root.dump(2) + "\n";
}

bool ParseHotkeyCustomConfigJson(std::string_view aJson, HotkeyCustomConfig& aOutCfg)
{
    const nlohmann::json root = nlohmann::json::parse(aJson.begin(), aJson.end(), nullptr, false);
    if (!root.is_object())
    {
        return false;
    }

    HotkeyCustomConfig parsed;
    if (root.contains("workbench") && root["workbench"].is_object())
    {
        for (const auto& [k, v] : root["workbench"].items())
        {
            if (v.is_string() && !k.empty())
            {
                parsed.workbench_overrides[k] = NormalizeShortcutString(v.get<std::string>());
            }
        }
    }
    if (root.contains("kicad_actions") && root["kicad_actions"].is_object())
    {
        for (const auto& [k, v] : root["kicad_actions"].items())
        {
            if (v.is_string() && !k.empty())
            {
                parsed.kicad_action_overrides[k] = NormalizeShortcutString(v.get<std::string>());
            }
        }
    }

    aOutCfg = std::move(parsed);
    return true;
}

}  // namespace lixteen::workbench
