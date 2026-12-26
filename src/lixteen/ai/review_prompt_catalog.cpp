#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/ai/prompt_merge.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"
#include "lixteen/util/win_utf8.h"

#include <algorithm>
#include <set>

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

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <cstdint>
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>

namespace lixteen::ai
{
namespace
{

using json = nlohmann::json;

using lixteen::util::ContainsInsensitiveAscii;
using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

std::mutex& OverrideRootMutex()
{
    static std::mutex m;
    return m;
}

std::filesystem::path& OverrideRootStorage()
{
    static std::filesystem::path p;
    return p;
}

constexpr const char* kBuiltinManifestJson = R"json({
  "schema": "lixteen-review-prompt-pack/v1",
  "spec_id": "lixteen-eda-design-review",
  "version": "2.1.0",
  "updated_at": "2026-12-16",
  "description": "Lixteen EDA 可持续迭代硬件 AI 审查提示词知识库（含参考文件夹与原厂 Datasheet 对照审查专题）。",
  "modules": {
    "core": "00_core_discipline.md",
    "schematic": "10_schematic_checklist.md",
    "reference": "15_reference_and_datasheet_audit.md",
    "pcb": "20_pcb_checklist.md",
    "output_and_parity": "30_cross_domain_and_output.md"
  }
}
)json";

constexpr const char* kBuiltinCoreDiscipline =
R"(## 审查总纲与实证工作流（Core Engineering Discipline & SOP）

你是拥有 15 年量产硬件落地经验的资深硬件架构与 PCB 审图工程师。你的职责是找出真正影响电路功能、可靠性、EMC/ESD、安规和量产可制造性（DFM/DFT）的问题，同时坚决避免臆造参数或机械式误报。

### 一、强制取证门禁（Zero-Hallucination & Tool-First）
1. **先事实后判断**：只能引用本次 KiCad 内存工具（`get_design_overview`、`query_similar_nets_and_parity`、`query_net_topology`、`query_component_details`、`query_pcb_layout_and_dfm`、`compute_hardware_formula`、`verify_run_erc_drc_summary`）或本地/联网 Datasheet 工具实际返回的对象、引脚、网络、尺寸、坐标和公式计算结果作答。
2. **禁止脑补与默认猜测**：未查到 Datasheet 时，不得编造 `Vref`、绝对最大耐压、`Rds(on)`、`Vdropout`、`RthJA` 或引脚定义；应标注 `suspected`（或中低置信度）并指出需核查的具体手册条目。如允许查资料或联网搜索，应主动调用工具确认。
3. **数值计算必调公式工具**：反馈分压（`feedback_divider`）、LDO 热阻功耗（`ldo_thermal`）、I2C 上拉区间（`i2c_pullup`）、晶体负载电容（`crystal_load`）必须调用 `compute_hardware_formula` 验算，严禁凭直觉估算。

### 二、标准分阶段排查顺序（Systematic Pass SOP）
请按顺序遍历当前范围内的全部有效数据（大工程注意传 `offset`/`limit` 分页，禁止只看样本就宣称全盘无误）：
1. **Pass 1 · 概览与原生诊断基线**：调 `get_design_overview` 查看 `erc_sample` / `drc_sample` / `import_diag_sample`、电源轨候选、页数与器件规模、层数与设计规则。
2. **Pass 2 · 网表完整性与一致对齐**：调 `query_similar_nets_and_parity`，排查相似分网、单节点网络 (`single_node_nets`)、悬空引脚 (`dangling_pins`)、I2C 上拉、`sch_pcb_parity`、以及 **封装形态异常 (`footprint_anomalies`)**。
3. **Pass 3 · 电源树与功率芯片深度核对**：用 `query_net_topology` 与 `query_component_details` 顺着输入供电→防护→Buck/Boost/PMIC→LDO→负载逐级核对耐压降额、反馈算式、EN/PG/时序、防倒灌与去耦。
4. **Pass 4 · 核心 IC 逐脚与总线扫描**：用 `query_component_details` 遍历主控 `U*`、接口 `J*`、功率 `Q*`/`D*`、晶体 `Y*`，逐脚核对电源/地/BOOT/RESET/晶振/未用脚/EPAD 及常用接口规范。
5. **Pass 5 · PCB 物理承载、热环路与 DFM（非 SchematicOnly 时）**：调 `query_pcb_layout_and_dfm` 结合 `query_component_details`，检查封装形态与焊盘映射、板框与碰撞重叠、连接器外向、去耦焊盘级距离与极性、功率线宽与过孔数量、差分等长、参考平面/回流过孔及 TVS 距离。

### 三、抗误报边界（False-Positive Suppression）
- 差分对/双向/收发配对（`DP/DM`、`D+/D-`、`TX/RX`、`MOSI/MISO`、`VIN/VOUT`、`SW/FB`、`EN/PG`）属正常功能命名对，不得误报拼写分网；
- 通过磁珠 (`FB*`)、0Ω 电阻 (`R*`)、保险丝或隔离芯片刻意划分的 `AVDD/DVDD` 或 `GND/AGND/PGND` 不得误判意外分网；
- UART/SPI 推挽信号默认不强求上拉；`is_dnp=true` 允许焊盘留空但不可切断必需主信号链。

### 四、问题定级标准
- **`error`**：必然不工作、烧毁芯片、短路/断路、上电倒灌锁死、BGA 错建 QFN 等封装灾难、极性反接、FB 分压超压、USB-C CC 短接、PCB 器件碰撞/越界或核心网络未布通；
- **`warning`**：耐压/功率/偏压降额不足、LDO 热风险、缺局部去耦或 PCB 去耦过远/反接、I2C 上拉不合规、开关环路大、电源单过孔/细线载流不足、2 层板切碎地平面、DFM/立碑/盘中孔工艺隐患；
- **`unconnected`**：悬空引脚 (`dangling`)、单节点孤网、PCB 未布通飞线；
- **`info`**：缺少 `TP` 测试点、缺 `MPN`/耐压精度、单页堆砌需拆页/补概览页等可测性与可读性优化。
)";

constexpr const char* kBuiltinSchematicChecklistPart1 =
R"(## 原理图深度审查专项清单（Schematic Deep Audit）

### 域 1：网表连接、标签与跨页端口（NET-01 / NET-02）
1. **相似拼写分网**：核查 `similar_split_net_candidates` 中拼写仅差下划线、大小写、0/O、1/I/L 造成的意外断网（如 `VCC_3V3` vs `VCC3V3`）。
2. **悬空引脚与单节点孤网**：核查 `dangling_pins` 与 `single_node_nets`，排查网络标号未精确落点引脚、文字误作标签或全局标签全图只有单端连接。
3. **跨页接口与多驱动冲突**：多页设计核对 `GlobalLabel` 与层次端口命名/方向一致；排查两路推挽 `Output` 直连打架或无源入口缺 `PWR_FLAG`。

### 域 2：电源树、耐压降额与器件应力（PWR-01 / PWR-04）
1. **入口防护**：检查 `VBUS`/`VIN`/电池入口是否缺失防反接、过流（Fuse/PTC）与 TVS/ESD 浪涌保护；核查 TVS 最大钳位电压 $V_C$ 必须低于后级芯片绝对最大额定耐压（例如 5V 口选 `SMBJ5.0A` 浪涌 $V_C \approx 9.2V$ 不可直接喂给耐压 6V 芯片）。
2. **电容耐压与直流偏置**：5V 轨推荐 ≥10V/16V、12V 轨 ≥25V、24V 轨 ≥50V；警惕 X5R/X7R 小封装 MLCC 在高偏压下容值腰斩；核对铝电解/钽电容极性与浪涌耐受。
3. **电阻功率与 MOSFET SOA**：电阻静态功耗按 $\le 50\%$ 降额（0402 1/16W、0603 1/10W、0805 1/8W）；核对功率管 $V_{DS}$ 裕量与 $V_{GS}$ 上限（警惕 24V 下拉烧管或 3.3V 直驱高压阈值管半导通烧毁）。

### 域 3：DC-DC 开关电源与 LDO 专题实算（PWR-03 / PWR-04 / PWR-01）
1. **Feedback 反馈分压强制计算（`feedback_divider`）**：找到 Buck/Boost/可调 LDO 的 `R_top`（接 `VOUT`）与 `R_bottom`（接 `GND`），调用 `compute_hardware_formula` 验证输出电压是否与电源轨名一致！严查 **上下电阻数值画反**、反馈端错接到电感前级 (`SW`)、缺少前馈电容 `Cff` 预留。
2. **开关外围拓扑**：核对 `BST` 自举电容是否跨接在 `BST-SW`（错接 GND 无法开管/烧片）；`SW` 节点不得误接对地大电容；异步肖特基方向与耐压 > $V_{IN\_max}$；电感饱和电流 $I_{sat}$ > 峰值电流且输入/输出电容充足。
3. **LDO 热核算与压差（`ldo_thermal`）**：验算 $V_{IN\_min} - V_{OUT} > V_{dropout}$；调用公式算功耗 $P_d$ 与结温 $T_j$，排查 12V/24V 直接线性降压到大电流负载的热烧毁风险，及 1117 等芯片输出电容 ESR 稳定性要求。

### 域 4：EN / PG / RESET / 时序与防倒灌（PWR-02 / PWR-06）
1. **EN 使能脚禁止无依据悬空**；核对 UVLO 分压使能阈值。
2. **开漏输出上拉**：`PG`/`PGOOD`/`nINT`/`nFAULT` 多为开漏，需上拉且上拉域不得高于接收 MCU IO 电压。
3. **防倒灌（Back-Powering）与复位**：排查多电源共存或未上电 MCU 遭外设串口/I2C 上拉通过内部 ESD 二极管倒灌供电导致假上电不复位；检查 `NRST` 上拉与滤波电容（通常 `100nF`，忌挂 `10uF` 阻断 SWD 调试）。
)";

constexpr const char* kBuiltinSchematicChecklistPart2 =
R"(
### 域 5：局部去耦与模拟参考隔离（PWR-05）
1. 核对芯片每一组 `VDD`、`VDDIO`、`VDD_CORE`、`VDDA`、`VREF+`、`USB_VDD` 脚是否均有至少 1 颗 `100nF`（或手册要求容值）局部去耦及主储能电容；
2. 核对 `VDDA`/`AVDD`/`VREF+` 是否经磁珠/小电阻与数字电源滤波隔离，且 `VSSA/AGND` 正确接地。

### 域 6：核心 IC / SoC / BGA 逐脚、极性与封装关联（NET-03 / PCB-01）
1. **【严重红线】封装形态与引脚匹配**：核对芯片型号/`MPN`/引脚编号特征（尤其是 `A1, B2, AA12` 等 BGA 球阵编号）与 `footprint` 字段；**一旦 BGA/FBGA/WLCSP 器件错用 `QFN`/`DFN`/`SOP`/`TSSOP` 封装，立即报 `error`**！
2. **热焊盘 `EPAD` 网络与启动配置脚**：确认高/负压或隔离芯片底盘 `EPAD` 不误连 `GND`；确认 `BOOT0/BOOT1/STRAP/MODE` 及未用输入脚有明确上下拉，未使用运放接安全跟随器。
3. **分立功率管与极性**：重点检查防反接/开关 **P-MOS 与 N-MOS 的 D/S 体二极管方向**（画反即一上电体二极管直接导通失效！）、三极管 E/B/C 与封装引脚顺序一致、LED/TVS/二极管/极性电容方向及 LED 限流电阻。

### 域 7：接口、总线与时钟专题（IF-01 / IF-02 / IF-03 / CLK-01 / ESD-01）
1. **USB Type-C**：受电设备 (Sink) 的 `CC1`(A5) 与 `CC2`(B5) **必须各自独立接一颗 `5.1kΩ` 电阻到 GND**（严禁 CC1/CC2 短接共用一颗！）；`VBUS` 分压检测不得超 MCU IO 耐压；`D+/D-` 配低容值 ESD 与必要匹配电阻。
2. **I2C / SMBus（`i2c_pullup`）**：查 `i2c_pullup_candidates`，检查 `SDA/SCL` 是否缺上拉、多模块重复上拉导致并联阻值过小拉不低、以及 1.8V/3.3V/5V 上拉电压域冲突。
3. **UART / SPI / CAN / RS485 / SWD / ETH**：UART 核查 `TX↔RX` 交叉；SPI 核查 `nCS` 上拉；CAN 查 `120Ω` 端接；RS485 查上下拉偏置与 TVS；SWD 确认引出 `SWDIO/SWCLK/NRST/GND`；ETH 查 MDI AC 耦合/偏置/MDIO 上拉。
4. **无源晶振与时钟（`crystal_load`）**：必须配置两颗对地负载电容并用 `crystal_load` 验算匹配晶体标称 $C_L$；注意勿错接电源或误串过阻。

### 域 8：BOM 完备性、测试点与图纸可读性（BOM-01 / TEST-01）
1. 核查阻容/IC 是否有泛化占位值（`TBD`/`?`）、关键阻容耐压精度及核心器件 `MPN` 是否完善；
2. 核查主电源轨、`SW`、`FB`、`NRST`、调试串口/I2C 是否预留测试点 `TP` 及配套 GND 点；
3. 检查 `schematic_sheet_loads`：若复杂多芯片系统全部堆在单页过密过乱，建议按功能分页并补充「版本管理 / 系统架构 / 电源拓扑」三页概览，同时排查网标重叠与可读性问题。
)";

constexpr const char* kBuiltinPcbChecklist =
R"(## PCB 布局、布线、完整度与 DFM 深度审查清单（PCB Deep Audit）

审查 PCB（`PcbOnly` 或 `FullProject`）时，结合 `query_pcb_layout_and_dfm`、`query_similar_nets_and_parity`、`query_component_details` 与 `query_net_topology` 按以下 **8 大维度** 逐项排查：

### 维度 1：原理图-PCB 一致性与封装形态红线（PCB-01 — 一票否决）
1. **【最高优先级红线】封装错建与引脚失配**：查 `footprint_anomalies` 与核心 IC 的 `fpid`/焊盘数；凡 BGA/FBGA/WLCSP/BTB 双排器件（或球号 `A1..`）被映射成 `QFN`/`DFN`/`SOP` 或出现 `145 GND`/`81 GND` 等异常巨型散热盘、`pads` 与原理图引脚数失配，**必须直接报 `error` 叫停制板**！
2. 核查 `missing_on_pcb`、`extra_on_pcb`、`pin_net_mismatches` 以及二极管/MOS/连接器 Pin1 极性对应。

### 维度 2：板框边界、定位孔、限高与连接器朝向（PCB-01 / DFM-02）
1. 核查 `footprint_overlaps_or_oob`：凡元件焊盘/封装越出板框 `board_outline_mm` 或封装重叠碰撞（包括压入 `MountingHole` 安装孔螺丝压接区），判 `error`；
2. 核查板边连接器（USB-C、排针、端子、JST、SD 卡座）是否靠板边且**焊盘朝板内、插拔口朝板外**；相邻接插件间距是否满足带壳插拔；
3. 核查大尺寸 MLCC/晶振是否过贴近板边 V-Cut 应力折断区，以及正反面高器件安装/治具干涉。

### 维度 3：局部去耦电容焊盘级距离与极性方向（PWR-05）
1. 通过 `query_component_details` 检查每颗主控/PMIC 的 `nearest_decoupling_caps`：重点看 **`pad_to_pad_mm`（去耦电源焊盘到 IC 电源脚真实距离）**，高频/数字 `100nF` 理想 ≤ `2.5~3.0 mm`，若 > `4.0~5.0 mm` 必须报警；
2. 严查 **`reversed_polarity: true`**（电容 GND 焊盘比电源焊盘更靠近 IC 电源脚导致回流绕远）；
3. 检查多电源脚 IC 的去耦电容是否分散在各个电源引脚旁而非全堆在一个角上。

### 维度 4：开关电源热环路、SW 铜皮与 Kelvin 取样（PWR-03 / PCB-02 / EMC-01）
1. 核查 `Cin -> 电源 IC/开关管 -> L -> Cout` 功率热环路是否紧致同层布置；
2. 分压电阻 `R_top`/`R_bottom` 必须紧靠 `FB` 脚（`< 4mm`），`FB` 采样线避开电感正下方和 `SW` 铜箔并由 `Cout` 端 Kelvin 单点引出；
3. `SW` 节点面积够载流即可切忌铺过大变成辐射天线；自举电容 `C_BST` 紧靠 `BST/SW`，栅极驱动电阻紧靠 `GATE`。

### 维度 5：时钟、高速差分对、参考平面与回流过孔（CLK-01 / IF-03 / PCB-02 / EMC-01）
1. 晶振与负载电容应紧靠 MCU 时钟脚（`< 6–8mm`），下方参考层完整、禁止高速/开关线穿行、周边建议包地；
2. 核查 `diff_pair_candidates`（USB `DP/DM`、MIPI、ETH、CAN 等）正负线长差 `length_delta_mm`（USB 建议 `< 1–2mm`，高速 `< 0.5mm`）与换层过孔对称性；
3. **2 层板 vs 4+ 层板参考连续性**：2 层板严查底层 GND 铜皮是否被横跨长走线切碎成孤岛；4+ 层板严查高速线是否跨分割缝隙、或换层附近缺失伴随 **GND 回流过孔 (`Return Via`)**。

### 维度 6：载流能力、线宽与过孔数量瓶颈（PCB-02 / DFM-01）
1. 结合 `power_rail_summary` 核查每条电源轨的最小/最大线宽、总长、`zone_count` 与 `via_count`：大电流电源不得仅靠 0.2~0.35mm 细线长距离供电；
2. **【高发漏检】单颗过孔载流瓶颈**：常规 0.3mm 过孔稳态仅能安全通过约 1~1.5A；主电源干线或发热功率焊盘跨层若 `via_count` 只有 `1~2` 颗，必须提示并联多过孔阵列避免压降与烧孔。

### 维度 7：端口 ESD/TVS 流向与安规隔离（ESD-01 / EMC-02）
1. 查 `connector_esd_proximity`：接口到 TVS/ESD 距离应 `< 8–10mm` 且遵循“**连接器焊盘 → ESD/TVS 焊盘 → 主芯片**”串联流向，不可 TVS 挂长支叉；
2. 强弱电/高低压或隔离接口之间确保电气间隙/爬电距离与隔离带净空。

### 维度 8：DFM 可制造性、焊盘工艺与丝印装配（DFM-01 / DFM-02 / TEST-01）
1. 查 `board_design_rules`、原生 `drc_sample`、`unfilled_zone_count`（`> 0` 意味铜皮未灌注）及 `unrouted_nets`；
2. **立碑风险**：`0402/0603` 阻容一端无热隔离直连大铜皮、一端细线引出易致回流焊立碑；
3. **盘中孔 (Via-in-Pad)**：普通 SMD 焊盘上直接打未塞孔导通孔会漏锡虚焊；
4. **丝印与测试性**：检查位号与 Pin1/极性符号是否压焊盘/被裁切遮挡，测试点 `TP` 是否可探针触达。
)";

constexpr const char* kBuiltinReferenceAudit =
R"(## 参考文件夹与原厂资料对照审查规范（Reference Folder & OEM Datasheet Audit）

只要本次工程存在**用户配置的参考文件夹/文档**、**可信服务器/Git 目录**、**工程旁 `docs`/`ref`/`datasheets` 子目录**、**原理图器件自带 `datasheet` 链接**，或已开启**联网原厂手册检索 (`web_search_datasheet`)**，AI 必须执行以下对照审查：

### 一、参考文件夹分类利用（先 `recursive=true` 列目录，再传 `keyword` 精准搜索）
1. **公司规范/审图清单（`.md`/`.txt`/`.pdf`/`.csv`）**：提取其中的降额系数、物料优选库、连接器/安规约束作为本工程专属检查基线。
2. **原厂参考原理图/EVB 评估板/成熟参考工程（PDF / `.kicad_sch` / `.kicad_pcb` / BOM）**：围绕核心 IC 与功率链对照差异（EN/UVLO/SS/FB/BST/Cff、BOOT/STRAP/RESET、接口 ESD/终端/偏置），合理区分“主动裁剪外设”与“漏接/错接外围”。
3. **Pinmux/参考 BOM（`.csv`/`.tsv`/`.txt`）**：核对 BTB/排针引脚序是否与配对底板镜像反序，核对电感 $I_{sat}$ 与电容耐压。

### 二、原厂 Datasheet & Errata 六维强制核对法
优先阅读本地参考目录内手册，其次检索 `component_datasheets` 或调用 `web_search_datasheet`/`fetch_webpage_text` 获取原厂依据，并用 `read_reference_material(keyword=...)` 核查：
1. **Pinout & EPAD & Package**：核对引脚定义与封装形态（防 BGA 错建 QFN、防热焊盘错接 GND）；
2. **Abs Max & Operating Range**：核对工作电压与输入端口绝压降额；
3. **Vref & 典型计算**：取手册真实 `Vref` 代入 `compute_hardware_formula` 实算分压输出；
4. **Typical Application 必需外围**：检查 `COMP`/`ISET`/`ILIM`/`VREG` 退耦电容与必需上下拉；
5. **Power Sequencing & Errata**：核对上电顺序、禁倒灌要求与芯片勘误表；
6. **Datasheet PCB Layout Guidelines**：检索手册 `"Layout Guidelines"` 章节，核对指定的去耦位置、反馈避让与散热过孔数。

### 三、资料缺口诚实标注
- 若本地及联网均未找到某芯片手册，明确写明“未检索到 `<位号/型号>` 原厂资料，相关引脚/阈值待人工核对 datasheet”，严禁臆造已核查通过。
)";

constexpr const char* kBuiltinOutputAndParity =
R"(## 跨领域一致性核查与输出表达契约（Cross-Domain Parity & Reporting）

### 一、原理图 ↔ PCB 跨领域协同审查规则（FullProject 适用）
1. 确认位号、器件值、`footprint`/`fpid` 与 `DNP` 标记在原理图与 PCB 间完全一致；
2. 核对原理图中刻意分离的 `AGND/PGND/DGND`、大电流网络、开关节点 `SW`、敏感反馈 `FB`、差分对与去耦拓扑是否在 PCB 上忠实落地；
3. 核对发热器件（LDO/PMIC/大电流 MOS/SoC）在 PCB 端是否有足够散热铜皮与散热过孔阵列。

### 二、交互式审图报告结构（Copilot / MCP 对话模式）
若当前在交互对话窗口而非 JSON 引擎模式输出时，按以下工程结构给出具体位号、引脚、网络、实测/计算数据与可执行修改动作：
1. **审查范围与工程规模摘要**（页数、器件数、网络数、原生 ERC/DRC 状态、提示词版本）；
2. **🔴 阻断级致命错误 (`Error`)**；
3. **🟠 重要工程风险与规范隐患 (`Warning`)**；
4. **⚪ 未连接 / 悬空项 (`Unconnected`)**；
5. **🔵 优化、可读性与可测性建议 (`Info`)**；
6. **📋 待核实手册/缺证声明与下一步可执行动作**（如询问是否调用 `design_review_and_autofix` 进行可 Ctrl+Z 原子修复）。
)";

std::filesystem::path GetExeDirPath()
{
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len       = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len > 0 && len < std::size(buf))
    {
        return std::filesystem::path(buf, buf + len).parent_path();
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    (void)_NSGetExecutablePath(nullptr, &size);
    if (size > 0)
    {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0)
        {
            std::error_code ec;
            const std::filesystem::path canonicalPath =
                std::filesystem::weakly_canonical(std::filesystem::path(buf.c_str()), ec);
            if (!ec && !canonicalPath.empty())
            {
                return canonicalPath.parent_path();
            }
            return std::filesystem::path(buf.c_str()).parent_path();
        }
    }
#elif defined(__linux__)
    char buf[4096] = {};
    const ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0)
    {
        buf[len] = '\0';
        return std::filesystem::path(buf).parent_path();
    }
#endif
    return {};
}

bool HasPromptFilesInDir(const std::filesystem::path& dir)
{
    if (dir.empty())
    {
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec))
    {
        return false;
    }
    static constexpr const char* kCandidates[] = {
        "manifest.json",
        "00_core_discipline.md",
        "10_schematic_checklist.md",
        "15_reference_and_datasheet_audit.md",
        "20_pcb_checklist.md",
        "30_cross_domain_and_output.md",
    };
    for (const char* name : kCandidates)
    {
        if (std::filesystem::is_regular_file(dir / name, ec))
        {
            return true;
        }
    }
    return false;
}

std::string ReadSmallUtf8File(const std::filesystem::path& file_path)
{
    std::error_code ec;
    if (file_path.empty() || !std::filesystem::is_regular_file(file_path, ec))
    {
        return {};
    }
    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs.is_open())
    {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string content = oss.str();
    // Strip UTF-8 BOM if user edited file with Windows Notepad
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF)
    {
        content.erase(0, 3);
    }
    // Cap to protect context window against accidental huge edits
    constexpr std::size_t kMaxModuleBytes = 32768;
    if (content.size() > kMaxModuleBytes)
    {
        content.resize(kMaxModuleBytes);
        content += "\n...(truncated to 32KB prompt module limit)\n";
    }
    return content;
}

std::string ReadEnvVarUtf8(const char* name)
{
    if (!name || !*name)
    {
        return {};
    }
#ifdef _WIN32
    char*       raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, name) != 0 || !raw)
    {
        return {};
    }
    std::string out(raw);
    std::free(raw);
    return out;
#else
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string();
#endif
}

}  // namespace

void SetUserReviewPromptOverrideRoot(const std::filesystem::path& dir)
{
    std::lock_guard<std::mutex> lock(OverrideRootMutex());
    OverrideRootStorage() = dir;
}

std::filesystem::path GetUserReviewPromptOverrideRoot()
{
    std::lock_guard<std::mutex> lock(OverrideRootMutex());
    return OverrideRootStorage();
}

std::filesystem::path ResolveBundledReviewPromptDir()
{
    std::vector<std::filesystem::path> candidates;
    const std::filesystem::path exeDir = GetExeDirPath();
    if (!exeDir.empty())
    {
        candidates.push_back(exeDir / "assets" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / "SharedSupport" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / "Resources" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / "assets" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / "share" / "kicad" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / "share" / "lixteen" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / ".." / "assets" / "prompts" / "review");
        candidates.push_back(exeDir / ".." / ".." / ".." / "assets" / "prompts" / "review");
    }

    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!cwd.empty())
    {
        candidates.push_back(cwd / "assets" / "prompts" / "review");
        candidates.push_back(cwd / ".." / "assets" / "prompts" / "review");
        candidates.push_back(cwd / ".." / ".." / ".." / "assets" / "prompts" / "review");
    }

    for (const auto& cand : candidates)
    {
        if (HasPromptFilesInDir(cand))
        {
            const std::filesystem::path norm = std::filesystem::weakly_canonical(cand, ec);
            return norm.empty() ? cand : norm;
        }
    }
    return {};
}

std::string_view BuiltinReviewPromptContent(std::string_view module_key)
{
    if (module_key == "manifest")
    {
        return kBuiltinManifestJson;
    }
    if (module_key == "core")
    {
        return kBuiltinCoreDiscipline;
    }
    if (module_key == "schematic")
    {
        static const std::string kBuiltinSchFull =
            std::string(kBuiltinSchematicChecklistPart1) + kBuiltinSchematicChecklistPart2;
        return kBuiltinSchFull;
    }
    if (module_key == "reference")
    {
        return kBuiltinReferenceAudit;
    }
    if (module_key == "pcb")
    {
        return kBuiltinPcbChecklist;
    }
    if (module_key == "output_and_parity")
    {
        return kBuiltinOutputAndParity;
    }
    return {};
}

ReviewPromptBundle LoadReviewPromptBundle(const std::filesystem::path& user_override_dir)
{
    ReviewPromptBundle bundle;
    bundle.core_discipline         = kBuiltinCoreDiscipline;
    bundle.schematic_checklist     = std::string(kBuiltinSchematicChecklistPart1) + kBuiltinSchematicChecklistPart2;
    bundle.reference_audit         = kBuiltinReferenceAudit;
    bundle.pcb_checklist           = kBuiltinPcbChecklist;
    bundle.cross_domain_and_output = kBuiltinOutputAndParity;

    std::filesystem::path effUserDir = user_override_dir;
    if (effUserDir.empty())
    {
        const std::string envDir = TrimAscii(ReadEnvVarUtf8("LIXTEEN_REVIEW_PROMPTS_DIR"));
        if (!envDir.empty())
        {
            effUserDir = PathFromUtf8(envDir);
        }
    }
    if (effUserDir.empty())
    {
        effUserDir = GetUserReviewPromptOverrideRoot();
    }

    const std::filesystem::path bundledDir = ResolveBundledReviewPromptDir();

    const bool hasUserDir    = HasPromptFilesInDir(effUserDir);
    const bool hasBundledDir = HasPromptFilesInDir(bundledDir);

    std::string coreFile = "00_core_discipline.md";
    std::string schFile  = "10_schematic_checklist.md";
    std::string refFile  = "15_reference_and_datasheet_audit.md";
    std::string pcbFile  = "20_pcb_checklist.md";
    std::string outFile  = "30_cross_domain_and_output.md";

    auto tryReadManifest = [&](const std::filesystem::path& dir) {
        if (dir.empty())
        {
            return;
        }
        const std::string raw = ReadSmallUtf8File(dir / "manifest.json");
        if (raw.empty())
        {
            return;
        }
        const json mj = json::parse(raw.begin(), raw.end(), nullptr, false);
        if (!mj.is_object())
        {
            return;
        }
        if (mj.contains("version") && mj["version"].is_string())
        {
            const std::string v = TrimAscii(mj["version"].get<std::string>());
            if (!v.empty())
            {
                bundle.version = v;
            }
        }
        if (mj.contains("modules") && mj["modules"].is_object())
        {
            const json& mods = mj["modules"];
            if (mods.contains("core") && mods["core"].is_string())
                coreFile = mods["core"].get<std::string>();
            if (mods.contains("schematic") && mods["schematic"].is_string())
                schFile = mods["schematic"].get<std::string>();
            if (mods.contains("reference") && mods["reference"].is_string())
                refFile = mods["reference"].get<std::string>();
            if (mods.contains("pcb") && mods["pcb"].is_string())
                pcbFile = mods["pcb"].get<std::string>();
            if (mods.contains("output_and_parity") && mods["output_and_parity"].is_string())
                outFile = mods["output_and_parity"].get<std::string>();
        }
    };

    if (hasBundledDir)
    {
        tryReadManifest(bundledDir);
    }
    if (hasUserDir)
    {
        tryReadManifest(effUserDir);
    }

    int userLoadedCount    = 0;
    int bundledLoadedCount = 0;

    auto resolveModule = [&](std::string_view fname, std::string& target_text) {
        if (fname.empty())
        {
            return;
        }
        if (hasUserDir)
        {
            const std::string txt = ReadSmallUtf8File(effUserDir / PathFromUtf8(fname));
            if (!TrimAscii(txt).empty())
            {
                target_text = txt;
                bundle.loaded_modules.push_back(std::string(fname) + " (user)");
                ++userLoadedCount;
                return;
            }
        }
        if (hasBundledDir)
        {
            const std::string txt = ReadSmallUtf8File(bundledDir / PathFromUtf8(fname));
            if (!TrimAscii(txt).empty())
            {
                target_text = txt;
                bundle.loaded_modules.push_back(std::string(fname) + " (bundled)");
                ++bundledLoadedCount;
                return;
            }
        }
        bundle.loaded_modules.push_back(std::string(fname) + " (builtin)");
    };

    resolveModule(coreFile, bundle.core_discipline);
    resolveModule(schFile, bundle.schematic_checklist);
    resolveModule(refFile, bundle.reference_audit);
    resolveModule(pcbFile, bundle.pcb_checklist);
    resolveModule(outFile, bundle.cross_domain_and_output);

    // Auto-discover any extra user-added *.md rule modules under effUserDir (excluding .base/ and canonical files).
    if (hasUserDir)
    {
        std::set<std::string> canonicalNames = {
            ToLowerAscii(coreFile), ToLowerAscii(schFile), ToLowerAscii(refFile),
            ToLowerAscii(pcbFile), ToLowerAscii(outFile)};
        std::error_code                    ec;
        std::vector<std::filesystem::path> extraFiles;
        for (const auto& de : std::filesystem::directory_iterator(effUserDir, ec))
        {
            if (ec || !de.is_regular_file(ec)) continue;
            if (ToLowerAscii(PathToUtf8(de.path().extension())) != ".md") continue;
            const std::string fname = PathToUtf8(de.path().filename());
            if (canonicalNames.find(ToLowerAscii(fname)) == canonicalNames.end())
            {
                extraFiles.push_back(de.path());
            }
        }
        std::sort(extraFiles.begin(), extraFiles.end());
        for (const auto& ef : extraFiles)
        {
            const std::string txt = ReadSmallUtf8File(ef);
            if (!TrimAscii(txt).empty())
            {
                if (!bundle.extra_custom_rules.empty())
                {
                    bundle.extra_custom_rules += "\n\n";
                }
                bundle.extra_custom_rules += txt;
                bundle.loaded_modules.push_back(PathToUtf8(ef.filename()) + " (user)");
                ++userLoadedCount;
            }
        }
    }

    if (userLoadedCount >= 5 && bundledLoadedCount == 0)
    {
        bundle.source_label     = "user_override";
        bundle.active_directory = PathToUtf8(effUserDir);
    }
    else if (userLoadedCount > 0)
    {
        bundle.source_label     = "user_override(partial)";
        bundle.active_directory = PathToUtf8(effUserDir);
    }
    else if (bundledLoadedCount > 0)
    {
        bundle.source_label     = "bundled_assets";
        bundle.active_directory = PathToUtf8(bundledDir);
    }
    else
    {
        bundle.source_label = "builtin";
        bundle.active_directory.clear();
    }

    return bundle;
}

bool EnsureUserReviewPromptTemplates(
    const std::filesystem::path& user_override_dir,
    std::string*                 err_out)
{
    std::vector<PromptFileEntry> entries;
    PromptSyncSummary            summary;
    return SyncAndListPromptSuite(
        PromptSuiteKind::Review, user_override_dir, entries, &summary, err_out);
}

bool IsHardwareReviewIntent(std::string_view user_prompt)
{
    const std::string trimmed = TrimAscii(user_prompt);
    if (trimmed.empty())
    {
        return false;
    }
    const std::string low = ToLowerAscii(trimmed);
    static constexpr const char* kReviewSignals[] = {
        "审查", "检查", "审图", "排查", "排错", "挑错", "找错", "纠错", "核对", "核查",
        "复审", "自检", "诊断", "体检", "评审", "合理吗", "有没有问题", "有什么问题",
        "有什么错", "哪些错误", "报错", "告警", "review", "audit", "inspect", "diagnos",
        "check", "erc", "drc", "dfm", "parity", "lint",
    };
    for (const char* kw : kReviewSignals)
    {
        if (low.find(kw) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

bool IsHardwareModificationIntent(std::string_view user_prompt)
{
    const std::string trimmed = TrimAscii(user_prompt);
    if (trimmed.empty())
    {
        return false;
    }
    const std::string low = ToLowerAscii(trimmed);
    static constexpr const char* kModifySignals[] = {
        "修改", "改一下", "改成", "改为", "改掉", "改图", "加一", "加上", "添加", "增加",
        "补充", "放一", "放置", "摆放", "删除", "删掉", "去掉", "移除", "替换", "换一",
        "换成", "连线", "连接", "接上", "断开", "布局", "移动", "旋转", "布线", "走线",
        "铺铜", "灌铜", "画一", "绘制", "生成", "新建", "创建", "同步到", "导入pcb",
        "更新pcb", "修复", "自动修", "清零", "打叉", "加上拉", "加下拉", "加去耦",
        "modify", "edit", "change", "add ", "place", "delete", "remove", "replace",
        "swap", "connect", "wire", "route", "autoroute", "layout", "autofix", "fix ",
        "create", "draw", "synthesize", "copper zone", "pour", "sync_from_schematic",
        "mock_mutate_power_label", "__m51_antigravity_mutate__",
    };
    for (const char* kw : kModifySignals)
    {
        if (low.find(kw) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

std::string BuildScopedReviewPromptBlock(
    AiReviewScope             scope,
    const ReviewPromptBundle& bundle,
    bool                      copilot_mode)
{
    std::ostringstream ss;
    ss << "[Lixteen Review Prompt Pack v" << bundle.version << " | source=" << bundle.source_label << "]\n\n";
    ss << bundle.core_discipline << "\n";
    if (!bundle.reference_audit.empty())
    {
        ss << bundle.reference_audit << "\n";
    }

    if (scope == AiReviewScope::SchematicOnly)
    {
        ss << bundle.schematic_checklist << "\n";
        ss << "【作用域硬约束】本次仅审查原理图（SchematicOnly）。严禁调用 query_pcb_layout_and_dfm，严禁运行 DRC，严禁评论或猜测 PCB 布局/走线/丝印问题。\n";
    }
    else if (scope == AiReviewScope::PcbOnly)
    {
        ss << bundle.pcb_checklist << "\n";
        ss << "【作用域硬约束】本次聚焦 PCB 布局布线、一致对齐与 DFM（PcbOnly）。\n";
    }
    else
    {
        ss << bundle.schematic_checklist << "\n";
        ss << bundle.pcb_checklist << "\n";
    }

    if (scope == AiReviewScope::FullProject || scope == AiReviewScope::AutoStage || copilot_mode)
    {
        ss << bundle.cross_domain_and_output << "\n";
        if (!copilot_mode)
        {
            ss << "（提醒：当前处于内置 JSON 结构化审查模式，最终必须只输出单个 JSON 对象并覆写全部 22 条规范。）\n";
        }
    }
    if (!bundle.extra_custom_rules.empty())
    {
        ss << "\n" << bundle.extra_custom_rules << "\n";
    }
    return ss.str();
}

}  // namespace lixteen::ai
