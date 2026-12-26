#include "lixteen/workbench/help_center_catalog.h"
#include "lixteen/util/str.h"
#include "lixteen/version.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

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

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

std::string ScopeToKey(HotkeyScope aScope)
{
    switch (aScope)
    {
    case HotkeyScope::Global:    return "global";
    case HotkeyScope::Schematic: return "schematic";
    case HotkeyScope::Pcb:       return "pcb";
    case HotkeyScope::Footprint: return "footprint";
    case HotkeyScope::Symbol:    return "symbol";
    }
    return "global";
}

std::string ScopeKeyToLabel(std::string_view aKey)
{
    if (aKey == "global")    return "全局与工作台";
    if (aKey == "schematic") return "原理图";
    if (aKey == "pcb")       return "PCB 版图";
    if (aKey == "viewer3d")  return "3D 视图";
    if (aKey == "footprint") return "封装工作室";
    if (aKey == "symbol")    return "符号工作室";
    return "全局与工作台";
}

std::vector<std::string> SplitWhitespaceTokens(std::string_view aQuery)
{
    std::vector<std::string> tokens;
    std::string              cur;
    for (char ch : aQuery)
    {
        if (std::isspace(static_cast<unsigned char>(ch)))
        {
            if (!cur.empty())
            {
                tokens.push_back(ToLowerAscii(cur));
                cur.clear();
            }
        }
        else
        {
            cur.push_back(ch);
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(ToLowerAscii(cur));
    }
    return tokens;
}

bool MatchesAllTokens(std::string_view aHaystackLower, const std::vector<std::string>& aTokens)
{
    for (const auto& tok : aTokens)
    {
        if (!tok.empty() && aHaystackLower.find(tok) == std::string_view::npos)
        {
            return false;
        }
    }
    return true;
}

std::string NormalizeThemeKey(std::string_view aTheme)
{
    const std::string low = ToLowerAscii(TrimAscii(aTheme));
    if (low == "dark") return "dark";
    if (low == "eyecare" || low == "eye_care" || low == "eye") return "eyecare";
    return "light";
}

}  // namespace

const std::vector<HelpCenterModuleSummary>& BuiltinHelpCenterModules()
{
    static const std::vector<HelpCenterModuleSummary> kModules = {
        {
            "quickstart",
            "快速入门",
            "3 分钟快速上手",
            "新建或导入工程、认识界面与鼠标操作、走完从原理图到出制板文件的 5 个步骤",
            "按实际画板顺序介绍 Lixteen EDA 的基本操作：滚轮平移缩放、欢迎页拖拽导入、F8 同步原理图到 PCB、F7 跑检查与 Ctrl+Alt+M 导制板包。",
            {
                "欢迎页支持直接拖入 Altium / 嘉立创 / OrCAD+Allegro / PADS / Eagle 工程，只读不改源文件",
                "全编辑器统一鼠标习惯：滚轮上下移、Ctrl+滚轮缩放、Shift+滚轮左右移、右键拖拽平移",
                "按 F1 随时呼出帮助中心，Ctrl+K 打开全局查找与命令面板，Ctrl+\\ 开启原理图与 PCB 左右分屏",
            },
            "5 步画板闭环与鼠标操作演练",
            "quickstart 新手 上手 教程 流程 鼠标 滚轮 欢迎页 导航",
        },
        {
            "workspace",
            "多工程与协作",
            "多工程管理、分屏与云同步",
            "同窗打开多个工程、双击直达目标子页、外部格式无损导入、Git 仓库与账号同步",
            "讲解多工程并行切换、零弹窗会话暂存、退出统一分组保存、本地/企业 Git 工程与库挂载，以及 Lixteen 账号设置同步。",
            {
                "多页原理图双击目录里的任意子页直达打开，不会多余打开首页",
                "支持把 OrCAD (.dsn) 原理图与 Allegro (.brd) 板图合并为同一个工程导入",
                "顶部圆形头像登录 Lixteen 账号，可跨电脑同步外观、快捷键、工艺默认参数与提示词",
            },
            "多格式无损导入对照表",
            "workspace 工作台 项目 工程 分屏 切换 导入 云同步 账号 设置 自动保存 git",
        },
        {
            "crossprobe",
            "特色联动",
            "联动查找、全局网络追踪与尺寸标注",
            "原理图 ⇄ PCB ⇄ 3D 三端双向高亮自动切层、全局跨页网络查找与 PCB 尺寸标注参数详解",
            "详细介绍如何用 F4 / Alt+X 与分屏快速核对位号和走线、如何用全局网络面板跨页追踪整网引脚，以及如何在 PCB 放置和定制尺寸标注。",
            {
                "点选原理图器件或网络按 F4 自动跳到 PCB 并切换活动铜层（背面切 B.Cu、内层走线置顶），同步高亮 3D 模型",
                "全局网络查找 (Ctrl+Alt+N) 按网络去重列出全工程所在子页、焊盘与过孔，双击直达并用 F3 / Shift+F3 顺序遍历",
                "PCB 尺寸标注支持对齐、线性、半径与引导线标注，选中后可在右侧属性栏直接改单位、精度、箭头、引线延伸与前后缀",
            },
            "三端联动自动切层 + 尺寸标注参数预览",
            "crossprobe 联动 交叉 定位 查找 网络 搜索 跳转 自动切层 高亮 尺寸 标注 dimension measure f4",
        },
        {
            "modular",
            "特色复用",
            "模块化设计与多通道复用",
            "原理图多通道一键复制、PCB 同板自动对齐复用、跨工程 .lxmod.json 模板库与按功能自动聚类",
            "针对多路电源、多通道采样或重复接口电路，演示如何在原理图快速生成多通道电路，以及如何在 PCB 把单通道布局布线一键套用到其余通道或新工程。",
            {
                "原理图框选子电路即可按网格阵列复制多通道，支持 +100 / 顺序位号递增与总线网络命名，并自动校验连接零遗漏",
                "PCB 模块复用支持层次子图与扁平拓扑双引擎匹配，自动映射相对坐标、旋转角度与扇出走线，支持 Ctrl+Z 单步撤回",
                "支持将成熟电路保存为 .lxmod.json 模板跨工程复用，以及新导入 PCB 一键按原理图功能块自动聚拢分区",
            },
            "多通道相对坐标映射与一键对齐复用演示",
            "modular 模块化 多通道 复用 模板 聚类 分块 电源 通道 复制 对齐 lxmod",
        },
        {
            "viewer3d",
            "3D 与软硬板",
            "3D 模型、软硬结合板 (FPC) 与弯折设计",
            "3D 模型绑定校准、9 种油墨与框选截图、软硬结合板分区/弯折线/补强片放置方法与全参数详解",
            "分步说明如何给封装绑定和对齐 3D 模型，以及如何划定柔性区、设置弯折角/半径、放置 6 种补强材料并在 3D 中做 0°–180° 曲面弯折检查与视频导出。",
            {
                "软硬结合板 4 步设计：画外框 → 框选柔性区 → 放弯折线与补强片 → 3D 实时弯折检查并导出 MP4/STEP",
                "详述弯折角、最小弯折半径 R（静态 ≥10t / 动态 ≥20t）、曲率细分度及 PI / FR4 / SUS304 / 铝片 / PSA 背胶 / EMI 屏蔽膜 6 种补强用途",
                "3D 视图左键直接 360° 旋转、Shift+左键平移、轻点器件反向定位原理图与 PCB，支持 9 种阻焊油墨与微信式框选截图",
            },
            "FPC 0°–180° 弯折、半径校验与 6 种补强模拟器",
            "3d 模型 step wrl 渲染 阻焊 油墨 截图 软板 fpc 软硬结合 弯折 补强 半径 动画 视频 mp4",
        },
        {
            "schematic",
            "原理图实战",
            "原理图：放件、连线、标签、差分对与标号",
            "从放置器件、画线与切线、放置网络标号与差分对到自动编号整理的完整操作指南",
            "逐项讲解原理图日常绘图的全部核心操作：快捷键放件、二端自动切入导线、全局标号 90° 正交跟随、差分对命名与指令放置、静默编号与避让整理。",
            {
                "放件与连线：快捷条/A 键放件，Space 旋转、Tab 选常用值；阻容感拖近导线 ≤75 mil 自动吸附切入，Shift+Del 删件愈合导线",
                "标签与差分对：N 放全局标号默认跨页直连，Ctrl+Shift+V 展开 DATA[0..7] 阵列；按 _P/_N 或 DP/DN 命名并可放差分对指令同步阻抗",
                "标号与整理：Alt+A 静默补全 ?（支持按页码×100），Alt+T 自动避让整理位号数值，Alt+D 标记不贴装（Shift+D 带线拖动），内置 3 种标题栏风格",
            },
            "二端磁吸切入导线 + 90° 标号正交跟随演练",
            "schematic 原理图 放置 器件 连线 导线 切入 标签 标号 网络 差分对 编号 位号 标题栏 dnp",
        },
        {
            "pcb",
            "PCB 实战",
            "PCB：层叠、布线、过孔、铺铜与等长",
            "2–32 层叠构与阻抗参数、高速推挤布线、过孔与缝合孔、动态/静态铺铜参数及蛇形等长调谐详解",
            "系统讲解 PCB 从定叠构到布线等长的全流程操作与关键参数含义，涵盖铜厚/Dk/Df、孔径孔环、热风焊盘/死铜孤岛、Tab 逐级选网与蛇形波型调谐。",
            {
                "层叠与布线：内置 2–32 层板厂叠构与阻抗反算；X 推挤布线、Shift+Space 切 5 态拐角、Shift+W 切线宽、1~9 / Num* 打孔换层",
                "过孔与铺铜：V 键免弹窗放独立过孔；右侧抽屉直画动态/静态铜皮，支持修边、一刀切分、冻结、B 全铺、Alt+B 局部重铺、Shift+B 切换填充显示及缝合屏蔽孔",
                "等长与选网：空闲按 Tab 逐级选网连同网覆铜；蛇形调谐按 R 拾参考长、Space 切圆弧/45° 锯齿波、S 切单双侧，自动计入片内线长",
            },
            "Tab 逐级选网 + 蛇形等长波型与参数实时调谐",
            "pcb 层叠 阻抗 布线 走线 差分 等长 蛇形 xsignals 过孔 孔径 孔环 铺铜 铜皮 热风焊盘 孤岛 缝合 屏蔽 拼板 tab",
        },
        {
            "library",
            "封装与库",
            "封装工作室、符号工作室与器件库",
            "单焊盘生成 SOP/QFN/BGA、焊盘栈与阻焊桥参数、Excel 差量改引脚、芯片片内线长与立创入库",
            "讲清如何用最少步骤做出符合板厂工艺的标准封装与符号，详细解释 Pitch、阻焊开窗、阻焊桥、钢网开口率、Courtyard 与 Pin-to-Die 线长同步。",
            {
                "封装工作室选中 1 颗母焊盘按 A 一步生成 SOP / QFN (+EP 62% 钢网分窗) / JEDEC BGA，自动执行丝印避让裁切与 LRC 检查",
                "符号工作室支持原生 .xlsx / CSV 三色差量更新引脚，按 Alt+D 导入原厂片内打线线长，F8 同步 PCB 自动写入等长引擎",
                "自带 LX_SYM_* / LX_FP_* / LX_3D_* 标准化常用库，内嵌立创商城浏览器支持跨页勾选批量一键入库",
            },
            "一焊盘多边阵列 + 阻焊桥净宽公式验算器",
            "library 封装 符号 工作室 焊盘 阵列 bga qfn sop 阻焊桥 钢网 courtyard excel xlsx pin-to-die pad-to-die 立创 器件库 建库",
        },
        {
            "rules",
            "规则与检查",
            "DRC / ERC 规则中心与检查体检",
            "板级规则树、12 类无代码条件、优先级冲突试算、类间爬电矩阵与 2×3 芯片卡检查中心",
            "说明如何配置最小线宽/间距、高压 IEC 62368 爬电距离、BGA 局部缩紧规则以及如何用 F7 芯片卡跑查并双击定位修复违规。",
            {
                "同一窗口管理规则树与优先级冲突试算器，任选两条网络即可核查最终生效间距与命中原因",
                "支持网络类×网络类间隙/爬电热力矩阵、差分 ≥3W 串扰检查与包含过孔 Z 轴的 xSignals 时序签核",
                "原理图智能 ERC 自动穿透磁珠/保险丝/电感/0Ω 电源路径，减少手插 PWR_FLAG，并只校验 IC 间串口 TX↔TX 反接",
            },
            "DRC 规则优先级冲突实时试算器",
            "drc erc 规则 间距 爬电 安规 阻抗 冲突 检查 体检 电源 串口 矩阵 芯片卡 bga room",
        },
        {
            "export",
            "制板与 PDF",
            "PDF 导出中心与制板交付包",
            "原理图逐页勾选、PCB 自由组合图层 PDF、圆润中文字体轮廓防乱码与一键制板文件包",
            "介绍如何导出给板厂打样和给团队审阅的全套标准文件，说明 BOM 自动过滤 DNP/NC 与 PDF 跨机器不乱码原理。",
            {
                "双页签工程 PDF 导出中心：原理图 Shift/Ctrl 逐页勾选，PCB 自由组合丝印/焊盘/边框/阻焊层并实时预览颜色",
                "导出 PDF 自动嵌入圆润中文字体轮廓回退，客户电脑或手机打开均不会出现中文方框",
                "Ctrl+Alt+M 打包输出 Gerber、Excellon 钻孔、过滤不贴装器件的 BOM、贴片坐标 CPL、STEP、DXF 与 Altium 格式",
            },
            "制板交付物与 PDF 图层组合清单",
            "export 导出 pdf gerber bom cpl 坐标 制板 生产 打样 step dxf 乱码",
        },
        {
            "ai",
            "可选模型辅助",
            "可选模型辅助与自定义审查清单",
            "离线可用的前提下按需配置外部模型 API 或本地客户端、读档审批控制与 Markdown 审查清单",
            "说明如何安全接入外部模型做规则复核与规格书建库，API 密钥加密存储机制、外部目录读取审批以及本地提示词三方合并。",
            {
                "核心画板与导出完全离线；接入外部模型时所有画布变更打成单个事务，按 Ctrl+Z 一步撤回",
                "API 密钥加密存在 Windows 凭据管理器，绝不写进工程文件；读取工程外目录默认弹窗确认",
                "内置 Markdown 审查清单工作台，软件升级通过 .base/ 三方合并保留个人自定义规范，支持 MCP 联动",
            },
            "安全权限边界与常用辅助方式对照",
            "ai 助手 模型 codex gemini deepseek claude mcp 提示词 审图 凭据 审批",
        },
        {
            "hotkeys",
            "快捷键速查",
            "全模块实时快捷键速查中心",
            "实时同步本机生效按键与自定义改键标记，支持按 6 大编辑域筛选与中英文模糊搜索",
            "集中检索全局、原理图、PCB、3D 视图、封装工作室与符号工作室全部快捷键，并可一键跳转自定义改键。",
            {
                "自动读取当前软件内实际生效的键位表，用户自定义过的按键标出「已自定义」徽标及原默认键",
                "按编辑域筛选，输入 PCB 过孔、bx 或完整键位 Shift+B。F6 打开当前文档规则，F11 打开工程计算器",
                "点击「打开自定义快捷键中心」可直接拉起原生快捷键设置窗口录制修改或恢复默认",
            },
            "本机实时快捷键交互检索表",
            "hotkeys shortcuts 快捷键 键位 搜索 速查 自定义 全局 原理图 pcb 3d 封装 符号",
        },
    };
    return kModules;
}

std::vector<HelpCenterShortcutEntry> CollectLiveHelpShortcuts(std::string_view          aProfile,
                                                              const HotkeyCustomConfig& aCustomHotkeys)
{
    std::vector<HelpCenterShortcutEntry> out;
    std::set<std::string>                seenIds;
    const std::string                    prof = NormalizeHotkeyProfileName(aProfile);

    // 1. All builtin workbench hotkeys (with live custom override resolution)
    for (const auto& def : BuiltinWorkbenchHotkeys())
    {
        const std::string defaultKey = GetDefaultWorkbenchHotkey(def.id, prof);
        const std::string activeKey  = ResolveWorkbenchHotkey(def.id, prof, aCustomHotkeys);
        if (activeKey.empty() && defaultKey.empty())
        {
            continue;
        }
        const std::string scopeKey = ScopeToKey(def.scope);
        HelpCenterShortcutEntry entry;
        entry.id               = def.id;
        entry.scope            = scopeKey;
        entry.scope_label      = ScopeKeyToLabel(scopeKey);
        entry.category         = def.category_label;
        entry.title            = def.title;
        entry.description      = def.description;
        entry.shortcut         = activeKey.empty() ? defaultKey : activeKey;
        entry.default_shortcut = defaultKey;
        entry.customized       = (!defaultKey.empty() && entry.shortcut != defaultKey);
        entry.keywords         = def.keywords;
        seenIds.insert(entry.id);
        out.push_back(std::move(entry));
    }

    // 2. Curated core KiCad editor actions (resolved through profile factory baseline + custom overrides)
    for (const auto& meta : CuratedCoreKicadActions())
    {
        if (seenIds.count(meta.action_name) > 0)
        {
            continue;
        }
        bool alreadyMirroredByWorkbench = false;
        for (const auto& wb : BuiltinWorkbenchHotkeys())
        {
            if (wb.scope == meta.scope &&
                IsMirroredWorkbenchKicadActionPair(wb.id, meta.action_name) &&
                !aCustomHotkeys.kicad_action_overrides.count(meta.action_name))
            {
                const std::string wbKey  = ResolveWorkbenchHotkey(wb.id, prof, aCustomHotkeys);
                const std::string actKey = ResolveProfileDefaultKicadActionHotkey(meta.action_name, prof);
                if (!wbKey.empty() && wbKey == actKey)
                {
                    alreadyMirroredByWorkbench = true;
                    break;
                }
            }
        }
        if (alreadyMirroredByWorkbench)
        {
            continue;
        }
        const std::string defaultKey =
            ResolveProfileDefaultKicadActionHotkey(meta.action_name, prof);
        const std::string activeKey =
            ResolveEffectiveKicadActionHotkey(meta.action_name, prof, aCustomHotkeys);
        const bool customized = (activeKey != defaultKey);
        if (activeKey.empty() && defaultKey.empty())
        {
            continue;
        }

        const std::string scopeKey = ScopeToKey(meta.scope);
        HelpCenterShortcutEntry entry;
        entry.id               = meta.action_name;
        entry.scope            = scopeKey;
        entry.scope_label      = ScopeKeyToLabel(scopeKey);
        entry.category         = ScopeKeyToLabel(scopeKey) + " · 核心编辑";
        entry.title            = meta.title;
        entry.description      = meta.description;
        entry.shortcut         = activeKey;
        entry.default_shortcut = defaultKey;
        entry.customized       = customized;
        entry.keywords         = meta.keywords;
        seenIds.insert(entry.id);
        out.push_back(std::move(entry));
    }

    // 3. Verified interactive canvas, mouse ergonomics, Schematic Pro, PCB Router, and 3D Viewer bindings
    struct SupplementalBinding
    {
        const char* id;
        const char* scope;
        const char* category;
        const char* title;
        const char* description;
        const char* shortcut;
        const char* keywords;
    };

    static const SupplementalBinding kSupplemental[] = {
        {"help.mouse.scroll_v", "global", "鼠标与视口导航", "上下平移画布", "在原理图、PCB 与 3D 视图中上下滚动视口", "鼠标滚轮", "scroll pan mouse 滚轮 平移 上下"},
        {"help.mouse.zoom", "global", "鼠标与视口导航", "以光标为中心缩放画布", "按住 Ctrl 滚动滚轮实现无级精细缩放", "Ctrl+滚轮", "zoom ctrl scroll 缩放 放大 缩小"},
        {"help.mouse.scroll_h", "global", "鼠标与视口导航", "左右横向平移画布", "按住 Shift 滚动滚轮实现左右平滑移动", "Shift+滚轮", "scroll horizontal shift 左右 平移"},
        {"help.mouse.rmb_pan", "global", "鼠标与视口导航", "右键按住自由拖拽平移", "在画布空白处按住鼠标右键即可自由拖动画布（可在设置中关闭）", "右键拖拽", "right drag pan 右键 拖拽 平移"},
        {"help.global.close_tab", "global", "全局与工作台", "关闭当前原理图页 / PCB 视图", "仅关闭当前活动文档页签，不影响同工程其他已开图纸", "Ctrl+F4", "close tab sheet 关闭 页签 图纸"},
        {"help.global.settings", "global", "全局与工作台", "打开统一设置中心", "打开通用 / 原理图 / PCB 三域设置与账号云同步面板", "Ctrl+,", "settings preferences 设置 偏好"},

        {"help.sch.shift_drag_clone", "schematic", "原理图 · 专业效率", "瞬时克隆选中器件或电路", "按住 Shift 并左键拖拽选中内容即可原地复制并移动", "Shift+拖拽", "clone duplicate copy 克隆 复制 拖拽"},
        {"help.sch.smart_paste", "schematic", "原理图 · 专业效率", "智能粘贴网络标号阵列 (Smart Paste)", "将多行信号表或 DATA[0..7] 范围语法一键展开为等距标号或引线阵列", "Ctrl+Shift+V", "smart paste array bus 智能 粘贴 阵列 总线"},
        {"help.sch.auto_connect", "schematic", "原理图 · 专业效率", "多引脚零交叉自动连线", "框选相对器件后自动生成零交叉正交阶梯导线", "Ctrl+Alt+W", "auto connect wire multi pin 自动 连线 多引脚"},
        {"help.sch.delete_heal", "schematic", "原理图 · 专业效率", "删除串联器件并愈合导线", "删除串联二端器件的同时自动桥接愈合两侧共线导线", "Shift+Del", "delete heal wire 删除 愈合 导线 串联"},
        {"help.sch.quiet_annotate", "schematic", "原理图 · 专业效率", "静默补全未编号器件 (?)", "无弹窗直接为未编号器件补全位号（下拉支持按页码×100）", "Alt+A", "annotate quiet 静默 编号 位号"},
        {"help.sch.auto_tidy", "schematic", "原理图 · 专业效率", "一键智能避让整理位号与数值", "自动评估 8 候选位避开符号、引脚与导线，统一水平排布", "Alt+T", "tidy reference field 整理 避让 位号 数值"},
        {"help.sch.global_rename", "schematic", "原理图 · 专业效率", "跨页同步重命名网络标号", "单步可撤销地重命名当前页或全工程同名网络标号", "Alt+N", "rename net global 改名 网络 跨页"},
        {"help.sch.flip_polarity", "schematic", "原理图 · 专业效率", "180° 快速翻转方向 / 极性", "原地翻转二极管、电容、电阻等二端器件极性方向", "Shift+F", "flip polarity 180 翻转 极性"},
        {"help.sch.step_e24", "schematic", "原理图 · 专业效率", "E24 标准阻容感值快速步进", "选中阻容感按标准 E24 序列上下步进并保留精度与封装后缀", "Ctrl+Up / Down", "e24 value step resistor capacitor 阻值 步进"},
        {"help.sch.format_brush", "schematic", "原理图 · 专业效率", "器件属性格式刷 (数值/封装/DNP)", "将源器件的数值、封装与贴装属性快速刷写到目标器件", "Shift+C", "format brush copy 属性 格式刷"},
        {"help.sch.ctrl_drag_detach", "schematic", "原理图 · 专业效率", "分离拖拽网络标号（不带导线）", "默认左键拖标号 90° 带线跟随；按住 Ctrl 拖拽则仅移动标号本身", "Ctrl+拖拽", "detach label drag 分离 标号 拖拽"},

        {"help.pcb.tab_net_select", "pcb", "PCB · 智能选择与布线", "智能 Tab 逐级选网（含同网覆铜）", "单击走线按 1 次选同层至过孔，按 2 次跨层连覆铜全选；过孔按 1 次全网选中", "Tab", "tab select net copper 选网 逐级 覆铜"},
        {"help.pcb.corner_cycle", "pcb", "PCB · 智能选择与布线", "布线中切换 5 态拐角样式", "在 45° / 圆弧 45° / 90° / 圆弧 90° / 任意角之间循环切换", "Shift+Space", "corner posture arc 45 90 拐角 圆弧 布线"},
        {"help.pcb.width_popup", "pcb", "PCB · 智能选择与布线", "布线中光标处线宽 / 差分预设浮单", "走线期间在光标旁即时切换线宽或差分阻抗规格", "Shift+W", "track width diff pair preset 线宽 预设"},
        {"help.pcb.via_next_layer", "pcb", "PCB · 智能选择与布线", "布线中自动打孔切换下一铜层", "交互布线时按小键盘 * 自动插入过孔并切换下一可用信号层", "Num Pad *", "via layer switch 打孔 换层 布线"},
        {"help.pcb.layer_direct", "pcb", "PCB · 智能选择与布线", "布线中数字键直切指定铜层并打孔", "按 1~9 直接切换至第 N 层铜皮并自动放置换层过孔", "1 ~ 9", "layer direct switch copper 数字键 换层"},
        {"help.pcb.meander_pick_ref", "pcb", "PCB · 高速等长调谐", "蛇形调谐中拾取悬停网络长度作目标", "等长调谐期间将光标移至参考走线按 R 立即锁定目标线长", "R", "meander length reference target 蛇形 等长 参考"},
        {"help.pcb.meander_wave", "pcb", "PCB · 高速等长调谐", "蛇形调谐中切换波型与单/双侧", "Space 切换圆弧 / 45° 锯齿波型，S 切换单侧/双侧，1~4 调幅距", "Space / S / 1~4", "meander sawtooth amplitude 蛇形 波型 锯齿"},

        {"help.3d.orbit", "viewer3d", "3D 视图 · 交互与弯折", "左键 360° 自由旋转轨道视角", "在 3D 视口直接按住鼠标左键自由旋转观察板卡（轻点触发联动定位）", "左键拖拽", "3d orbit rotate 旋转 自由视角 轨道"},
        {"help.3d.pan", "viewer3d", "3D 视图 · 交互与弯折", "3D 视口平移视角", "按住 Shift + 左键拖拽或中键拖拽平移 3D 视图", "Shift+左键拖拽", "3d pan shift 平移 视图"},
        {"help.3d.zoom", "viewer3d", "3D 视图 · 交互与弯折", "3D 视口缩放与复位", "滚轮缩放板卡，快捷键复位顶视/底视/等轴测视角", "滚轮 / Home", "3d zoom home reset 缩放 复位"},
        {"help.3d.screenshot", "viewer3d", "3D 视图 · 交互与弯折", "微信式交互框选截图 / 多视角导出", "在 3D 顶部工具栏一键框选复制、保存高清 PNG 或导出多视角组图与 MP4 弯折视频", "顶部工具栏", "3d screenshot capture video mp4 截图 导出 视频"},
    };

    for (const auto& sup : kSupplemental)
    {
        if (seenIds.count(sup.id) > 0)
        {
            continue;
        }
        HelpCenterShortcutEntry entry;
        entry.id               = sup.id;
        entry.scope            = sup.scope;
        entry.scope_label      = ScopeKeyToLabel(sup.scope);
        entry.category         = sup.category;
        entry.title            = sup.title;
        entry.description      = sup.description;
        entry.shortcut         = sup.shortcut;
        entry.default_shortcut = sup.shortcut;
        entry.customized       = false;
        entry.keywords         = sup.keywords;
        seenIds.insert(entry.id);
        out.push_back(std::move(entry));
    }

    return out;
}

std::vector<HelpCenterShortcutEntry> FilterHelpShortcuts(const std::vector<HelpCenterShortcutEntry>& aEntries,
                                                         std::string_view                            aScope,
                                                         std::string_view                            aQuery)
{
    const std::string scopeLow = ToLowerAscii(TrimAscii(aScope));
    const auto        tokens   = SplitWhitespaceTokens(TrimAscii(aQuery));

    std::vector<HelpCenterShortcutEntry> out;
    out.reserve(aEntries.size());
    for (const auto& e : aEntries)
    {
        if (!scopeLow.empty() && scopeLow != "all" && ToLowerAscii(e.scope) != scopeLow)
        {
            continue;
        }
        if (!tokens.empty())
        {
            std::string hay;
            hay.reserve(e.title.size() + e.description.size() + e.shortcut.size() +
                        e.category.size() + e.keywords.size() + e.scope_label.size() + 16);
            hay += ToLowerAscii(e.title);
            hay.push_back(' ');
            hay += ToLowerAscii(e.description);
            hay.push_back(' ');
            hay += ToLowerAscii(e.shortcut);
            hay.push_back(' ');
            hay += ToLowerAscii(e.category);
            hay.push_back(' ');
            hay += ToLowerAscii(e.scope_label);
            hay.push_back(' ');
            hay += ToLowerAscii(e.keywords);
            if (!MatchesAllTokens(hay, tokens))
            {
                continue;
            }
        }
        out.push_back(e);
    }
    return out;
}

std::vector<HelpCenterModuleSummary> SearchHelpCenterModules(std::string_view aQuery)
{
    const auto& all    = BuiltinHelpCenterModules();
    const auto  tokens = SplitWhitespaceTokens(TrimAscii(aQuery));
    if (tokens.empty())
    {
        return all;
    }

    std::vector<HelpCenterModuleSummary> out;
    for (const auto& m : all)
    {
        std::string hay = ToLowerAscii(m.title) + " " + ToLowerAscii(m.subtitle) + " " +
                          ToLowerAscii(m.summary) + " " + ToLowerAscii(m.demo_name) + " " +
                          ToLowerAscii(m.keywords);
        for (const auto& h : m.highlights)
        {
            hay.push_back(' ');
            hay += ToLowerAscii(h);
        }
        if (MatchesAllTokens(hay, tokens))
        {
            out.push_back(m);
        }
    }
    return out;
}

std::string BuildHelpCenterRuntimePayloadJson(const HelpCenterRuntimeContext& aCtx)
{
    nlohmann::json root;
    root["version"]            = aCtx.version.empty() ? std::string(lixteen::kVersion) : aCtx.version;
    root["theme"]              = NormalizeThemeKey(aCtx.theme_mode);
    root["font_size_pt"]       = aCtx.font_size_pt;
    root["has_active_project"] = aCtx.has_active_project;
    root["active_editor"]      = aCtx.active_editor.empty() ? "welcome" : aCtx.active_editor;
    root["initial_section"]    = aCtx.initial_section.empty() ? "quickstart" : aCtx.initial_section;

    nlohmann::json mods = nlohmann::json::array();
    for (const auto& m : BuiltinHelpCenterModules())
    {
        mods.push_back({
            {"id", m.id},
            {"badge", m.badge},
            {"title", m.title},
            {"subtitle", m.subtitle},
            {"summary", m.summary},
            {"highlights", m.highlights},
            {"demo_name", m.demo_name},
            {"keywords", m.keywords},
        });
    }
    root["modules"] = std::move(mods);

    const auto shortcuts = CollectLiveHelpShortcuts(aCtx.hotkey_profile, aCtx.custom_hotkeys);
    nlohmann::json scArr = nlohmann::json::array();
    for (const auto& s : shortcuts)
    {
        scArr.push_back({
            {"id", s.id},
            {"scope", s.scope},
            {"scope_label", s.scope_label},
            {"category", s.category},
            {"title", s.title},
            {"description", s.description},
            {"shortcut", s.shortcut},
            {"default_shortcut", s.default_shortcut},
            {"customized", s.customized},
            {"keywords", s.keywords},
        });
    }
    root["shortcuts"] = std::move(scArr);
    return root.dump();
}

std::filesystem::path ResolveHelpCenterHtmlPath(const std::filesystem::path& aExeOrAppDir)
{
    std::error_code ec;
    const std::filesystem::path base = aExeOrAppDir.empty()
                                           ? std::filesystem::current_path(ec)
                                           : aExeOrAppDir;
    const std::vector<std::filesystem::path> candidates = {
        base / "share" / "kicad" / "help" / "index.html",
        base.parent_path() / "share" / "kicad" / "help" / "index.html",
        base.parent_path() / "SharedSupport" / "help" / "index.html",
        base.parent_path() / "Resources" / "help" / "index.html",
        base.parent_path() / "Resources" / "assets" / "help" / "index.html",
        base / "assets" / "help" / "index.html",
        base.parent_path() / "assets" / "help" / "index.html",
        base.parent_path().parent_path() / "assets" / "help" / "index.html",
        base.parent_path().parent_path().parent_path() / "assets" / "help" / "index.html",
        base.parent_path().parent_path().parent_path().parent_path() / "assets" / "help" / "index.html",
    };
    for (const auto& p : candidates)
    {
        if (!p.empty() && std::filesystem::is_regular_file(p, ec))
        {
            return std::filesystem::weakly_canonical(p, ec);
        }
    }
    return {};
}

}  // namespace lixteen::workbench
