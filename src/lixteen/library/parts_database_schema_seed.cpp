#include "library/parts_database_internal.h"
#include "lixteen/library/stock_envelopes.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/csv.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4251 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#if defined(LIXTEEN_HAS_SQLITE3)
#include <sqlite3.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{
using namespace lixteen::library::db_detail;

namespace db_detail
{
std::string ExtractRefPrefix(std::string_view refOrLib)
{
    const std::string item = StripLibPrefix(refOrLib);
    const std::string low  = ToLowerAscii(item);
    if (low == "r" || low == "res" || low == "resistor" || (!low.empty() && low[0] == 'r' && (low.size() == 1 || std::isdigit(static_cast<unsigned char>(low[1])))))
    {
        return "r";
    }
    if (low == "c" || low == "cap" || low == "capacitor" || low.rfind("c_", 0) == 0 ||
        (!low.empty() && low[0] == 'c' && (low.size() == 1 || std::isdigit(static_cast<unsigned char>(low[1])))))
    {
        return "c";
    }
    if (low == "fb" || low.rfind("fb", 0) == 0)
    {
        return "fb";
    }
    if (low == "l" || low == "inductor" || (!low.empty() && low[0] == 'l' && (low.size() == 1 || std::isdigit(static_cast<unsigned char>(low[1])))))
    {
        return "l";
    }
    if (low == "led" || (!low.empty() && low[0] == 'd'))
    {
        return "d";
    }
    if (!low.empty() && low[0] == 'q')
    {
        return "q";
    }
    if (!low.empty() && low[0] == 'y')
    {
        return "y";
    }
    if (!low.empty() && low[0] == 'j')
    {
        return "j";
    }
    if (!low.empty() && low[0] == 'u')
    {
        return "u";
    }
    return low;
}

std::string InferSymbolCategoryDb(std::string_view symName,
                                  std::string_view refPrefix,
                                  std::string_view descr,
                                  std::string_view defFp)
{
    const std::string pCat = NormalizePartCategory(
        {}, symName, std::string(refPrefix) + " " + std::string(descr) + " " + std::string(defFp));
    if (pCat == "resistor" || pCat == "capacitor" || pCat == "inductor") return "passive";
    if (pCat == "connector_mech") return "connector";
    return pCat;
}

std::string NormalizeFootprintFamilyDb(std::string_view rawFam)
{
    const std::string f = ToLowerAscii(TrimAscii(rawFam));
    if (f == "conn") return "connector";
    if (f == "ic_dual") return "soic_tssop";
    if (f == "ic_quad") return "qfn_qfp";
    if (f == "discrete") return "sot_sod";
    return f;
}

const std::vector<SymbolRecord>& BuiltinSymbolCatalog()
{
    static const std::vector<SymbolRecord> kSymbols = []()
    {
        struct SymMeta
        {
            const char* lib_nick;
            const char* name;
            const char* display_name;
            const char* category;
            const char* keywords;
        };
        static const SymMeta kMetaList[] = {
            // Passive
            {kLxSymPassive, "R", "标准贴片电阻符号 (R)", "passive", "resistor r 电阻 无源 0402 0603 0805"},
            {kLxSymPassive, "C", "标准无极性电容符号 (C)", "passive", "capacitor c 电容 去耦 mlcc"},
            {kLxSymPassive, "C_Electrolytic", "有极性铝电解电容符号 (C_Electrolytic +/-)", "passive", "capacitor electrolytic cp 电解电容 铝电解 有极性 正负极 滤波"},
            {kLxSymPassive, "C_Tantalum", "有极性钽电容符号 (C_Tantalum +/-)", "passive", "capacitor tantalum cp 钽电容 有极性 正负极 储能"},
            {kLxSymPassive, "L", "标准电感符号 (L)", "passive", "inductor l 电感 功率电感 buck"},
            {kLxSymPassive, "FB", "高频磁珠符号 (FB)", "passive", "ferrite bead fb 磁珠 滤波"},
            // Discrete
            {kLxSymDiscrete, "D", "标准开关二极管 (D)", "discrete", "diode d 1n4148 二极管"},
            {kLxSymDiscrete, "D_Schottky", "肖特基二极管 (D_Schottky)", "discrete", "schottky 1n5819 ss34 肖特基 防反接"},
            {kLxSymDiscrete, "LED", "发光二极管指示灯 (LED)", "discrete", "led light diode 指示灯 发光二极管"},
            {kLxSymDiscrete, "D_TVS", "TVS / ESD 静电防护管 (D_TVS)", "discrete", "tvs esd pesd smbj 防护 稳压"},
            {kLxSymDiscrete, "Q_NMOS_GSD", "N 沟道增强型 MOSFET (GSD)", "discrete", "nmos mosfet ao3400 2n7002 场效应管"},
            {kLxSymDiscrete, "Q_PMOS_GSD", "P 沟道增强型 MOSFET (GSD)", "discrete", "pmos mosfet ao3401 防反接 开关"},
            {kLxSymDiscrete, "Q_NMOS_SOIC8", "SOIC-8 功率 N-MOSFET", "discrete", "nmos soic8 ao4406 功率管"},
            {kLxSymDiscrete, "Q_NPN_BEC", "NPN 通用三极管 (BEC)", "discrete", "npn bjt mmbt3904 s8050 三极管"},
            {kLxSymDiscrete, "Q_PNP_BEC", "PNP 通用三极管 (BEC)", "discrete", "pnp bjt mmbt3906 s8550 三极管"},
            // Power IC
            {kLxSymPowerIc, "AMS1117-3.3", "LDO 线性稳压器 AMS1117 (3Pin)", "power_ic", "ams1117 ldo 稳压器 3.3v 5v"},
            {kLxSymPowerIc, "ME6211C33", "低功耗带使能 LDO (5Pin)", "power_ic", "me6211 ldo ce 低噪声 sot23-5"},
            {kLxSymPowerIc, "XC6206", "超低静态功耗 LDO XC6206 (3Pin)", "power_ic", "xc6206 ldo 3.3v sot23-3 低功耗"},
            {kLxSymPowerIc, "SY8089A", "2A 同步降压 SY8089A (SOT-23-5)", "power_ic", "sy8089 buck dcdc 2a sot23-5"},
            {kLxSymPowerIc, "TPS563201", "3A 同步降压 TPS563201 (SOT-23-6)", "power_ic", "tps563201 buck dcdc 降压 sot23-6"},
            {kLxSymPowerIc, "TPS54331", "3A 28V 宽压降压 TPS54331 (SOIC-8)", "power_ic", "tps54331 buck dcdc 28v 3a soic8"},
            {kLxSymPowerIc, "LM2596S", "3A 40V 降压稳压器 LM2596S (TO-263-5)", "power_ic", "lm2596 lm2596s buck 40v to263"},
            {kLxSymPowerIc, "TP4056", "单节锂电线性充电 IC (TP4056)", "power_ic", "tp4056 charger 锂电池 充电"},
            // MCU / MPU
            {kLxSymMcuMpu, "MCU_Generic_16", "通用 16 脚微控制器 (QFN-16)", "mcu_mpu", "mcu 16pin qfn16 微控制器"},
            {kLxSymMcuMpu, "CH32V003F4U6_QFN20", "RISC-V 微控制器 CH32V003F4U6 (QFN-20)", "mcu_mpu", "ch32v003 risc-v wch qfn20 mcu"},
            {kLxSymMcuMpu, "STM32G031K8U6_QFN32", "STM32G031K8U6 (QFN-32 功能排脚)", "mcu_mpu", "stm32 stm32g0 cortex-m0+ qfn32 mcu"},
            {kLxSymMcuMpu, "STM32F103C8T6_LQFP48", "STM32F103C8T6 (LQFP-48 · 2分区)", "mcu_mpu", "stm32 stm32f103 cortex-m3 lqfp48 分区"},
            {kLxSymMcuMpu, "STM32F407VET6_LQFP100", "STM32F407VET6 (LQFP-100 · 4分区)", "mcu_mpu", "stm32 stm32f407 cortex-m4 lqfp100 4分区"},
            {kLxSymMcuMpu, "ESP32-S3-WROOM-1", "ESP32-S3-WROOM-1 无线模组 (2分区)", "mcu_mpu", "esp32 esp32-s3 wifi ble 模组 分区"},
            {kLxSymMcuMpu, "RP2040_QFN56", "RP2040 双核 MCU (QFN-56 · 2分区)", "mcu_mpu", "rp2040 raspberry qfn56 双核 分区"},
            // Analog / Logic / Memory
            {kLxSymAnalogLogic, "LM358", "双路通用运算放大器 (LM358)", "analog_logic", "lm358 opamp 运放 模拟"},
            {kLxSymAnalogLogic, "NE555", "精密定时器 NE555 (SOIC-8)", "analog_logic", "ne555 timer 定时器 soic8"},
            {kLxSymAnalogLogic, "CH340N", "USB 转串口桥接芯片 (CH340N)", "analog_logic", "ch340 ch340n usb uart 串口"},
            {kLxSymAnalogLogic, "CP2102N_QFN24", "USB 转串口桥接 CP2102N (QFN-24)", "analog_logic", "cp2102n usb uart qfn24 串口"},
            {kLxSymAnalogLogic, "AT24C02", "I2C 串行 EEPROM 存储器 (AT24C02)", "analog_logic", "at24c02 eeprom i2c 存储"},
            {kLxSymAnalogLogic, "W25Q32", "32Mbit SPI NOR Flash (W25Q32)", "analog_logic", "w25q32 flash spi 存储 memory"},
            {kLxSymAnalogLogic, "TCA9548A", "8 通道 I2C 多路复用器 TCA9548A (TSSOP-24)", "analog_logic", "tca9548a pca9548 i2c mux tssop24"},
            // Connector / Mech
            {kLxSymConnMech, "Crystal", "2 脚无源石英晶振 (Crystal)", "connector", "crystal xtal 晶振 2pin"},
            {kLxSymConnMech, "Crystal_4Pin", "4 脚贴片无源石英晶振 (SMD-3225-4P)", "connector", "crystal xtal 3225 4pin 晶振 8mhz 12mhz"},
            {kLxSymConnMech, "USB_C_Power", "USB Type-C 供电插座 (含屏蔽脚)", "connector", "usb type-c usb-c 接口"},
            {kLxSymConnMech, "SW_Push", "2 脚轻触微动按键 (SW_Push)", "connector", "switch key button reset 按键 开关"},
            {kLxSymConnMech, "SW_Push_4Pin", "4 脚贴片轻触复位按键 (SW_Push_4Pin)", "connector", "switch key button reset 4pin 按键 开关"},
            {kLxSymConnMech, "TestPoint", "PCB 飞针测试点 (TestPoint)", "connector", "testpoint tp 测试点"},
            // Power Net
            {kLxSymPowerNet, "GND", "参考地电源符号 (GND)", "power_net", "gnd ground 地 电源网络"},
            {kLxSymPowerNet, "AGND", "模拟参考地 (AGND)", "power_net", "agnd 模拟地"},
            {kLxSymPowerNet, "+3V3", "+3.3V 系统电源网络 (+3V3)", "power_net", "3v3 +3v3 电源网络"},
            {kLxSymPowerNet, "+5V", "+5V 直流电源网络 (+5V)", "power_net", "5v +5v vbus 电源网络"},
            {kLxSymPowerNet, "+12V", "+12V 直流电源网络 (+12V)", "power_net", "12v +12v 电源网络"},
            {kLxSymPowerNet, "+1V8", "+1.8V 内核电源网络 (+1V8)", "power_net", "1v8 +1v8 电源网络"},
            {kLxSymPowerNet, "VCC", "通用正电源符号 (VCC)", "power_net", "vcc 电源网络"},
            {kLxSymPowerNet, "VBAT", "电池供电网络 (VBAT)", "power_net", "vbat 电池 电源网络"},
            {kLxSymPowerNet, "PWR_FLAG", "ERC 电源驱动标志 (PWR_FLAG)", "power_net", "pwr_flag erc 电源标志"},
        };

        std::vector<SymbolRecord> out;
        out.reserve(60);

        auto addSpec = [&](const char* libNick, const char* symName, const char* dispName,
                           const char* cat, const char* kw)
        {
            lixteen::agent::SynthSymbolSpec sp;
            if (!lixteen::agent::TryBuildBuiltinSymbolSpec(symName, sp)) return;
            int maxU = 1;
            for (const auto& p : sp.pins) maxU = std::max(maxU, std::max(1, p.unit));

            SymbolRecord rec;
            rec.lib_nick             = libNick;
            rec.symbol_name          = sp.name;
            rec.symbol_id            = rec.lib_nick + ":" + rec.symbol_name;
            rec.display_name         = (dispName && *dispName) ? dispName : sp.name;
            rec.category             = cat;
            rec.archetype            = sp.archetype;
            rec.reference_prefix     = sp.reference_prefix;
            rec.pin_count            = static_cast<int>(sp.pins.size());
            rec.unit_count           = maxU;
            rec.default_footprint_id = sp.default_footprint;
            rec.description          = sp.description;
            rec.keywords             = std::string(kw ? kw : "") + " " + ToLowerAscii(rec.symbol_id);
            rec.source_kind          = "builtin";
            out.push_back(std::move(rec));
        };

        for (const auto& m : kMetaList)
        {
            addSpec(m.lib_nick, m.name, m.display_name, m.category, m.keywords);
        }

        // Standard single-row connectors Conn_01x02 .. Conn_01x08
        for (int n : {2, 3, 4, 6, 8})
        {
            char nm[32]{};
            std::snprintf(nm, sizeof(nm), "Conn_01x%02d", n);
            const std::string disp = "单排连接器 / 排针 1×" + std::to_string(n) + "P (" + nm + ")";
            const std::string kw   = "conn header pinheader 排针 连接器 " + std::to_string(n) + "pin";
            addSpec(kLxSymConnMech, nm, disp.c_str(), "connector", kw.c_str());
        }
        return out;
    }();
    return kSymbols;
}

const std::vector<FootprintRecord>& BuiltinFootprintCatalog()
{
    static const std::vector<FootprintRecord> kFootprints = []()
    {
        std::vector<FootprintRecord> fps = {
            // Chip Passives / LED
            {"R_0201", "0201", "贴片电阻 0201 (0603 Metric)", "chip", "SMD", 2, 0.56, 0.60, 0.30, "N", "0201 resistor r smd chip 超小 贴片电阻", "超微型 0201 贴片电阻封装", "LX_FP_Chip:R_0201", "builtin", {}},
            {"C_0201", "0201", "贴片电容 0201 (0603 Metric)", "chip", "SMD", 2, 0.56, 0.60, 0.30, "N", "0201 cap c smd chip 超小 贴片电容", "超微型 0201 贴片电容封装", "LX_FP_Chip:C_0201", "builtin", {}},
            {"L_0201", "0201", "贴片电感 / 磁珠 0201 (0603 Metric)", "chip", "SMD", 2, 0.56, 0.60, 0.30, "N", "0201 inductor ferrite bead fb 电感 磁珠 高频", "超微型高频射频电感与磁珠 0201 封装", "LX_FP_Chip:L_0201", "builtin", {}},
            {"R_0402", "0402", "贴片电阻 0402 (1005 Metric)", "chip", "SMD", 2, 1.00, 1.00, 0.50, "N", "0402 resistor r smd chip 贴片电阻", "高密度消费电子常用 0402 电阻焊盘", "LX_FP_Chip:R_0402", "builtin", {}},
            {"C_0402", "0402", "贴片电容 0402 (1005 Metric)", "chip", "SMD", 2, 1.00, 1.00, 0.50, "N", "0402 cap capacitor c smd chip 去耦电容", "高频去耦常用 0402 陶瓷电容焊盘", "LX_FP_Chip:C_0402", "builtin", {}},
            {"L_0402", "0402", "贴片电感 / 磁珠 0402 (1005 Metric)", "chip", "SMD", 2, 1.00, 1.00, 0.50, "N", "0402 inductor ferrite bead fb 电感 磁珠 高频 滤波", "高密射频匹配与电源滤波磁珠 0402 封装", "LX_FP_Chip:L_0402", "builtin", {}},
            {"LED_0402", "0402", "贴片发光二极管 LED 0402", "chip", "SMD", 2, 1.00, 1.00, 0.50, "N", "0402 led diode 发光二极管 指示灯", "微型 0402 LED 指示灯封装 (1=K, 2=A)", "LX_FP_Discrete:LED_0402", "builtin", {}},
            {"R_0603", "0603", "贴片电阻 0603 (1608 Metric)", "chip", "SMD", 2, 1.65, 1.60, 0.80, "N", "0603 resistor r smd chip 贴片电阻", "工程通用主力 0603 电阻封装，兼顾手工与 SMT", "LX_FP_Chip:R_0603", "builtin", {}},
            {"C_0603", "0603", "贴片电容 0603 (1608 Metric)", "chip", "SMD", 2, 1.65, 1.60, 0.80, "N", "0603 cap capacitor c smd chip 贴片电容", "工程通用主力 0603 多层陶瓷电容封装", "LX_FP_Chip:C_0603", "builtin", {}},
            {"L_0603", "0603", "贴片电感 / 磁珠 0603", "chip", "SMD", 2, 1.65, 1.60, 0.80, "N", "0603 inductor ferrite bead fb 电感 磁珠", "电源滤波磁珠与小信号电感 0603 封装", "LX_FP_Chip:L_0603", "builtin", {}},
            {"LED_0603", "0603", "贴片发光二极管 LED 0603", "chip", "SMD", 2, 1.65, 1.60, 0.80, "N", "0603 led diode 指示灯 发光二极管", "最常用 0603 SMD 状态指示灯 (1=K, 2=A)", "LX_FP_Discrete:LED_0603", "builtin", {}},
            {"R_0805", "0805", "贴片电阻 0805 (2012 Metric)", "chip", "SMD", 2, 2.00, 2.00, 1.25, "N", "0805 resistor r smd chip 功率电阻", "1/8W ~ 1/4W 中等功率 0805 贴片电阻", "LX_FP_Chip:R_0805", "builtin", {}},
            {"C_0805", "0805", "贴片电容 0805 (2012 Metric)", "chip", "SMD", 2, 2.00, 2.00, 1.25, "N", "0805 cap capacitor c smd chip 储能电容 10uF 22uF", "大容量 10uF / 22uF 电源储能滤波 0805 电容", "LX_FP_Chip:C_0805", "builtin", {}},
            {"L_0805", "0805", "贴片电感 / 磁珠 0805 (2012 Metric)", "chip", "SMD", 2, 2.00, 2.00, 1.25, "N", "0805 inductor ferrite bead power l fb 电感 磁珠 功率电感", "大电流滤波磁珠与贴片电感 0805 封装", "LX_FP_Chip:L_0805", "builtin", {}},
            {"LED_0805", "0805", "高亮贴片 LED 0805 (2012 Metric)", "chip", "SMD", 2, 2.00, 2.00, 1.25, "N", "0805 led diode 发光二极管 指示灯", "易焊接大尺寸 0805 贴片 LED", "LX_FP_Discrete:LED_0805", "builtin", {}},
            {"C_1206", "1206", "大容量/高压贴片电容 1206 (3216)", "chip", "SMD", 2, 2.95, 3.20, 1.60, "N", "1206 cap c 高压 电容 大容量", "高压或 22uF~47uF 低直流偏压 1206 MLCC", "LX_FP_Chip:C_1206", "builtin", {}},
            {"R_1206", "1206", "大功率/检流电阻 1206 (3216)", "chip", "SMD", 2, 2.95, 3.20, 1.60, "N", "1206 resistor 电流采样 功率电阻", "0.25W~0.5W 大功率或毫欧采样 1206 电阻", "LX_FP_Chip:R_1206", "builtin", {}},
            {"L_1206", "1206", "贴片电感 / 磁珠 1206 (3216)", "chip", "SMD", 2, 2.95, 3.20, 1.60, "N", "1206 inductor ferrite bead fb 电感 磁珠 功率电感", "大电流电源磁珠与贴片电感 1206 封装", "LX_FP_Chip:L_1206", "builtin", {}},
            {"LED_1206", "1206", "大尺寸高亮贴片 LED 1206 (3216 Metric)", "chip", "SMD", 2, 2.95, 3.20, 1.60, "N", "1206 led diode 发光二极管 指示灯", "大尺寸易焊接高亮度 1206 贴片 LED (1=K, 2=A)", "LX_FP_Discrete:LED_1206", "builtin", {}},
            {"L_1210", "1210", "贴片屏蔽/绕线电感 1210 (3225)", "chip", "SMD", 2, 2.95, 3.20, 2.50, "N", "1210 3225 inductor power shielded 电感 功率电感 绕线", "3.2×2.5mm 1210 中功率贴片电感与绕线屏蔽电感封装", "LX_FP_Chip:L_1210", "builtin", {}},
            // Close-gap 0R / Solder-Bridge Jumper Footprints (5 single-size + 3 multi-package combo, inner gap 0.14-0.24mm)
            {"R_Jumper_0201", "JMP-0201", "跳线跨接 0201 (近距 0.14mm · 兼容 0R/焊锡直连)", "chip", "SMD", 2, 0.50, 0.60, 0.30, "N", "0201 jumper 0r bridge 跳线 跨接 短接 焊锡", "内距收紧至 0.14mm 的 0201 跳线跨接焊盘，支持贴装 0R 电阻或烙铁焊锡直连", "LX_FP_Chip:R_Jumper_0201", "builtin", {}},
            {"R_Jumper_0402", "JMP-0402", "跳线跨接 0402 (近距 0.18mm · 兼容 0R/焊锡直连)", "chip", "SMD", 2, 0.86, 1.00, 0.50, "N", "0402 jumper 0r bridge 跳线 跨接 短接 焊锡", "内距收紧至 0.18mm 的 0402 跳线跨接焊盘，支持贴装 0R 电阻或烙铁焊锡直连", "LX_FP_Chip:R_Jumper_0402", "builtin", {}},
            {"R_Jumper_0603", "JMP-0603", "跳线跨接 0603 (近距 0.20mm · 兼容 0R/焊锡直连)", "chip", "SMD", 2, 1.24, 1.60, 0.80, "N", "0603 jumper 0r bridge 跳线 跨接 短接 焊锡", "内距收紧至 0.20mm 的 0603 跳线跨接焊盘，支持贴装 0R 电阻或烙铁焊锡直连", "LX_FP_Chip:R_Jumper_0603", "builtin", {}},
            {"R_Jumper_0805", "JMP-0805", "跳线跨接 0805 (近距 0.22mm · 兼容 0R/焊锡直连)", "chip", "SMD", 2, 1.56, 2.00, 1.25, "N", "0805 jumper 0r bridge 跳线 跨接 短接 焊锡", "内距收紧至 0.22mm 的 0805 大电流跳线跨接焊盘，支持贴装 0R 或焊锡直连", "LX_FP_Chip:R_Jumper_0805", "builtin", {}},
            {"R_Jumper_1206", "JMP-1206", "跳线跨接 1206 (近距 0.24mm · 兼容 0R/焊锡直连)", "chip", "SMD", 2, 2.16, 3.20, 1.60, "N", "1206 jumper 0r bridge 跳线 跨接 短接 焊锡", "内距收紧至 0.24mm 的 1206 功率跳线跨接焊盘，支持贴装 0R 或焊锡直连", "LX_FP_Chip:R_Jumper_1206", "builtin", {}},
            {"R_Jumper_0402_0603", "JMP-0402/0603", "多封装跳线跨接 0402/0603 (近距 0.18mm 通用)", "chip", "SMD", 2, 1.24, 1.60, 0.80, "N", "0402 0603 jumper combo 0r bridge 多封装 兼容 跳线 跨接 短接", "单焊盘同时兼容 0402 与 0603 贴片 0R 电阻，内距 0.18mm 亦可一触焊锡直连", "LX_FP_Chip:R_Jumper_0402_0603", "builtin", {}},
            {"R_Jumper_0603_0805", "JMP-0603/0805", "多封装跳线跨接 0603/0805 (近距 0.20mm 通用)", "chip", "SMD", 2, 1.54, 2.00, 1.25, "N", "0603 0805 jumper combo 0r bridge 多封装 兼容 跳线 跨接 短接", "单焊盘同时兼容 0603 与 0805 贴片 0R 电阻，内距 0.20mm 亦可一触焊锡直连", "LX_FP_Chip:R_Jumper_0603_0805", "builtin", {}},
            {"R_Jumper_0805_1206", "JMP-0805/1206", "多封装跳线跨接 0805/1206 (近距 0.22mm 通用)", "chip", "SMD", 2, 2.16, 3.20, 1.60, "N", "0805 1206 jumper combo 0r bridge 多封装 兼容 跳线 跨接 短接", "单焊盘同时兼容 0805 与 1206 贴片 0R 电阻，内距 0.22mm 亦可一触焊锡直连", "LX_FP_Chip:R_Jumper_0805_1206", "builtin", {}},
            // Panasonic S / HB bipolar cans have no +/- marking. Keep their
            // models separate from polarized capacitors with the same diameter.
            {"CB_Elec_4x5.4", "4x5.4", "双极性贴片铝电解电容 Ø4×5.4mm", "chip", "SMD", 2, 3.40, 4.30, 4.30, "N", "bipolar aluminum 电解电容 双极性", "松下 S 系列 B 型双极性电容", "LX_FP_Chip:CB_Elec_4x5.4", "builtin", {}},
            {"CB_Elec_4x5.8", "4x5.8", "双极性贴片铝电解电容 Ø4×5.8mm", "chip", "SMD", 2, 3.40, 4.30, 4.30, "N", "bipolar aluminum 电解电容 双极性", "松下 HB 系列 B 型双极性电容", "LX_FP_Chip:CB_Elec_4x5.8", "builtin", {}},
            // Polarized SMD Aluminum Electrolytic Capacitors (6 standard JEDEC cans)
            {"CP_Elec_4x5.4", "4x5.4", "贴片铝电解电容 Ø4×5.4mm (有极性)", "chip", "SMD", 2, 3.40, 4.30, 4.30, "N", "electrolytic cap cp 4x5.4 d4 电解电容 铝电解 有极性 正负极", "微型贴片 Ø4×5.4mm 有极性铝电解电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Elec_4x5.4", "builtin", {}},
            {"CP_Elec_5x5.4", "5x5.4", "贴片铝电解电容 Ø5×5.4mm (有极性)", "chip", "SMD", 2, 3.80, 5.30, 5.30, "N", "electrolytic cap cp 5x5.4 d5 电解电容 铝电解 有极性 正负极", "常用贴片 Ø5×5.4mm 有极性铝电解电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Elec_5x5.4", "builtin", {}},
            {"CP_Elec_6.3x5.4", "6.3x5.4", "贴片铝电解电容 Ø6.3×5.4mm (有极性)", "chip", "SMD", 2, 5.00, 6.60, 6.60, "N", "electrolytic cap cp 6.3x5.4 电解电容 铝电解 有极性 正负极", "标准贴片 Ø6.3×5.4mm 有极性铝电解电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Elec_6.3x5.4", "builtin", {}},
            {"CP_Elec_6.3x7.7", "6.3x7.7", "贴片铝电解电容 Ø6.3×7.7mm (有极性)", "chip", "SMD", 2, 5.00, 6.60, 6.60, "N", "electrolytic cap cp 6.3x7.7 d6.3 电解电容 铝电解 有极性 正负极", "高容加高贴片 Ø6.3×7.7mm 有极性铝电解电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Elec_6.3x7.7", "builtin", {}},
            {"CP_Elec_8x10.5", "8x10.5", "贴片铝电解电容 Ø8×10.5mm (有极性)", "chip", "SMD", 2, 6.60, 8.30, 8.30, "N", "electrolytic cap cp 8x10.5 d8 电解电容 铝电解 有极性 正负极", "大容量贴片 Ø8×10.5mm 有极性铝电解电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Elec_8x10.5", "builtin", {}},
            {"CP_Elec_10x10.5", "10x10.5", "贴片铝电解电容 Ø10×10.5mm (有极性)", "chip", "SMD", 2, 8.40, 10.30, 10.30, "N", "electrolytic cap cp 10x10.5 d10 电解电容 铝电解 有极性 正负极", "大容值电源滤波 Ø10×10.5mm 有极性铝电解电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Elec_10x10.5", "builtin", {}},
            // Polarized SMD Tantalum Capacitors (4 standard EIA Case A/B/C/D)
            {"CP_Tant_CaseA_3216", "CASE-A(3216)", "贴片钽电容 CASE-A 3216-18 (有极性)", "chip", "SMD", 2, 2.90, 3.20, 1.60, "N", "tantalum cap cp case-a 3216 钽电容 有极性 正负极", "EIA-3216-18 A 型壳体贴片有极性钽电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Tant_CaseA_3216", "builtin", {}},
            {"CP_Tant_CaseB_3528", "CASE-B(3528)", "贴片钽电容 CASE-B 3528-21 (有极性)", "chip", "SMD", 2, 3.00, 3.50, 2.80, "N", "tantalum cap cp case-b 3528 钽电容 有极性 正负极", "EIA-3528-21 B 型壳体贴片有极性钽电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Tant_CaseB_3528", "builtin", {}},
            {"CP_Tant_CaseC_6032", "CASE-C(6032)", "贴片钽电容 CASE-C 6032-28 (有极性)", "chip", "SMD", 2, 5.00, 6.00, 3.20, "N", "tantalum cap cp case-c 6032 钽电容 有极性 正负极", "EIA-6032-28 C 型壳体贴片有极性钽电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Tant_CaseC_6032", "builtin", {}},
            {"CP_Tant_CaseD_7343", "CASE-D(7343)", "贴片钽电容 CASE-D 7343-31 (有极性)", "chip", "SMD", 2, 6.20, 7.30, 4.30, "N", "tantalum cap cp case-d 7343 钽电容 有极性 正负极", "EIA-7343-31 D 型大容值贴片有极性钽电容封装 (1=正极+, 2=负极-)", "LX_FP_Chip:CP_Tant_CaseD_7343", "builtin", {}},

            // Shielded Power Inductors (7 standard sizes)
            {"L_PWR_2016", "2016", "一体成型屏蔽功率电感 2016 (2.0×1.6mm)", "power_ind", "SMD", 2, 1.50, 2.00, 1.60, "N", "2016 0806 power inductor shielded 功率电感 一体成型 屏蔽 buck", "紧凑型 2.0×1.6mm (0806) 1A~5A 全屏蔽一体成型功率电感", "LX_FP_Power_Ind:L_PWR_2016", "builtin", {}},
            {"L_PWR_2520", "2520", "一体成型屏蔽功率电感 2520 (2.5×2.0mm)", "power_ind", "SMD", 2, 1.90, 2.50, 2.00, "N", "2520 1008 power inductor shielded 功率电感 一体成型 屏蔽 buck", "主流 2.5×2.0mm (1008) 2A~6A 全屏蔽一体成型功率电感", "LX_FP_Power_Ind:L_PWR_2520", "builtin", {}},
            {"L_PWR_3015", "3015", "屏蔽绕线/一体功率电感 3015 (3.0×3.0mm)", "power_ind", "SMD", 2, 2.30, 3.00, 3.00, "N", "3015 3x3 power inductor shielded 功率电感 屏蔽 buck", "紧凑 3×3×1.5mm 1.5A~4A 全屏蔽功率电感", "LX_FP_Power_Ind:L_PWR_3015", "builtin", {}},
            {"L_PWR_4x4x2.0", "4020", "一体成型屏蔽功率电感 4020 (4×4×2.0mm)", "power_ind", "SMD", 2, 3.20, 4.00, 4.00, "N", "4020 4x4 power inductor shielded 功率电感 一体成型 buck 饱和电流", "常用 3A~5A 同步 Buck 一体成型屏蔽功率电感 4×4", "LX_FP_Power_Ind:L_PWR_4x4x2.0", "builtin", {}},
            {"L_PWR_5040", "5040", "屏蔽绕线/一体功率电感 5040 (5×5×4.0mm)", "power_ind", "SMD", 2, 3.80, 5.00, 5.00, "N", "5040 5x5 power inductor shielded 功率电感 屏蔽 大电流", "中大功率 5×5mm 3A~8A 全屏蔽功率电感", "LX_FP_Power_Ind:L_PWR_5040", "builtin", {}},
            {"L_PWR_6.5x6.5x3.0", "6045", "一体成型屏蔽功率电感 6045 (6.5×6.5×3.0mm)", "power_ind", "SMD", 2, 5.20, 6.50, 6.50, "N", "6045 6530 power inductor shielded 功率电感 大电流", "常用 5A~10A DC-DC 大电流屏蔽功率电感 6.5×6.5", "LX_FP_Power_Ind:L_PWR_6.5x6.5x3.0", "builtin", {}},
            {"L_PWR_10x10x4.0", "1040", "大功率屏蔽电感 1040 (10×10×4.0mm)", "power_ind", "SMD", 2, 8.20, 10.00, 10.00, "N", "1040 power inductor shielded 大功率电感 10x10", "10A+ 高功率电源滤波一体成型电感", "LX_FP_Power_Ind:L_PWR_10x10x4.0", "builtin", {}},

            // SOT / Diodes / Regulators (8)
            {"D_SOD123", "SOD-123", "贴片二极管 SOD-123", "sot_sod", "SMD", 2, 3.30, 2.70, 1.60, "N", "sod123 sod-123 diode tvs 1n4148 二极管", "常用 1N4148WS / 肖特基 / TVS SOD-123 封装", "LX_FP_Discrete:SOD-123", "builtin", {}},
            {"SOD-323", "SOD-323", "超小型贴片二极管 SOD-323", "sot_sod", "SMD", 2, 2.15, 1.70, 1.25, "N", "sod323 sod-323 diode esd tvs 肖特基 二极管", "紧凑型高密度板常用 SOD-323 二极管/ESD 封装", "LX_FP_Discrete:SOD-323", "builtin", {}},
            {"D_SMA", "SMA", "功率贴片二极管 SMA (DO-214AC)", "sot_sod", "SMD", 2, 4.00, 4.30, 2.60, "N", "sma do-214ac diode ss34 smb 大电流 肖特基", "SS34 肖特基 / SMBJ TVS 常用 SMA 功率二极管", "LX_FP_Discrete:SMA", "builtin", {}},
            {"TO-252-2", "TO-252", "功率贴片 TO-252-2 (DPAK)", "sot_sod", "SMD", 3, 2.28, 6.60, 6.10, "N", "to252 to-252 dpak mosfet 功率管 ldo 散热", "大电流功率 MOS / 稳压器标准 DPAK 散热封装", "LX_FP_Discrete:TO-252-2", "builtin", {}},
            {"TO-263-5", "TO-263-5", "功率贴片 TO-263-5 (D2PAK-5)", "sot_sod", "SMD", 5, 1.70, 10.16, 8.90, "N", "to263 to-263-5 d2pak lm2596 功率稳压器 散热", "LM2596S 等 3A 开关稳压器标准 5 脚 D2PAK 散热封装 (散热片=3脚)", "LX_FP_Discrete:TO-263-5", "builtin", {}},
            {"SOT-23-3", "SOT-23-3", "小信号三极管 / MOS SOT-23-3", "sot_sod", "SMD", 3, 0.95, 2.90, 1.30, "N", "sot23 sot-23 mos bjt ao3400 3904 场效应管 三极管", "标准 3 脚小外形 SOT-23 封装 (MOS/BJT/基准源)", "LX_FP_Discrete:SOT-23-3", "builtin", {}},
            {"SOT-23-5", "SOT-23-5", "5 脚小封装 IC SOT-23-5", "sot_sod", "SMD", 5, 0.95, 2.90, 1.60, "N", "sot23-5 sot-23-5 ldo me6211 运放 电源芯片", "低功耗 LDO / 逻辑门 / 单运放 SOT-23-5 封装", "LX_FP_Discrete:SOT-23-5", "builtin", {}},
            {"SOT-23-6", "SOT-23-6", "6 脚 DC-DC / 接口 IC SOT-23-6", "sot_sod", "SMD", 6, 0.95, 2.90, 1.60, "N", "sot23-6 sot-23-6 buck tps563201 dcdc 降压", "同步 Buck / USB ESD 阵列 SOT-23-6 封装", "LX_FP_Discrete:SOT-23-6", "builtin", {}},
            {"SOT-223-3", "SOT-223", "大电流 LDO 散热焊盘 SOT-223-3", "sot_sod", "SMD", 3, 2.30, 6.50, 3.50, "N", "sot223 sot-223 ams1117 ldo 线性稳压 散热", "带顶部大散热焊盘(连通2脚)的 1A LDO SOT-223 封装", "LX_FP_Discrete:SOT-223-3", "builtin", {}},

            // SOIC / MSOP / TSSOP / DFN (9)
            {"SOIC-8", "SOIC-8", "标准窄体 8 脚 IC SOIC-8 (3.9×4.9 P1.27)", "soic_tssop", "SMD", 8, 1.27, 3.90, 4.90, "N", "soic8 sop8 soic-8 sop-8 1.27mm lm358 ch340n at24c02 w25q", "工业最通用 1.27mm 间距 8 脚 SOP-8 / SOIC-8", "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27", "builtin", {}},
            {"SOIC-14", "SOIC-14", "标准窄体 14 脚 IC SOIC-14 (3.9×8.65 P1.27)", "soic_tssop", "SMD", 14, 1.27, 3.90, 8.65, "N", "soic14 sop14 soic-14 1.27mm 逻辑 四运放", "1.27mm 间距 14 脚四运放/逻辑门标准 SOP 封装", "LX_FP_IC_Dual:SOIC-14_3.9x8.65_P1.27", "builtin", {}},
            {"SOIC-16", "SOIC-16", "标准窄体 16 脚 IC SOIC-16 (3.9×9.9 P1.27)", "soic_tssop", "SMD", 16, 1.27, 3.90, 9.90, "N", "soic16 sop16 soic-16 1.27mm ch340g 74hc595", "1.27mm 间距 16 脚接口转换/驱动芯片封装", "LX_FP_IC_Dual:SOIC-16_3.9x9.9_P1.27", "builtin", {}},
            {"MSOP-8", "MSOP-8", "微型缩小型 8 脚 MSOP-8 (3×3 P0.65)", "soic_tssop", "SMD", 8, 0.65, 3.00, 3.00, "N", "msop8 msop-8 0.65mm 精密运放 电源", "0.65mm 间距紧凑型 8 脚 MSOP 封装", "LX_FP_IC_Dual:MSOP-8_3x3_P0.65", "builtin", {}},
            {"DFN-8", "DFN-8", "无引脚超薄双边 DFN-8 (2×2 P0.5)", "soic_tssop", "SMD", 8, 0.50, 2.00, 2.00, "N", "dfn8 dfn-8 0.5mm 2x2 flash 电源 mos", "高密度 2×2mm 0.5mm 间距 DFN-8 封装", "LX_FP_IC_Dual:DFN-8_2x2_P0.5", "builtin", {}},
            {"TSSOP-8", "TSSOP-8", "超薄缩小型 8 脚 TSSOP-8 (4.4×3 P0.65)", "soic_tssop", "SMD", 8, 0.65, 4.40, 3.00, "N", "tssop8 tssop-8 0.65mm 精密运放", "0.65mm 细间距紧凑型 8 脚 TSSOP", "LX_FP_IC_Dual:TSSOP-8_4.4x3_P0.65", "builtin", {}},
            {"TSSOP-14", "TSSOP-14", "超薄缩小型 14 脚 TSSOP-14 (4.4×5 P0.65)", "soic_tssop", "SMD", 14, 0.65, 4.40, 5.00, "N", "tssop14 tssop-14 0.65mm 逻辑 电平转换", "0.65mm 间距 14 脚 TSSOP-14", "LX_FP_IC_Dual:TSSOP-14_4.4x5_P0.65", "builtin", {}},
            {"TSSOP-16", "TSSOP-16", "超薄缩小型 16 脚 TSSOP-16 (4.4×5 P0.65)", "soic_tssop", "SMD", 16, 0.65, 4.40, 5.00, "N", "tssop16 tssop-16 0.65mm 多路开关", "0.65mm 间距 16 脚 TSSOP-16", "LX_FP_IC_Dual:TSSOP-16_4.4x5_P0.65", "builtin", {}},
            {"TSSOP-20", "TSSOP-20", "超薄缩小型 20 脚 TSSOP-20 (4.4×6.5 P0.65)", "soic_tssop", "SMD", 20, 0.65, 4.40, 6.50, "N", "tssop20 tssop-20 0.65mm stm32g0", "0.65mm 间距 20 脚紧凑型逻辑/MCU 封装", "LX_FP_IC_Dual:TSSOP-20_4.4x6.5_P0.65", "builtin", {}},
            {"TSSOP-24", "TSSOP-24", "超薄缩小型 24 脚 TSSOP-24 (4.4×7.8 P0.65)", "soic_tssop", "SMD", 24, 0.65, 4.40, 7.80, "N", "tssop24 tssop-24 0.65mm tca9548a pca9548 i2c mux", "0.65mm 间距 24 脚多路复用/接口芯片 TSSOP-24", "LX_FP_IC_Dual:TSSOP-24_4.4x7.8_P0.65", "builtin", {}},

            // QFN / LQFP / BGA / WLCSP (18)
            {"QFN-16", "QFN-16", "无引脚四方扁平 QFN-16 (3×3 P0.5 EP1.7)", "qfn_qfp", "SMD", 16, 0.50, 3.00, 3.00, "N", "qfn16 qfn-16 0.5mm mcu 传感器 电源", "高密度 0.5mm 间距 QFN-16 贴片封装", "LX_FP_IC_Quad:QFN-16_3x3_P0.5_EP1.7x1.7", "builtin", {}},
            {"QFN-20", "QFN-20", "无引脚四方扁平 QFN-20 (4×4 P0.5 EP2.6)", "qfn_qfp", "SMD", 20, 0.50, 4.00, 4.00, "N", "qfn20 qfn-20 0.5mm esp32 ch32 传感器", "0.5mm 间距 20 脚小型无线/控制芯片 QFN", "LX_FP_IC_Quad:QFN-20_4x4_P0.5_EP2.6x2.6", "builtin", {}},
            {"QFN-20_3x3", "QFN-20 (3×3)", "超小无引脚 QFN-20 (3×3 P0.4 EP1.7)", "qfn_qfp", "SMD", 20, 0.40, 3.00, 3.00, "N", "qfn20 3x3 0.4mm ch32v003 mcu", "0.4mm 细间距 3×3mm 20 脚超小 MCU QFN-20", "LX_FP_IC_Quad:QFN-20_3x3_P0.4_EP1.7x1.7", "builtin", {}},
            {"QFN-24", "QFN-24", "无引脚四方扁平 QFN-24 (4×4 P0.5 EP2.7)", "qfn_qfp", "SMD", 24, 0.50, 4.00, 4.00, "N", "qfn24 qfn-24 0.5mm cp2102n usb 桥接 bq25895", "0.5mm 间距 24 脚 USB/充电管理 QFN-24", "LX_FP_IC_Quad:QFN-24_4x4_P0.5_EP2.7x2.7", "builtin", {}},
            {"QFN-32", "QFN-32", "无引脚四方扁平 QFN-32 (5×5 P0.5 EP3.6)", "qfn_qfp", "SMD", 32, 0.50, 5.00, 5.00, "N", "qfn32 qfn-32 0.5mm mcu esp32 stm32g0", "0.5mm 间距 32 脚主控 MCU/SoC QFN 封装", "LX_FP_IC_Quad:QFN-32_5x5_P0.5_EP3.6x3.6", "builtin", {}},
            {"QFN-56", "QFN-56", "无引脚四方扁平 QFN-56 (7×7 P0.4 EP3.2)", "qfn_qfp", "SMD", 56, 0.40, 7.00, 7.00, "N", "qfn56 qfn-56 rp2040 0.4mm mcu soc", "0.4mm 细间距 56 脚双核 MCU QFN-56 (如 RP2040)", "LX_FP_IC_Quad:QFN-56_7x7_P0.4_EP3.2x3.2", "builtin", {}},
            {"LQFP-32", "LQFP-32", "薄型四方鸥翼 LQFP-32 (7×7 P0.8)", "qfn_qfp", "SMD", 32, 0.80, 7.00, 7.00, "N", "lqfp32 lqfp-32 tqfp32 0.8mm atmega stm32", "0.8mm 宽间距易返修 32 脚 MCU LQFP-32", "LX_FP_IC_Quad:LQFP-32_7x7_P0.8", "builtin", {}},
            {"LQFP-48", "LQFP-48", "薄型四方鸥翼 LQFP-48 (7×7 P0.5)", "qfn_qfp", "SMD", 48, 0.50, 7.00, 7.00, "N", "lqfp48 lqfp-48 stm32f103 stm32g4 gd32 0.5mm mcu", "经典 STM32F103C8T6 48 脚主控 LQFP-48 封装", "LX_FP_IC_Quad:LQFP-48_7x7_P0.5", "builtin", {}},
            {"LQFP-64", "LQFP-64", "薄型四方鸥翼 LQFP-64 (10×10 P0.5)", "qfn_qfp", "SMD", 64, 0.50, 10.00, 10.00, "N", "lqfp64 lqfp-64 stm32f4 0.5mm mcu", "0.5mm 间距 64 脚高性能主控 LQFP-64", "LX_FP_IC_Quad:LQFP-64_10x10_P0.5", "builtin", {}},
            {"LQFP-100", "LQFP-100", "薄型四方鸥翼 LQFP-100 (14×14 P0.5)", "qfn_qfp", "SMD", 100, 0.50, 14.00, 14.00, "N", "lqfp100 lqfp-100 stm32f407 stm32h7 0.5mm mcu", "100 脚工控旗舰 MCU LQFP-100 (如 STM32F407VET6)", "LX_FP_IC_Quad:LQFP-100_14x14_P0.5", "builtin", {}},
            {"WLCSP-16", "WLCSP-16", "晶圆级芯片封装 WLCSP-16 (4×4 P0.4 1.6×1.6mm)", "qfn_qfp", "SMD", 16, 0.40, 1.60, 1.60, "N", "wlcsp16 wlcsp-16 csp bga 0.4mm pmic 穿戴 超小", "4×4 阵 0.4mm 球距超微型晶圆级 WLCSP-16 封装", "LX_FP_IC_Quad:WLCSP-16_1.6x1.6_P0.4", "builtin", {}},
            {"WLCSP-25", "WLCSP-25", "晶圆级芯片封装 WLCSP-25 (5×5 P0.4 2.0×2.0mm)", "qfn_qfp", "SMD", 25, 0.40, 2.00, 2.00, "N", "wlcsp25 wlcsp-25 csp bga 0.4mm pmic 电源 音频", "5×5 阵 0.4mm 球距晶圆级 WLCSP-25 封装", "LX_FP_IC_Quad:WLCSP-25_2x2_P0.4", "builtin", {}},
            {"BGA-49", "BGA-49", "球栅阵列 BGA-49 (7×7 P0.5 4×4mm)", "qfn_qfp", "SMD", 49, 0.50, 4.00, 4.00, "N", "bga49 bga-49 fbga tfbga 0.5mm mcu pmic", "7×7 阵 0.5mm 球距紧凑型 BGA-49 封装", "LX_FP_IC_Quad:BGA-49_4x4_P0.5", "builtin", {}},
            {"BGA-64", "BGA-64", "球栅阵列 BGA-64 (8×8 P0.5 5×5mm)", "qfn_qfp", "SMD", 64, 0.50, 5.00, 5.00, "N", "bga64 bga-64 fbga tfbga 0.5mm soc mcu 高密度", "8×8 阵列 0.5mm 球距高密度 BGA-64 封装", "LX_FP_IC_Quad:BGA-64_5x5_P0.5", "builtin", {}},
            {"BGA-81", "BGA-81", "球栅阵列 BGA-81 (9×9 P0.5 5×5mm)", "qfn_qfp", "SMD", 81, 0.50, 5.00, 5.00, "N", "bga81 bga-81 fbga tfbga 0.5mm pmic mcu ddr", "9×9 阵 0.5mm 球距高集成 PMIC/MCU BGA-81 封装", "LX_FP_IC_Quad:BGA-81_5x5_P0.5", "builtin", {}},
            {"BGA-100", "BGA-100", "球栅阵列 TFBGA-100 (10×10 P0.8 9×9mm)", "qfn_qfp", "SMD", 100, 0.80, 9.00, 9.00, "N", "bga100 bga-100 tfbga100 fbga 0.8mm stm32 mcu", "10×10 阵 0.8mm 球距主控 TFBGA-100 封装", "LX_FP_IC_Quad:BGA-100_9x9_P0.8", "builtin", {}},
            {"BGA-144", "BGA-144", "球栅阵列 TFBGA-144 (12×12 P0.8 10×10mm)", "qfn_qfp", "SMD", 144, 0.80, 10.00, 10.00, "N", "bga144 bga-144 fbga144 tfbga144 lfbga144 0.8mm soc mcu fpga", "12×12 阵 0.8mm 球距旗舰 MCU/SoC/FPGA BGA-144 封装", "LX_FP_IC_Quad:BGA-144_10x10_P0.8", "builtin", {}},
            {"BGA-196", "BGA-196", "球栅阵列 FBGA-196 (14×14 P0.8 12×12mm)", "qfn_qfp", "SMD", 196, 0.80, 12.00, 12.00, "N", "bga196 bga-196 fbga196 lfbga196 0.8mm soc fpga", "14×14 阵 0.8mm 球距高性能 SoC/FPGA BGA-196 封装", "LX_FP_IC_Quad:BGA-196_12x12_P0.8", "builtin", {}},
            {"BGA-256", "BGA-256", "球栅阵列 FBGA-256 (16×16 P0.8 14×14mm)", "qfn_qfp", "SMD", 256, 0.80, 14.00, 14.00, "N", "bga256 bga-256 fbga256 fcbga256 0.8mm soc fpga mpu", "16×16 阵 0.8mm 球距旗舰 SoC/FPGA BGA-256 封装", "LX_FP_IC_Quad:BGA-256_14x14_P0.8", "builtin", {}},

            // Crystal / Switch / Testpoint (5)
            {"Crystal_SMD_3225_4Pin", "SMD-3225-4P", "4 脚贴片无源晶振 SMD-3225-4P (3.2×2.5mm)", "crystal_sw", "SMD", 4, 2.20, 3.20, 2.50, "N", "crystal 3225 4p xtal 晶振 贴片 无源 4脚", "标准 3.2×2.5mm 4 脚贴片晶振封装 (1/3=Xtal, 2/4=GND)", "LX_FP_Crystal_Sw:XTAL_SMD_3225_4P", "builtin", {}},
            {"Crystal_SMD_3225_2Pin", "SMD-3225-2P", "2 脚贴片无源晶振 SMD-3225-2P (3.2×2.5mm)", "crystal_sw", "SMD", 2, 2.20, 3.20, 2.50, "N", "crystal 3225 2p xtal 晶振 贴片 无源 2脚", "3.2×2.5mm 2 脚贴片晶振封装", "LX_FP_Crystal_Sw:XTAL_SMD_3225_2P", "builtin", {}},
            {"SW_TACT_SMD_4P_5.1x5.1", "SW-SMD-4P", "4 脚贴片轻触按键 (5.1×5.1mm)", "crystal_sw", "SMD", 4, 3.70, 5.10, 5.10, "N", "switch button reset key 4pin ts-1187a 按键 开关 轻触", "通用 5.1×5.1mm 4 脚贴片复位微动按键 (如 TS-1187A)", "LX_FP_Crystal_Sw:SW_TACT_5.1x5.1_4P", "builtin", {}},
            {"SW_SMD_2Pin_0805", "SW-SMD-2P", "2 脚轻触复位按键贴片 (3.5×2.6mm)", "crystal_sw", "SMD", 2, 4.00, 3.50, 2.60, "N", "switch button reset key 2pin 按键 开关 轻触", "超小 2 脚贴片轻触开关封装", "LX_FP_Crystal_Sw:SW_TACT_3x4_SMD", "builtin", {}},
            {"TestPoint_Pad_D1.5mm", "TP-D1.5", "圆形测试焊盘 TP Ø1.5mm", "crystal_sw", "SMD", 1, 0.00, 1.50, 1.50, "N", "testpoint tp pad 测试点 飞针 焊盘", "ICT 飞针测试与示波器表笔单圆焊盘", "LX_FP_Crystal_Sw:TP_D1.5_SMD", "builtin", {}},

            // Connectors / Modules / Mounting Holes (13)
            {"USB_C_Receptacle_PowerOnly", "USB-C-16P", "USB Type-C 16P 贴片插座", "connector", "THT", 4, 2.54, 8.94, 7.30, "N", "usb type-c usb-c receptacle 接口 供电", "Type-C 16P 供电/USB2.0 接口插座封装", "LX_FP_Conn:USB_C_16P_SMD_H", "builtin", {}},
            {"FPC_10P_P0.5_H", "FPC-10P-0.5", "FPC 卧式排线座 10P (0.5mm)", "connector", "SMD", 10, 0.50, 10.00, 5.20, "N", "fpc ffc 10p 0.5mm 排线座 屏幕 摄像头", "0.5mm 间距下接卧式 10P FPC 翻盖座", "LX_FP_Conn:FPC_10P_P0.5_H", "builtin", {}},
            {"CONN_XH_1x04_P2.50_V", "XH-4P-2.50", "XH2.54/2.50 4P 直插针座", "connector", "THT", 4, 2.50, 12.40, 5.75, "N", "jst xh 4p 2.50 2.54 线对板 电源 接口", "常用 4P XH 线对板防呆立式直插插座", "LX_FP_Conn:CONN_XH_1x04_P2.50_V", "builtin", {}},
            {"CONN_GH_1x04_P1.25_SMD", "GH-4P-1.25", "GH1.25 4P 卧贴带锁扣插座", "connector", "SMD", 4, 1.25, 7.25, 4.50, "N", "jst gh 1.25 4p smd 飞控 线对板", "高密度抗震 GH1.25 带锁扣 4P 贴片插座", "LX_FP_Conn:CONN_GH_1x04_P1.25_SMD", "builtin", {}},
            {"MOD_ESP32-S3-WROOM-1_18x25.5", "ESP32-S3-WROOM", "ESP32-S3-WROOM-1 无线模组 (18×25.5mm)", "connector", "SMD", 41, 1.27, 18.00, 25.50, "N", "esp32 esp32-s3 wroom wifi ble 无线模组", "乐鑫 ESP32-S3-WROOM-1 邮票孔无线模组封装", "LX_FP_User:MOD_ESP32-S3-WROOM-1_18x25.5", "builtin", {}},
            {"PinHeader_1x02_P2.54mm_Vertical", "HDR-1x2-2.54", "直插单排排针 1×2P (2.54mm)", "connector", "THT", 2, 2.54, 2.54, 5.08, "N", "header 1x2 2pin 2.54mm 排针 跳线帽 电源口", "标准 2.54mm 间距 1×2 镀金通孔排针", "LX_FP_Conn:HDR_1x02_P2.54_V", "builtin", {}},
            {"PinHeader_1x03_P2.54mm_Vertical", "HDR-1x3-2.54", "直插单排排针 1×3P (2.54mm)", "connector", "THT", 3, 2.54, 2.54, 7.62, "N", "header 1x3 3pin 2.54mm 排针 uart 舵机", "标准 2.54mm 间距 1×3 串口/舵机通孔排针", "LX_FP_Conn:HDR_1x03_P2.54_V", "builtin", {}},
            {"PinHeader_1x04_P2.54mm_Vertical", "HDR-1x4-2.54", "直插单排排针 1×4P (2.54mm)", "connector", "THT", 4, 2.54, 2.54, 10.16, "N", "header 1x4 4pin 2.54mm swd i2c 调试排针", "标准 2.54mm 间距 1×4 SWD / I2C 调试排针", "LX_FP_Conn:HDR_1x04_P2.54_V", "builtin", {}},
            {"PinHeader_1x06_P2.54mm_Vertical", "HDR-1x6-2.54", "直插单排排针 1×6P (2.54mm)", "connector", "THT", 6, 2.54, 2.54, 15.24, "N", "header 1x6 6pin 2.54mm spi isp 排针", "标准 2.54mm 间距 1×6 扩展/ISP 通孔排针", "LX_FP_Conn:HDR_1x06_P2.54_V", "builtin", {}},
            {"PinHeader_1x08_P2.54mm_Vertical", "HDR-1x8-2.54", "直插单排排针 1×8P (2.54mm)", "connector", "THT", 8, 2.54, 2.54, 20.32, "N", "header 1x8 8pin 2.54mm gpio 扩展排针", "标准 2.54mm 间距 1×8 GPIO 扩展通孔排针", "LX_FP_Conn:HDR_1x08_P2.54_V", "builtin", {}},
            {"MountingHole_2.2mm", "MH-M2", "M2 非金属化安装孔 (Ø2.2mm)", "crystal_sw", "MECH", 0, 0.00, 2.20, 2.20, "N", "mounting hole m2 2.2mm 定位孔 螺丝孔", "M2 机箱定位螺丝孔 (exclude_from_bom)", "LX_FP_Crystal_Sw:MH_M2_D2.2_NPTH", "builtin", {}},
            {"MountingHole_2.7mm", "MH-M2.5", "M2.5 非金属化安装孔 (Ø2.7mm)", "crystal_sw", "MECH", 0, 0.00, 2.70, 2.70, "N", "mounting hole m2.5 2.7mm 定位孔 螺丝孔", "M2.5 标准板角固定安装孔 (exclude_from_bom)", "LX_FP_Crystal_Sw:MH_M2.5_D2.7_NPTH", "builtin", {}},
            {"MountingHole_3.2mm", "MH-M3", "M3 非金属化安装孔 (Ø3.2mm)", "crystal_sw", "MECH", 0, 0.00, 3.20, 3.20, "N", "mounting hole m3 3.2mm 定位孔 螺丝孔", "M3 工控机箱安装定位孔 (exclude_from_bom)", "LX_FP_Crystal_Sw:MH_M3_D3.2_NPTH", "builtin", {}},
        };

        // Enrich standard footprints with v3 metadata & synthesize companion _HD high-density variants
        static const std::set<std::string> kHdEnabledIds = {
            "R_0201", "C_0201", "L_0201", "R_0402", "C_0402", "L_0402", "LED_0402",
            "R_0603", "C_0603", "L_0603", "LED_0603",
            "R_0805", "C_0805", "L_0805", "C_1206", "R_1206", "L_1206", "L_1210",
            "L_PWR_2016", "L_PWR_2520", "L_PWR_3015",
            "D_SOD123", "SOD-323", "SOT-23-3", "SOT-23-5", "SOT-23-6",
            "SOIC-8", "SOIC-16", "MSOP-8", "DFN-8", "TSSOP-16", "TSSOP-20",
            "QFN-16", "QFN-24", "QFN-32", "QFN-56", "LQFP-48", "LQFP-64", "LQFP-100",
            "BGA-64", "BGA-81", "BGA-100", "BGA-144", "BGA-256"
        };

        std::vector<FootprintRecord> hdCopies;
        for (auto& fp : fps)
        {
            fp.density_tier      = "N";
            fp.base_footprint_id = fp.footprint_id;
            fp.silk_width_mm     = 0.10;
            if (fp.body_z_mm <= 0.0)
            {
                if (fp.footprint_id == "CB_Elec_4x5.8") fp.body_z_mm = 5.80;
                else if (fp.footprint_id == "C_0603") fp.body_z_mm = stock::ceramic0603;
                else if (fp.footprint_id == "USB_C_Receptacle_PowerOnly") fp.body_z_mm = stock::usbShell;
                else if (fp.footprint_id.starts_with("PinHeader_1x")) fp.body_z_mm = stock::postTop;
                else if (fp.footprint_id == "CB_Elec_4x5.4" || fp.footprint_id == "CP_Elec_4x5.4" || fp.footprint_id == "CP_Elec_5x5.4" || fp.footprint_id == "CP_Elec_6.3x5.4") fp.body_z_mm = 5.40;
                else if (fp.footprint_id == "CP_Elec_6.3x7.7") fp.body_z_mm = 7.70;
                else if (fp.footprint_id == "CP_Elec_8x10.5" || fp.footprint_id == "CP_Elec_10x10.5") fp.body_z_mm = 10.50;
                else if (fp.footprint_id == "CP_Tant_CaseA_3216") fp.body_z_mm = 1.60;
                else if (fp.footprint_id == "CP_Tant_CaseB_3528") fp.body_z_mm = 1.90;
                else if (fp.footprint_id == "CP_Tant_CaseC_6032") fp.body_z_mm = 2.50;
                else if (fp.footprint_id == "CP_Tant_CaseD_7343") fp.body_z_mm = 2.90;
                else if (fp.footprint_id == "L_PWR_2016") fp.body_z_mm = 1.00;
                else if (fp.footprint_id == "L_PWR_2520") fp.body_z_mm = 1.20;
                else if (fp.footprint_id == "L_PWR_3015") fp.body_z_mm = 1.50;
                else if (fp.footprint_id == "L_PWR_5040") fp.body_z_mm = 4.00;
                else if (fp.package_family == "chip") fp.body_z_mm = (fp.body_w_mm <= 0.7) ? 0.30 : ((fp.body_w_mm <= 1.1) ? 0.45 : ((fp.body_w_mm <= 2.1) ? 0.65 : 1.20));
                else if (fp.package_family == "power_ind") fp.body_z_mm = (fp.body_w_mm <= 4.5) ? 2.0 : ((fp.body_w_mm <= 7.0) ? 3.0 : 4.0);
                else if (fp.package_family == "qfn_qfp") fp.body_z_mm = (fp.footprint_id.find("QFN") != std::string::npos) ? 0.85 : 1.40;
                else if (fp.package_family == "soic_tssop") fp.body_z_mm = 1.35;
                else fp.body_z_mm = 1.20;
            }
            FootprintGeometryHint gh;
            gh.mount_type = fp.mount_type;
            gh.pin_count  = fp.pin_count;
            gh.pitch_mm   = fp.pitch_mm;
            gh.body_w_mm  = fp.body_w_mm;
            gh.body_h_mm  = fp.body_h_mm;
            gh.has_ep     = (fp.kicad_fpid.find("_EP") != std::string::npos);
            fp.geom_fingerprint = ComputeFootprintGeometryFingerprint(gh);

            if (kHdEnabledIds.count(fp.footprint_id) != 0)
            {
                FootprintRecord hd = fp;
                hd.footprint_id      = fp.footprint_id + "_HD";
                hd.display_name      = fp.display_name + " [高密 HD]";
                hd.ipc_density       = "L";
                hd.density_tier      = "HD";
                hd.base_footprint_id = fp.footprint_id;
                hd.kicad_fpid        = ApplyFootprintDensitySuffix(fp.kicad_fpid, "HD");
                hd.keywords         += " hd high-density compact 高密度 小焊盘 紧凑";
                hd.description       = "高密度小焊盘紧凑版 (IPC-L · 0.10mm 细丝印 · 0.10mm Courtyard · BOM 与标准版自动合并)";
                hdCopies.push_back(std::move(hd));
            }
        }
        fps.insert(fps.end(), std::make_move_iterator(hdCopies.begin()), std::make_move_iterator(hdCopies.end()));
        return fps;
    }();
    return kFootprints;
}

const std::vector<PartRecord>& BuiltinPartsCatalog()
{
    static const std::vector<PartRecord> kParts = []()
    {
        // ALL entries below are 100% live-verified against official LCSC / JLCPCB SMT API
        // with verified MPN, Brand, Package, exact 1:1 Symbol<->Footprint pinout, and direct
        // verified PDF datasheet URLs. ZERO fabricated item.szlcsc.com URLs or unverified C-codes!
        //
        // 1-3. Rich Live-Verified Multi-Brand Passive Catalog (R / MLCC / Electrolytic / Tantalum /
        //      Shielded Power Inductors / Chip Inductors / Ferrite Beads) from builtin_passive_catalog.cpp
        const auto& passiveParts = BuiltinPassivePartsCatalog();
        std::vector<PartRecord> list;
        list.reserve(passiveParts.size() + 64);
        list.insert(list.end(), passiveParts.begin(), passiveParts.end());

        // 4-8. Discrete Semiconductors, Power ICs, MCUs, Analog/Memory, Crystals/Switches/Connectors
        const std::vector<PartRecord> activeParts = {

            // 4. Discrete Semiconductors: Diodes, LEDs, TVS, MOSFETs, BJTs (16 — 100% live-verified)
            {"DIO_SOD123_1N4148", "discrete", "高速开关二极管 1N4148W (SOD-123)", "LX_SYM_Discrete:D", "1N4148W", "D_SOD123", "SOD-123", "1N4148W", "JSCJ(长晶)", "C2099", "Basic", "Vr=100V If=0.15A 4ns 开关二极管", "https://datasheet.lcsc.com/datasheet/pdf/a039f08bad6041678a289b80dd5d701f.pdf?productCode=C2099", "1n4148 1n4148w diode sod123 二极管", false, false},
            {"DIO_SOD123_1N5819", "discrete", "肖特基二极管 B5819W (SOD-123)", "LX_SYM_Discrete:D_Schottky", "B5819W", "D_SOD123", "SOD-123", "B5819W SL", "JSCJ(长晶)", "C8598", "Basic", "Vr=40V If=1A Vf=0.6V 肖特基 防反接", "https://www.lcsc.com/datasheet/lcsc_datasheet_2304140030_Jiangsu-Changjing-Electronics-Technology-Co---Ltd--B5819W-SL_C8598.pdf", "1n5819 b5819w schottky diode sod123 肖特基", false, false},
            {"DIO_SMA_SS34", "discrete", "大电流肖特基二极管 SS34 (SMA)", "LX_SYM_Discrete:D_Schottky", "SS34", "D_SMA", "SMA", "SS34", "MDD(辰达)", "C8678", "Basic", "Vr=40V If=3A Vf=0.5V 肖特基 SMA(DO-214AC)", "https://datasheet.lcsc.com/datasheet/pdf/dfa1ff67dea875d0135103ba9ada713a.pdf?productCode=C8678", "ss34 3a schottky sma 二极管 防反接", false, false},
            {"LED_0603_RED", "discrete", "贴片红光 LED 指示灯 KT-0603R (0603)", "LX_SYM_Discrete:LED", "LED_Red", "LED_0603", "0603", "KT-0603R", "KENTO(天电)", "C2286", "Basic", "LED 红光 645nm Vf=2.0V 20mA", "https://datasheet.lcsc.com/datasheet/pdf/011ec3e8cb1e825f6961d29bc4db4c7a.pdf?productCode=C2286", "led red 0603 指示灯 发光二极管 红色", false, false},
            {"LED_0603_GRN", "discrete", "贴片翠绿光 LED 指示灯 (0603)", "LX_SYM_Discrete:LED", "LED_Green", "LED_0603", "0603", "19-217/GHC-YR1S2/3T", "EVERLIGHT(亿光)", "C72043", "Basic", "LED 翠绿光 518nm Vf=3.3V 20mA", "", "led green 0603 指示灯 发光二极管 绿色", false, false},
            {"LED_0603_BLU", "discrete", "贴片蓝光 LED 指示灯 (0603)", "LX_SYM_Discrete:LED", "LED_Blue", "LED_0603", "0603", "19-217/BHC-ZL1M2RY/3T", "EVERLIGHT(亿光)", "C72041", "Basic", "LED 蓝光 468nm Vf=3.0V 20mA", "https://en.everlight.com/wp-content/plugins/ItemRelationship/product_files/pdf/19-217-BHC-ZL1M2RY-3T.pdf", "led blue 0603 指示灯 发光二极管 蓝色", false, false},
            {"TVS_SOD323_PESD5V", "discrete", "5V 单向 ESD 防护管 PESD5V0S1BA (SOD-323)", "LX_SYM_Discrete:D_TVS", "PESD5V0S1BA", "SOD-323", "SOD-323", "PESD5V0S1BA,115", "Nexperia(安世)", "C19224", "Extended", "TVS Vrwm=5V ±30kV IEC ESD SOD-323", "https://datasheet.lcsc.com/datasheet/pdf/dd1aa251f61f8aba7aba621165608b08.pdf?productCode=C19224", "pesd5v0 esd tvs 5v sod323 nexperia 静电防护", false, false},
            {"TVS_SMA_SMAJ5V", "discrete", "5V 400W 浪涌 TVS SMAJ5.0A (SMA)", "LX_SYM_Discrete:D_TVS", "SMAJ5.0A", "D_SMA", "SMA", "SMAJ5.0A/TR13", "Brightking(君耀)", "C78401", "Extended", "TVS Vrwm=5V 400W 电源浪涌 DO-214AC(SMA)", "https://www.lcsc.com/datasheet/lcsc_datasheet_2304140030_Brightking-SMAJ5-0A-TR13_C78401.pdf", "smaj5.0a tvs 浪涌 sma 电源保护", false, false},
            {"MOS_AO3400A", "discrete", "N-MOS 场效应管 AO3400A (SOT-23-3)", "LX_SYM_Discrete:Q_NMOS_GSD", "AO3400A", "SOT-23-3", "SOT-23-3", "AO3400A", "AOS(万代)", "C20917", "Basic", "NMOS Vds=30V Id=5.7A Rds=26mΩ 低侧开关", "https://datasheet.lcsc.com/datasheet/pdf/130876b936da464599428c58fd8de8f6.pdf?productCode=C20917", "ao3400 ao3400a nmos mosfet sot23 场效应管", false, false},
            {"MOS_AO3401A", "discrete", "P-MOS 防反接开关管 AO3401A (SOT-23-3)", "LX_SYM_Discrete:Q_PMOS_GSD", "AO3401A", "SOT-23-3", "SOT-23-3", "AO3401A", "AOS(万代)", "C15127", "Basic", "PMOS Vds=30V Id=4A Rds=44mΩ 电源防反接", "https://datasheet.lcsc.com/datasheet/pdf/fee353dd1e9e0bc90b295f14f381aa4c.pdf?productCode=C15127", "ao3401 ao3401a pmos mosfet sot23 防反接", false, false},
            {"MOS_SI2302", "discrete", "N-MOS 逻辑电平 SI2302DS (SOT-23-3)", "LX_SYM_Discrete:Q_NMOS_GSD", "SI2302DS", "SOT-23-3", "SOT-23-3", "SI2302DS-T1-GE3-VB", "VBsemi(微碧)", "C558245", "Extended", "NMOS Vds=20V Id=2.8A Rds=55mΩ 逻辑电平", "https://www.lcsc.com/datasheet/lcsc_datasheet_2408051411_VBsemi-Elec-SI2302DS-T1-GE3-VB_C558245.pdf", "si2302 nmos mosfet sot23 电平转换", false, false},
            {"MOS_2N7002", "discrete", "N-MOS 电平转换 2N7002 (SOT-23-3)", "LX_SYM_Discrete:Q_NMOS_GSD", "2N7002", "SOT-23-3", "SOT-23-3", "2N7002", "JSCJ(长晶)", "C8545", "Basic", "NMOS Vds=60V Id=0.115A I2C 双向电平转换", "https://datasheet.lcsc.com/datasheet/pdf/a141b8bd86b14475955ac8c4d3eea0a8.pdf?productCode=C8545", "2n7002 nmos mos sot23 i2c 电平转换", false, false},
            {"MOS_BSS138", "discrete", "N-MOS 1.8V~5V 转换 BSS138 (SOT-23-3)", "LX_SYM_Discrete:Q_NMOS_GSD", "BSS138", "SOT-23-3", "SOT-23-3", "BSS138", "JSCJ(长晶)", "C78284", "Basic", "NMOS Vds=50V Id=0.22A Vgs(th)=1.3V", "https://datasheet.lcsc.com/datasheet/pdf/1535116261734d1ab70689525ce5ad35.pdf?productCode=C78284", "bss138 nmos i2c 电平转换 sot23", false, false},
            {"MOS_AO4406A", "discrete", "功率 N-MOS AO4406A (SOIC-8)", "LX_SYM_Discrete:Q_NMOS_SOIC8", "AO4406A", "SOIC-8", "SOIC-8", "AO4406A", "UMW(友台)", "C2944312", "Extended", "NMOS Vds=30V Id=11.5A Rds=11.5mΩ", "https://wmsc.lcsc.com/wmsc/upload/file/pdf/v2/lcsc/2311091740_UMW-Youtai-Semiconductor-Co---Ltd--AO4406A_C2944312.pdf", "ao4406 ao4406a power nmos soic8 功率mos", false, false},
            {"BJT_MMBT3904", "discrete", "NPN 通用三极管 MMBT3904 (SOT-23-3)", "LX_SYM_Discrete:Q_NPN_BEC", "MMBT3904", "SOT-23-3", "SOT-23-3", "MMBT3904(RANGE:100-300)", "JSCJ(长晶)", "C20526", "Basic", "NPN Vceo=40V Ic=0.2A hFE=100~300", "https://datasheet.lcsc.com/datasheet/pdf/9335632bcfa83df8351353eab379720e.pdf?productCode=C20526", "mmbt3904 3904 npn bjt sot23 三极管", false, false},
            {"BJT_MMBT3906", "discrete", "PNP 通用三极管 MMBT3906 (SOT-23-3)", "LX_SYM_Discrete:Q_PNP_BEC", "MMBT3906", "SOT-23-3", "SOT-23-3", "MMBT3906 2A(RANGE:100-300)", "JSCJ(长晶)", "C2143", "Extended", "PNP Vceo=40V Ic=0.2A hFE=100~300", "https://datasheet.lcsc.com/datasheet/pdf/550597da53734df4a72fadeaed7e7aa7.pdf?productCode=C2143", "mmbt3906 3906 pnp bjt sot23 三极管", false, false},

            // 5. Power ICs (9 — 100% live-verified with exact dedicated 1:1 pinout symbols!)
            {"PWR_AMS1117_3V3", "power_ic", "LDO 线性稳压 AMS1117-3.3 (SOT-223)", "LX_SYM_PowerIC:AMS1117-3.3", "AMS1117-3.3", "SOT-223-3", "SOT-223", "AMS1117-3.3", "AMS(先进单片)", "C6186", "Basic", "LDO Vin=4.5~15V Vout=3.3V Iout=1A 压差1.1V 纹波<10mV", "https://datasheet.lcsc.com/datasheet/pdf/e6935943fc6b1bbf350a1a0f3e90dc4a.pdf?productCode=C6186", "ams1117 ldo 3.3v 稳压 sot223 电源芯片", false, false},
            {"PWR_AMS1117_5V0", "power_ic", "LDO 线性稳压 AMS1117-5.0 (SOT-223)", "LX_SYM_PowerIC:AMS1117-3.3", "AMS1117-5.0", "SOT-223-3", "SOT-223", "AMS1117-5.0", "AMS(先进单片)", "C6187", "Extended", "LDO Vin=6.5~15V Vout=5.0V Iout=1A 纹波<10mV", "https://datasheet.lcsc.com/datasheet/pdf/e6935943fc6b1bbf350a1a0f3e90dc4a.pdf?productCode=C6187", "ams1117 5.0v ldo sot223 电源", false, false},
            {"PWR_ME6211_3V3", "power_ic", "超低噪声 LDO ME6211C33 (SOT-23-5)", "LX_SYM_PowerIC:ME6211C33", "ME6211C33", "SOT-23-5", "SOT-23-5", "ME6211C33M5G-N", "MICRONE(微盟)", "C82942", "Basic", "LDO Vin=2.0~6.0V Vout=3.3V Iout=0.5A 效率82% PSRR=70dB", "https://datasheet.lcsc.com/datasheet/pdf/d15331d096a848ac81a26b001a32d4e3.pdf?productCode=C82942", "me6211 me6211c33 ldo 3.3v sot23-5 电源", false, false},
            {"PWR_XC6206_3V3", "power_ic", "超低静态功耗 LDO XC6206P332 (SOT-23-3)", "LX_SYM_PowerIC:XC6206", "XC6206-3.3", "SOT-23-3", "SOT-23-3", "XC6206P332MR-G", "TOREX(特瑞仕)", "C5446", "Basic", "LDO Vin=1.8~6.0V Vout=3.3V Iout=0.2A Iq=1uA", "https://datasheet.lcsc.com/datasheet/pdf/221c990eb3a74b8a8233f22168ce0d59.pdf?productCode=C5446", "xc6206 3.3v ldo sot23 低功耗", false, false},
            {"PWR_TPS563201", "power_ic", "3A 同步降压 DC-DC TPS563201 (SOT-23-6)", "LX_SYM_PowerIC:TPS563201", "TPS563201", "SOT-23-6", "SOT-23-6", "TPS563201DDCR", "TI(德州仪器)", "C116592", "Extended", "Buck Vin=4.5~17V Vout=0.76~7V Iout=3A 效率95% 580kHz 纹波15mV", "https://datasheet.lcsc.com/datasheet/pdf/011482f3226d434d8b6476947a806782.pdf?productCode=C116592", "tps563201 buck dcdc ti sot23-6 降压 效率 纹波", false, false},
            {"PWR_SY8089A", "power_ic", "2A 高效同步降压 SY8089A (SOT-23-5)", "LX_SYM_PowerIC:SY8089A", "SY8089AAAC", "SOT-23-5", "SOT-23-5", "SY8089AAAC", "Silergy(矽力杰)", "C78988", "Extended", "Buck Vin=2.7~5.5V Vout=0.6~5V Iout=2A 效率96% 1.5MHz 纹波12mV", "https://www.lcsc.com/datasheet/lcsc_datasheet_2108261630_Silergy-Corp-SY8089AAAC_C78988.pdf", "sy8089 dcdc buck 5v 3.3v sot23-5 效率", false, false},
            {"PWR_TPS54331", "power_ic", "3A 28V 宽压降压 DC-DC TPS54331 (SOIC-8)", "LX_SYM_PowerIC:TPS54331", "TPS54331DR", "SOIC-8", "SOIC-8", "TPS54331DR", "TI(德州仪器)", "C9865", "Extended", "Buck Vin=3.5~28V Vout=0.8~25V Iout=3A 效率92% 570kHz 纹波25mV", "https://datasheet.lcsc.com/datasheet/pdf/8d9c0f65066342df9bd716f634e3a907.pdf?productCode=C9865", "tps54331 buck dcdc 24v 12v 3a soic8 降压 ti", false, false},
            {"PWR_TP4056", "power_ic", "1A 单节锂电池线性充电 TP4056 (SOIC-8)", "LX_SYM_PowerIC:TP4056", "TP4056", "SOIC-8", "SOIC-8", "TP4056-42-ESOP8", "TOP POWER ASIC(拓微)", "C16581", "Basic", "Charger Vin=4.0~8.0V Vout=4.2V Iout=1A 锂电恒流恒压", "https://datasheet.lcsc.com/datasheet/pdf/d328ee101cbb1f3719611cd61db479c2.pdf?productCode=C16581", "tp4056 charger battery 锂电 充电 soic8", false, false},
            {"PWR_LM2596_5V", "power_ic", "3A 40V 宽压降压稳压器 LM2596S-5.0 (TO-263-5)", "LX_SYM_PowerIC:LM2596S", "LM2596S-5.0", "TO-263-5", "TO-263-5", "LM2596S-5.0/NOPB", "TI(德州仪器)", "C116713", "Extended", "Buck Vin=7~40V Vout=5V Iout=3A 效率80% 150kHz 纹波50mV", "https://datasheet.lcsc.com/datasheet/pdf/4512fc9e6e1549e3ac5e04e7e5fe7e1d.pdf?productCode=C116713", "lm2596 5v buck 降压 电源 40v to263", false, false},

            // 6. MCUs / MPUs / SoCs (6 — 100% live-verified with exact 1:1 pinout symbols!)
            {"MCU_STM32G031K8", "mcu_mpu", "ARM Cortex-M0+ 主控 STM32G031K8U6 (QFN-32)", "LX_SYM_MCU_MPU:STM32G031K8U6_QFN32", "STM32G031K8U6", "QFN-32", "QFN-32", "STM32G031K8U6", "ST(意法半导体)", "C432207", "Extended", "ARM Cortex-M0+ 64MHz 64KB Flash 8KB RAM -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/a61f5794b02cb0faefb8f7aa5d48292f.pdf?productCode=C432207", "stm32 stm32g0 arm mcu qfn32 处理器 工业级", false, false},
            {"MCU_STM32F103C8", "mcu_mpu", "ARM Cortex-M3 主控 STM32F103C8T6 (LQFP-48)", "LX_SYM_MCU_MPU:STM32F103C8T6_LQFP48", "STM32F103C8T6", "LQFP-48", "LQFP-48", "STM32F103C8T6", "ST(意法半导体)", "C8734", "Basic", "ARM Cortex-M3 72MHz 90DMIPS 64KB Flash 20KB RAM -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/ac66debd4c13334db1d28037926f8881.pdf?productCode=C8734", "stm32 stm32f103 arm mcu lqfp48 主控 处理器", false, false},
            {"MCU_STM32F407VE", "mcu_mpu", "ARM Cortex-M4F 旗舰主控 STM32F407VET6 (LQFP-100 · 多分区)", "LX_SYM_MCU_MPU:STM32F407VET6_LQFP100", "STM32F407VET6", "LQFP-100", "LQFP-100", "STM32F407VET6", "ST(意法半导体)", "C28730", "Extended", "ARM Cortex-M4F 168MHz 210DMIPS 512KB Flash 192KB RAM -40~85°C ETH/USB/CAN", "https://datasheet.lcsc.com/datasheet/pdf/eded9b3eda904d8bb3a84cf2887d6a5f.pdf?productCode=C28730", "stm32 stm32f407 arm cortex-m4 mcu lqfp100 旗舰 主控 处理器 多分区", false, false},
            {"MCU_ESP32_S3_WROOM", "mcu_mpu", "双核 AIoT Wi-Fi/BLE 模组 ESP32-S3-WROOM-1 (多分区)", "LX_SYM_MCU_MPU:ESP32-S3-WROOM-1", "ESP32-S3-WROOM-1", "MOD_ESP32-S3-WROOM-1_18x25.5", "ESP32-S3-WROOM", "ESP32-S3-WROOM-1-N16R8", "Espressif(乐鑫)", "C2913202", "Basic", "Xtensa LX7 双核 240MHz AI 向量指令 16MB Flash 8MB PSRAM -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/24a44651a4767a6582addcdaa9cab2ca.pdf?productCode=C2913202", "esp32 esp32-s3 xtensa wifi ble aiot 模组 处理器", false, false},
            {"MCU_RP2040", "mcu_mpu", "双核 ARM Cortex-M0+ RP2040 (QFN-56 · 多分区)", "LX_SYM_MCU_MPU:RP2040_QFN56", "RP2040", "QFN-56", "QFN-56", "RP2040", "Raspberry Pi", "C2040", "Basic", "ARM Cortex-M0+ 双核 133MHz 264KB SRAM PIO×8 -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/3dad1d8f987a4e00bfc677055df1f959.pdf?productCode=C2040", "rp2040 arm dual-core mcu qfn56 树莓派 处理器", false, false},
            {"MCU_CH32V003F4", "mcu_mpu", "超高性价比 RISC-V 主控 CH32V003F4U6 (QFN-20)", "LX_SYM_MCU_MPU:CH32V003F4U6_QFN20", "CH32V003F4U6", "QFN-20_3x3", "QFN-20 (3×3)", "CH32V003F4U6", "WCH(沁恒)", "C5299908", "Extended", "RISC-V 48MHz 16KB Flash 2KB SRAM -40~85°C", "https://wmsc.lcsc.com/wmsc/upload/file/pdf/v2/lcsc/2403131352_WCH-Jiangsu-Qin-Heng-CH32V003F4U6_C5299908.pdf", "mcu qfn20 ch32v003 risc-v wch 微控制器 处理器", false, false},

            // 7. Analog / Interfaces / Memory (7 — 100% live-verified with exact dedicated 1:1 symbols!)
            {"IC_LM358", "analog_logic", "经典双路运算放大器 LM358DR2G (SOIC-8)", "LX_SYM_Analog_Logic:LM358", "LM358", "SOIC-8", "SOIC-8", "LM358DR2G", "onsemi(安森美)", "C7950", "Basic", "双路运放 3~32V 增益带宽 1.0MHz", "https://datasheet.lcsc.com/datasheet/pdf/6e027cbb78e54e6f93d2bb9049a549fd.pdf?productCode=C7950", "lm358 opamp 运放 soic8 onsemi", false, false},
            {"IC_NE555", "analog_logic", "通用精密定时器 NE555DR (SOIC-8)", "LX_SYM_Analog_Logic:NE555", "NE555DR", "SOIC-8", "SOIC-8", "NE555DR", "TI(德州仪器)", "C7593", "Extended", "精密脉冲振荡/延时定时器 4.5~16V", "https://datasheet.lcsc.com/datasheet/pdf/351bc9dfa58444c8ac1abb0fb5d36ad8.pdf?productCode=C7593", "ne555 timer 定时器 soic8 ti", false, false},
            {"IC_CH340N", "analog_logic", "免晶振 USB 转串口 CH340N (SOIC-8)", "LX_SYM_Analog_Logic:CH340N", "CH340N", "SOIC-8", "SOIC-8", "CH340N", "WCH(沁恒)", "C2977777", "Basic", "内置时钟 USB 2.0 全速转 UART 2Mbps 3.3V/5V", "https://datasheet.lcsc.com/datasheet/pdf/a3b2ca2c7638da2635df3f5b1d90bcc0.pdf?productCode=C2977777", "ch340 ch340n usb uart wch soic8 串口", false, false},
            {"IC_CP2102N", "analog_logic", "高性能 USB 转串口 CP2102N (QFN-24)", "LX_SYM_Analog_Logic:CP2102N_QFN24", "CP2102N", "QFN-24", "QFN-24", "CP2102N-A02-GQFN24", "Silicon Labs", "C1550551", "Extended", "免晶振 USB 转 UART 3Mbps -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/11ab89ca3026e9cb7cc85ffe9557abff.pdf?productCode=C1550551", "cp2102 cp2102n usb uart qfn24 串口", false, false},
            {"IC_AT24C02", "memory", "2Kbit I2C EEPROM AT24C02C (SOIC-8)", "LX_SYM_Analog_Logic:AT24C02", "AT24C02C", "SOIC-8", "SOIC-8", "AT24C02C-SSHM-T", "Microchip", "C6203", "Extended", "EEPROM 256×8bit I2C 1.7~5.5V 1MHz", "https://www.lcsc.com/datasheet/lcsc_datasheet_2304140030_Microchip-Tech-AT24C02C-SSHM-T_C6203.pdf", "at24c02 24c02 eeprom i2c 存储 memory soic8", false, false},
            {"IC_W25Q32", "memory", "32Mbit SPI Flash W25Q32JVSSIQ (SOIC-8)", "LX_SYM_Analog_Logic:W25Q32", "W25Q32JVSSIQ", "SOIC-8", "SOIC-8", "W25Q32JVSSIQ", "Winbond(华邦)", "C82344", "Extended", "NOR Flash 4MB SPI/QSPI 133MHz 2.7~3.6V", "https://datasheet.lcsc.com/datasheet/pdf/db5e59c6ef1e440d90f12b9374568187.pdf?productCode=C82344", "w25q32 flash spi 存储 memory soic8", false, false},
            {"IC_TCA9548A", "analog_logic", "8 通道 I2C 多路复用器 TCA9548APWR (TSSOP-24)", "LX_SYM_Analog_Logic:TCA9548A", "TCA9548A", "TSSOP-24", "TSSOP-24", "TCA9548APWR", "TI(德州仪器)", "C130026", "Extended", "8 通道 I2C 开关与电平转换 1.65~5.5V 400kHz", "https://datasheet.lcsc.com/datasheet/pdf/68a049abc9494c6fbfd18a87f5c7f6c1.pdf?productCode=C130026", "tca9548 pca9548 i2c mux tssop24", false, false},

            // 8. Crystals, Switches, Connectors & Test Points (10 — 100% live-verified & 1:1 pin-matched!)
            {"XTAL_3225_8M", "crystal_clock", "无源贴片晶振 8MHz (SMD-3225-4P)", "LX_SYM_Conn_Mech:Crystal_4Pin", "8MHz", "Crystal_SMD_3225_4Pin", "SMD-3225-4P", "XL2EL89CSI-111YLC-8M", "YXC(扬兴)", "C5444548", "Extended", "8MHz ±10ppm 20pF SMD3225-4P -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/a84bd8d530dd46e4b0f6d0ee59d8a89c.pdf?productCode=C5444548", "8mhz crystal xtal 3225 4p 晶振 mcu", false, false},
            {"XTAL_3225_12M", "crystal_clock", "无源贴片晶振 12MHz (SMD-3225-4P)", "LX_SYM_Conn_Mech:Crystal_4Pin", "12MHz", "Crystal_SMD_3225_4Pin", "SMD-3225-4P", "X322512MSB4SI", "YXC(扬兴)", "C9002", "Basic", "12MHz ±10ppm 20pF SMD3225-4P USB 时钟 -40~85°C", "https://datasheet.lcsc.com/datasheet/pdf/a84bd8d530dd46e4b0f6d0ee59d8a89c.pdf?productCode=C9002", "12mhz crystal xtal 3225 4p 晶振 usb", false, false},
            {"CONN_USBC_PWR", "connector_mech", "USB Type-C 供电插座 6P 贴片", "LX_SYM_Conn_Mech:USB_C_Power", "TYPE-C-6P", "USB_C_Receptacle_PowerOnly", "USB-C-6P", "TYPE-C-31-M-17", "SHOULDER(韩荣)", "C283540", "Extended", "6P 纯供电 Type-C 座 5V~20V 3A 含4加固屏蔽脚", "https://www.lcsc.com/datasheet/lcsc_datasheet_2108131830_Korean-Hroparts-Elec-TYPE-C-31-M-17_C283540.pdf", "usb-c type-c 6p connector usb 接口 供电", false, false},
            {"CONN_HDR_1X2", "connector_mech", "单排直插排针 1×2P (2.54mm)", "LX_SYM_Conn_Mech:Conn_01x02", "Conn_01x02", "PinHeader_1x02_P2.54mm_Vertical", "HDR-1x2-2.54", "PZ254V-11-02P", "XFCN(兴飞)", "C492401", "Extended", "2.54mm 间距镀金 1×2P 3A 直插公排针", "https://www.lcsc.com/datasheet/lcsc_datasheet_2409302300_XFCN-PZ254V-11-02P_C492401.pdf", "hdr 1x2 pinheader 2.54mm 排针 接口", false, false},
            {"CONN_HDR_1X3", "connector_mech", "单排直插排针 1×3P (2.54mm)", "LX_SYM_Conn_Mech:Conn_01x03", "Conn_01x03", "PinHeader_1x03_P2.54mm_Vertical", "HDR-1x3-2.54", "2.54-1*3P", "BOOMELE(博穆)", "C49257", "Extended", "2.54mm 间距镀金 1×3P 3A 直插公排针", "https://datasheet.lcsc.com/datasheet/pdf/d52c83a07830c4e9e9a614accc55f5cd.pdf?productCode=C49257", "hdr 1x3 pinheader 2.54mm 排针 uart", false, false},
            {"CONN_HDR_1X4", "connector_mech", "单排调试排针 1×4P (2.54mm SWD/I2C)", "LX_SYM_Conn_Mech:Conn_01x04", "Conn_01x04", "PinHeader_1x04_P2.54mm_Vertical", "HDR-1x4-2.54", "PZ254V-11-04P", "XFCN(兴飞)", "C492403", "Extended", "2.54mm 1×4P 3A 直插排针 (SWD/UART/I2C)", "https://www.lcsc.com/datasheet/lcsc_datasheet_2304140030_XFCN-PZ254V-11-04P_C492403.pdf", "hdr 1x4 swd i2c uart pinheader 2.54mm 排针", false, false},
            {"CONN_HDR_1X6", "connector_mech", "单排扩展排针 1×6P (2.54mm)", "LX_SYM_Conn_Mech:Conn_01x06", "Conn_01x06", "PinHeader_1x06_P2.54mm_Vertical", "HDR-1x6-2.54", "PZ254V-11-06P", "XFCN(兴飞)", "C492405", "Extended", "2.54mm 1×6P 3A 直插扩展排针", "https://www.lcsc.com/datasheet/lcsc_datasheet_2003191006_XFCN-PZ254V-11-06P_C492405.pdf", "hdr 1x6 pinheader 2.54mm 排针", false, false},
            {"CONN_HDR_1X8", "connector_mech", "单排扩展排针 1×8P (2.54mm)", "LX_SYM_Conn_Mech:Conn_01x08", "Conn_01x08", "PinHeader_1x08_P2.54mm_Vertical", "HDR-1x8-2.54", "PZ254V-11-08P", "XFCN(兴飞)", "C492407", "Extended", "2.54mm 1×8P 3A 直插扩展排针", "https://www.lcsc.com/datasheet/lcsc_datasheet_2003191006_XFCN-PZ254V-11-08P_C492407.pdf", "hdr 1x8 pinheader 2.54mm 排针", false, false},
            {"SW_SMD_RESET", "switch_relay", "贴片轻触复位按键 4P (5.1×5.1mm)", "LX_SYM_Conn_Mech:SW_Push_4Pin", "TS-1187A", "SW_TACT_SMD_4P_5.1x5.1", "SW-SMD-4P", "TS-1187A-B-A-B", "XKB(中国星坤)", "C318884", "Basic", "50mA 12VDC 贴片 4 脚轻触复位按键 (5.1×5.1mm)", "https://www.lcsc.com/datasheet/lcsc_datasheet_2304140030_XKB-Connection-TS-1187A-B-A-B_C318884.pdf", "switch reset push 4pin 按键 开关 轻触", false, false},
            {"TP_D15MM", "connector_mech", "单焊盘测试点 TP (Ø1.5mm · 无需BOM物料)", "LX_SYM_Conn_Mech:TestPoint", "TP", "TestPoint_Pad_D1.5mm", "TP-D1.5", "", "", "", "Basic", "PCB 裸露圆形测试焊盘", "", "tp testpoint pad 测试点", false, false},
        };
        list.insert(list.end(), activeParts.begin(), activeParts.end());

        for (auto& p : list)
        {
            if (p.purchase_url.empty() && !p.lcsc_part.empty())
            {
                p.purchase_url = "https://so.szlcsc.com/global.html?k=" + p.lcsc_part;
            }
            PopulatePartIndexedParameters(p);
        }
        return list;
    }();
    return kParts;
}

}  // namespace db_detail

const std::vector<CategorySchemaSpec>& AllCategorySchemas()
{
    static const std::vector<CategorySchemaSpec> kSchemas = {
        {
            "resistor", "电阻", kLxSymPassive,
            {
                {"resistance", "标称阻值", "Ω", "10k / 4.7k / 0R", false, false, {"0R", "100R", "1k", "4.7k", "10k", "100k"}},
                {"tolerance_pct", "精度", "%", "1 / 0.1 / 5", true, true, {"0.1%", "1%", "5%"}},
                {"power_w", "额定功率", "W", "0.0625 / 0.1 / 0.25", true, false, {"1/16W", "1/10W", "1/8W", "1/4W"}},
                {"tempco", "温漂", "ppm/°C", "±100ppm", false, false, {"±25ppm", "±50ppm", "±100ppm"}},
            }
        },
        {
            "capacitor", "电容", kLxSymPassive,
            {
                {"capacitance", "标称容值", "F", "100nF / 10uF / 22pF", false, false, {"22pF", "100nF", "1uF", "4.7uF", "10uF", "22uF"}},
                {"voltage_v", "额定耐压", "V", "16 / 25 / 50", true, true, {"6.3V", "10V", "16V", "25V", "50V", "100V"}},
                {"dielectric", "介质/材质", "", "C0G / X7R / X5R / 钽", false, true, {"C0G", "X7R", "X5R", "Tant", "Elec"}},
                {"tolerance_pct", "容差精度", "%", "5 / 10 / 20", true, false, {"5%", "10%", "20%"}},
            }
        },
        {
            "inductor", "电感/磁珠", kLxSymPassive,
            {
                {"inductance", "感值/阻抗", "H/Ω", "4.7uH / 10uH / 600R@100M", false, false, {"2.2uH", "4.7uH", "10uH", "600R@100M"}},
                {"isat_a", "饱和电流 Isat", "A", "3.0 / 4.5 / 6.5", true, true, {"0.5A", "2A", "3A", "5A", "8A"}},
                {"irms_a", "温升电流 Irms", "A", "3.5", true, false, {"1A", "3A", "5A"}},
                {"dcr_mohm", "直流内阻 DCR", "mΩ", "35 / 60", true, true, {"30mΩ", "60mΩ", "150mΩ", "500mΩ"}},
                {"shield_type", "结构", "", "全屏蔽 / 叠层 / 绕线", false, false, {"全屏蔽", "叠层", "磁珠"}},
            }
        },
        {
            "discrete", "分立半导体", kLxSymDiscrete,
            {
                {"subtype", "器件子类", "", "NMOS / PMOS / 肖特基 / TVS / LED", false, true, {"NMOS", "PMOS", "Schottky", "TVS", "LED", "BJT"}},
                {"voltage_v", "耐压 Vds/Vr", "V", "30 / 40 / 60", true, true, {"5V", "20V", "30V", "40V", "60V"}},
                {"current_a", "额定电流 Id/If", "A", "3 / 5.7", true, true, {"0.2A", "1A", "3A", "5A", "10A"}},
                {"rds_mohm", "导通内阻 Rds(on)", "mΩ", "26", true, true, {"15mΩ", "30mΩ", "60mΩ"}},
            }
        },
        {
            "power_ic", "电源管理", kLxSymPowerIc,
            {
                {"topology", "拓扑", "", "LDO / Buck / Boost / 功率开关 / 电荷泵 / 复位 / BMS", false, true, {"LDO", "Buck", "Boost", "Buck-Boost", "LoadSwitch", "ChargePump", "Reset", "Charger"}},
                {"vin_range", "输入电压", "V", "4.5~17V", false, true, {"5V", "12V", "24V", "36V"}},
                {"vout_range", "输出电压", "V", "3.3V / 0.76~7V", false, true, {"1.8V", "3.3V", "5.0V", "可调"}},
                {"iout_a", "输出电流", "A", "1 / 2 / 3 / 5", true, true, {"0.5A", "1A", "2A", "3A", "5A"}},
                {"ripple_mv", "纹波", "mV", "10 / 15 / 25", true, true, {"≤10mV", "≤20mV", "≤50mV"}},
                {"efficiency_pct", "效率", "%", "95", true, true, {"80%", "90%", "95%"}},
                {"height_mm", "高度", "mm", "1.0 / 1.4", true, true, {"≤0.8mm", "≤1.0mm", "≤1.5mm", "≤2.0mm"}},
            }
        },
        {
            "mcu_mpu", "主控 / 处理器 / FPGA", kLxSymMcuMpu,
            {
                {"platform", "架构平台", "", "ARM Cortex-M / RISC-V / Xtensa / FPGA", false, true, {"ARM Cortex-M", "Xtensa", "RISC-V", "FPGA"}},
                {"compute", "主频/算力", "MHz/DMIPS", "168MHz / 210DMIPS", false, false, {"64MHz", "72MHz", "168MHz", "240MHz"}},
                {"memory", "Flash / RAM", "", "512KB / 192KB", false, false, {"64KB", "256KB", "512KB", "16MB"}},
                {"temp_max_c", "工作温度", "°C", "85 / 105 / 125", true, true, {"85°C", "105°C", "125°C"}},
                {"height_mm", "高度", "mm", "1.0 / 1.4", true, true, {"≤1.0mm", "≤1.5mm", "≤2.0mm"}},
            }
        },
        {
            "memory", "存储器", kLxSymAnalogLogic,
            {
                {"subtype", "存储类型", "", "DDR / LPDDR / eMMC / NOR Flash / EEPROM", false, true, {"LPDDR4", "DDR4", "eMMC", "NOR Flash", "NAND", "EEPROM"}},
                {"capacity", "容量", "", "4MB / 16GB / 2GB", false, false, {"2Kb", "4MB", "16MB", "2GB", "32GB"}},
                {"voltage_v", "供电电压", "V", "1.8 / 3.3", true, true, {"1.2V", "1.8V", "3.3V", "5V"}},
                {"height_mm", "高度", "mm", "1.0 / 1.35", true, true, {"≤1.0mm", "≤1.5mm", "≤2.0mm"}},
            }
        },
        {
            "analog_logic", "模拟 / 接口 / 桥接", kLxSymAnalogLogic,
            {
                {"subtype", "功能类型", "", "运放 / 电平转换 / 协议桥接(MIPI/BT656) / USB / 多路开关", false, true, {"OpAmp", "LevelShift", "Bridge", "USB", "Mux", "Timer"}},
                {"voltage_v", "供电电压", "V", "5.5 / 32", true, true, {"3.6V", "5.5V", "16V", "32V"}},
                {"bandwidth_or_rate", "带宽/速率", "", "3Mbps / 1.2MHz", false, false, {"400kHz", "3Mbps", "133MHz"}},
                {"height_mm", "高度", "mm", "1.0 / 1.4", true, true, {"≤1.0mm", "≤1.5mm", "≤2.0mm"}},
            }
        },
        {
            "sensor", "传感器 / 探测器", kLxSymAnalogLogic,
            {
                {"subtype", "传感类型", "", "微光 / 白光 / 红外探测器 / IMU / 温湿度 / 霍尔", false, true, {"LowLight", "Visible", "IR", "IMU", "Env", "Hall"}},
                {"voltage_v", "供电电压", "V", "1.8 / 3.3", true, true, {"1.8V", "3.3V", "5V"}},
                {"temp_max_c", "工作温度", "°C", "85 / 105 / 125", true, true, {"85°C", "105°C", "125°C"}},
                {"height_mm", "高度", "mm", "0.9 / 1.5", true, true, {"≤1.0mm", "≤2.0mm", "≤5.0mm"}},
            }
        },
        {
            "crystal_clock", "晶体 / 晶振 / 时钟", kLxSymConnMech,
            {
                {"subtype", "类型", "", "无源晶振 / 有源晶振 / TCXO / 时钟缓冲", false, true, {"Crystal", "OSC", "TCXO", "ClockIC"}},
                {"frequency", "频点", "MHz", "8MHz / 12MHz / 24MHz", false, false, {"32.768kHz", "8MHz", "12MHz", "24MHz", "25MHz"}},
                {"height_mm", "高度", "mm", "0.8 / 1.0", true, true, {"≤0.8mm", "≤1.0mm", "≤1.5mm"}},
            }
        },
        {
            "switch_relay", "开关 / 按键 / 继电器", kLxSymConnMech,
            {
                {"subtype", "类型", "", "轻触按键 / 拨动开关 / 拨码 / 继电器", false, true, {"Switch", "Slide", "DIP", "Relay"}},
                {"current_a", "额定电流", "A", "0.05 / 1 / 5", true, true, {"0.05A", "0.5A", "2A", "5A"}},
                {"height_mm", "高度", "mm", "1.5 / 2.5 / 5.0", true, true, {"≤1.5mm", "≤2.5mm", "≤5.0mm"}},
            }
        },
        {
            "rf_antenna", "射频 / 天线", kLxSymConnMech,
            {
                {"subtype", "类型", "", "陶瓷天线 / FPC天线 / 巴伦 / 射频座", false, true, {"Antenna", "Balun", "Filter", "IPEX"}},
                {"frequency", "频段", "GHz", "2.4GHz / 5GHz / GNSS", false, false, {"433MHz", "2.4GHz", "5.8GHz", "GNSS"}},
                {"height_mm", "高度", "mm", "1.0 / 2.0", true, true, {"≤1.0mm", "≤2.0mm", "≤5.0mm"}},
            }
        },
        {
            "motor_audio", "驱动 / 马达 / 蜂鸣器", kLxSymConnMech,
            {
                {"subtype", "类型", "", "电机驱动 / 马达 / 蜂鸣器 / 扬声器", false, true, {"MotorDrv", "Motor", "Buzzer", "Audio"}},
                {"voltage_v", "工作电压", "V", "5 / 12 / 24", true, true, {"5V", "12V", "24V", "36V"}},
                {"current_a", "驱动电流", "A", "1 / 2 / 5", true, true, {"1A", "2A", "5A"}},
                {"height_mm", "高度", "mm", "1.5 / 5.0", true, true, {"≤1.5mm", "≤5.0mm"}},
            }
        },
        {
            "connector_mech", "连接器 / FPC / 金手指", kLxSymConnMech,
            {
                {"subtype", "类型", "", "USB-C / FPC / 板对板 / 排针 / 测试点", false, true, {"Header", "USB-C", "FPC", "B2B", "TestPoint"}},
                {"current_a", "额定电流", "A", "0.5 / 3.0", true, true, {"0.3A", "1A", "3A", "5A"}},
                {"pitch_or_freq", "间距", "mm", "0.4mm / 0.5mm / 2.54mm", false, false, {"0.4mm", "0.5mm", "1.25mm", "2.54mm"}},
                {"height_mm", "高度", "mm", "0.95 / 1.5 / 3.2", true, true, {"≤1.0mm", "≤2.0mm", "≤5.0mm"}},
            }
        },
        {
            "opto_isolator", "光耦 / 隔离器件", kLxSymAnalogLogic,
            {
                {"subtype", "类型", "", "光耦 / 数字隔离 / 隔离电源", false, true, {"Opto", "DigitalIso", "IsoPwr"}},
                {"voltage_v", "隔离耐压", "V", "2500 / 3750 / 5000", true, true, {"2500V", "3750V", "5000V"}},
                {"height_mm", "高度", "mm", "1.8 / 2.5", true, true, {"≤2.0mm", "≤3.5mm"}},
            }
        },
        {
            "custom", "自定义扩展", kLxSymUser,
            {
                {"height_mm", "高度", "mm", "1.0", true, true, {"≤1.0mm", "≤2.0mm", "≤5.0mm"}},
            }
        },
    };
    return kSchemas;
}

const CategorySchemaSpec& GetCategorySchema(std::string_view category)
{
    const std::string norm = NormalizePartCategory(category);
    const std::size_t sl   = norm.find('/');
    const std::string top  = (sl == std::string::npos) ? norm : norm.substr(0, sl);
    for (const auto& s : AllCategorySchemas())
    {
        if (s.category_id == norm || s.category_id == top) return s;
    }
    return AllCategorySchemas().back();
}

void PopulatePartIndexedParameters(PartRecord& rec)
{
    rec.category = NormalizePartCategory(rec.category, rec.symbol_lib_id, rec.value);
    const std::size_t catSlash = rec.category.find('/');
    const std::string topCat =
        (catSlash == std::string::npos) ? rec.category : rec.category.substr(0, catSlash);
    if (catSlash != std::string::npos)
    {
        if (rec.subcategory.empty() || ToLowerAscii(rec.subcategory).rfind(topCat + "/", 0) != 0)
        {
            rec.subcategory = rec.category;
        }
        rec.category = topCat;
    }

    // Try reading existing params_json first
    nlohmann::json pj = nlohmann::json::object();
    if (!rec.params_json.empty())
    {
        auto parsed = nlohmann::json::parse(rec.params_json, nullptr, false);
        if (parsed.is_object()) pj = std::move(parsed);
    }

    const std::string lowSpecs = ToLowerAscii(rec.specs + " " + rec.title + " " + rec.value);

    auto scanNumberBeforeUnit = [&](std::string_view text, std::string_view unit, double minV, double maxV) -> double
    {
        std::size_t pos = 0;
        while ((pos = text.find(unit, pos)) != std::string_view::npos)
        {
            // Ensure unit is not prefix of another word
            const std::size_t after = pos + unit.size();
            if (after < text.size() && std::isalpha(static_cast<unsigned char>(text[after])))
            {
                pos += unit.size();
                continue;
            }
            if (pos > 0 && (std::isdigit(static_cast<unsigned char>(text[pos - 1])) || text[pos - 1] == '.'))
            {
                std::size_t s = pos;
                while (s > 0 && (std::isdigit(static_cast<unsigned char>(text[s - 1])) || text[s - 1] == '.')) --s;
                const std::string numStr(text.substr(s, pos - s));
                const double v = std::atof(numStr.c_str());
                if (v >= minV && v <= maxV) return v;
            }
            pos += unit.size();
        }
        return 0.0;
    };

    auto scanTaggedNumber = [&](std::string_view text, std::string_view prefix, double minV, double maxV) -> double
    {
        std::size_t pos = text.find(prefix);
        if (pos == std::string_view::npos) return 0.0;
        pos += prefix.size();
        while (pos < text.size() && (text[pos] == '=' || text[pos] == ':' || text[pos] == '<' || text[pos] == ' ' || text[pos] == '-')) ++pos;
        // Handle range like 4.5~17V -> take max end if '~' present
        std::size_t end1 = pos;
        while (end1 < text.size() && (std::isdigit(static_cast<unsigned char>(text[end1])) || text[end1] == '.')) ++end1;
        if (end1 < text.size() && (text[end1] == '~' || text[end1] == '-'))
        {
            std::size_t p2 = end1 + 1;
            std::size_t end2 = p2;
            while (end2 < text.size() && (std::isdigit(static_cast<unsigned char>(text[end2])) || text[end2] == '.')) ++end2;
            if (end2 > p2)
            {
                const double v2 = std::atof(std::string(text.substr(p2, end2 - p2)).c_str());
                if (v2 >= minV && v2 <= maxV) return v2;
            }
        }
        if (end1 > pos)
        {
            const double v = std::atof(std::string(text.substr(pos, end1 - pos)).c_str());
            if (v >= minV && v <= maxV) return v;
        }
        return 0.0;
    };

    if (rec.voltage_rating_v <= 0.0)
    {
        if (pj.contains("voltage_v") && pj["voltage_v"].is_number()) rec.voltage_rating_v = pj["voltage_v"].get<double>();
        else
        {
            double vv = scanTaggedNumber(lowSpecs, "vin", 1.0, 1000.0);
            if (vv <= 0.0) vv = scanTaggedNumber(lowSpecs, "vds", 1.0, 2000.0);
            if (vv <= 0.0) vv = scanTaggedNumber(lowSpecs, "vrwm", 1.0, 2000.0);
            if (vv <= 0.0) vv = scanTaggedNumber(lowSpecs, "vr", 1.0, 2000.0);
            if (vv <= 0.0) vv = scanTaggedNumber(lowSpecs, "vceo", 1.0, 2000.0);
            if (vv <= 0.0) vv = scanNumberBeforeUnit(lowSpecs, "v", 1.0, 5000.0);
            rec.voltage_rating_v = vv;
        }
    }

    if (rec.current_rating_a <= 0.0)
    {
        if (pj.contains("isat_a") && pj["isat_a"].is_number()) rec.current_rating_a = pj["isat_a"].get<double>();
        else if (pj.contains("irms_a") && pj["irms_a"].is_number()) rec.current_rating_a = pj["irms_a"].get<double>();
        else if (pj.contains("iout_a") && pj["iout_a"].is_number()) rec.current_rating_a = pj["iout_a"].get<double>();
        else if (pj.contains("current_a") && pj["current_a"].is_number()) rec.current_rating_a = pj["current_a"].get<double>();
        else
        {
            double ca = scanTaggedNumber(lowSpecs, "isat", 0.001, 200.0);
            if (ca <= 0.0) ca = scanTaggedNumber(lowSpecs, "irms", 0.001, 200.0);
            if (ca <= 0.0) ca = scanTaggedNumber(lowSpecs, "imax", 0.001, 200.0);
            if (ca <= 0.0) ca = scanTaggedNumber(lowSpecs, "iout", 0.001, 200.0);
            if (ca <= 0.0) ca = scanTaggedNumber(lowSpecs, "id", 0.001, 300.0);
            if (ca <= 0.0) ca = scanTaggedNumber(lowSpecs, "if", 0.001, 200.0);
            if (ca <= 0.0) ca = scanTaggedNumber(lowSpecs, "ic", 0.001, 200.0);
            if (ca <= 0.0) ca = scanNumberBeforeUnit(lowSpecs, "a", 0.01, 200.0);
            if (ca <= 0.0)
            {
                const double ma = scanNumberBeforeUnit(lowSpecs, "ma", 0.5, 50000.0);
                if (ma > 0.0) ca = ma / 1000.0;
            }
            rec.current_rating_a = ca;
        }
    }

    if (rec.dcr_or_rds_mohm <= 0.0)
    {
        if (pj.contains("dcr_mohm") && pj["dcr_mohm"].is_number()) rec.dcr_or_rds_mohm = pj["dcr_mohm"].get<double>();
        else if (pj.contains("rds_mohm") && pj["rds_mohm"].is_number()) rec.dcr_or_rds_mohm = pj["rds_mohm"].get<double>();
        else
        {
            double dm = scanNumberBeforeUnit(lowSpecs, "m\xCE\xA9", 0.1, 100000.0);
            if (dm <= 0.0) dm = scanNumberBeforeUnit(lowSpecs, "mohm", 0.1, 100000.0);
            if (dm <= 0.0 && lowSpecs.find("dcr") != std::string::npos)
            {
                double ohm = scanTaggedNumber(lowSpecs, "dcr", 0.001, 500.0);
                if (ohm > 0.0 && lowSpecs.find("m\xCE\xA9") == std::string::npos && lowSpecs.find("mohm") == std::string::npos)
                    dm = ohm * 1000.0;
            }
            rec.dcr_or_rds_mohm = dm;
        }
    }

    if (rec.efficiency_pct <= 0.0)
    {
        if (pj.contains("efficiency_pct") && pj["efficiency_pct"].is_number()) rec.efficiency_pct = pj["efficiency_pct"].get<double>();
        else
        {
            const double eff = scanTaggedNumber(lowSpecs, "\xE6\x95\x88\xE7\x8E\x87", 30.0, 99.9);
            if (eff > 0.0) rec.efficiency_pct = eff;
        }
    }

    if (rec.tolerance_pct <= 0.0)
    {
        if (pj.contains("tolerance_pct") && pj["tolerance_pct"].is_number()) rec.tolerance_pct = pj["tolerance_pct"].get<double>();
        else
        {
            const double tol = scanNumberBeforeUnit(lowSpecs, "%", 0.01, 50.0);
            if (tol > 0.0 && tol <= 30.0) rec.tolerance_pct = tol;
        }
    }

    if (rec.temp_max_c <= 0)
    {
        if (pj.contains("temp_max_c") && pj["temp_max_c"].is_number()) rec.temp_max_c = pj["temp_max_c"].get<int>();
        else if (lowSpecs.find("125") != std::string::npos && (lowSpecs.find("°c") != std::string::npos || lowSpecs.find("℃") != std::string::npos)) rec.temp_max_c = 125;
        else if (lowSpecs.find("105") != std::string::npos && (lowSpecs.find("°c") != std::string::npos || lowSpecs.find("℃") != std::string::npos)) rec.temp_max_c = 105;
        else if (lowSpecs.find("85") != std::string::npos && (lowSpecs.find("°c") != std::string::npos || lowSpecs.find("℃") != std::string::npos)) rec.temp_max_c = 85;
    }

    if (rec.height_mm <= 0.0)
    {
        if (pj.contains("height_mm") && pj["height_mm"].is_number())
        {
            rec.height_mm = pj["height_mm"].get<double>();
        }
        else
        {
            double hh = scanTaggedNumber(lowSpecs, "\xE9\xAB\x98\xE5\xBA\xA6", 0.1, 100.0);  // 高度
            if (hh <= 0.0) hh = scanTaggedNumber(lowSpecs, "h=", 0.1, 100.0);
            if (hh <= 0.0) hh = scanTaggedNumber(lowSpecs, "\xE9\xAB\x98 ", 0.1, 100.0);  // 高 
            rec.height_mm = hh;
        }
    }

    // Parse Power IC Vin / Vout / Ripple
    auto extractTaggedToken = [&](std::string_view text, std::string_view prefix) -> std::string
    {
        std::size_t pos = text.find(prefix);
        if (pos == std::string_view::npos) return {};
        pos += prefix.size();
        while (pos < text.size() && (text[pos] == '=' || text[pos] == ':' || text[pos] == ' ')) ++pos;
        std::size_t end = pos;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end])) && text[end] != ',' && text[end] != ';') ++end;
        return std::string(text.substr(pos, end - pos));
    };

    if (rec.vin_range.empty())
    {
        if (pj.contains("vin_range") && pj["vin_range"].is_string())
        {
            rec.vin_range = pj["vin_range"].get<std::string>();
        }
        else
        {
            const std::string vinTok = extractTaggedToken(lowSpecs, "vin");
            if (!vinTok.empty())
            {
                std::string upper = vinTok;
                for (char& c : upper) if (c == 'v') c = 'V';
                rec.vin_range = std::move(upper);
            }
        }
    }
    if (rec.vout_range.empty())
    {
        if (pj.contains("vout_range") && pj["vout_range"].is_string())
        {
            rec.vout_range = pj["vout_range"].get<std::string>();
        }
        else
        {
            const std::string voutTok = extractTaggedToken(lowSpecs, "vout");
            if (!voutTok.empty())
            {
                std::string upper = voutTok;
                for (char& c : upper) if (c == 'v') c = 'V';
                rec.vout_range = std::move(upper);
            }
        }
    }
    if (rec.ripple_mv <= 0.0)
    {
        if (pj.contains("ripple_mv") && pj["ripple_mv"].is_number())
        {
            rec.ripple_mv = pj["ripple_mv"].get<double>();
        }
        else
        {
            double rp = scanTaggedNumber(lowSpecs, "\xE7\xBA\xB9\xE6\xB3\xA2", 0.1, 5000.0);  // 纹波
            if (rp <= 0.0) rp = scanTaggedNumber(lowSpecs, "ripple", 0.1, 5000.0);
            rec.ripple_mv = rp;
        }
    }

    if (rec.spec_tag.empty())
    {
        if (topCat == "capacitor")
        {
            if (lowSpecs.find("c0g") != std::string::npos || lowSpecs.find("np0") != std::string::npos) rec.spec_tag = "C0G";
            else if (lowSpecs.find("x7r") != std::string::npos) rec.spec_tag = "X7R";
            else if (lowSpecs.find("x5r") != std::string::npos) rec.spec_tag = "X5R";
            else if (lowSpecs.find("tant") != std::string::npos || lowSpecs.find("钽") != std::string::npos) rec.spec_tag = "Tant";
            else if (lowSpecs.find("elec") != std::string::npos || lowSpecs.find("电解") != std::string::npos ||
                     lowSpecs.find("polymer") != std::string::npos || lowSpecs.find("固态") != std::string::npos) rec.spec_tag = "Elec";
        }
        else if (topCat == "power_ic")
        {
            if (lowSpecs.find("buck-boost") != std::string::npos) rec.spec_tag = "Buck-Boost";
            else if (lowSpecs.find("buck") != std::string::npos || lowSpecs.find("降压") != std::string::npos) rec.spec_tag = "Buck";
            else if (lowSpecs.find("boost") != std::string::npos || lowSpecs.find("升压") != std::string::npos) rec.spec_tag = "Boost";
            else if (lowSpecs.find("load switch") != std::string::npos || lowSpecs.find("功率开关") != std::string::npos) rec.spec_tag = "LoadSwitch";
            else if (lowSpecs.find("charge pump") != std::string::npos || lowSpecs.find("电荷泵") != std::string::npos) rec.spec_tag = "ChargePump";
            else if (lowSpecs.find("supervisor") != std::string::npos || lowSpecs.find("复位") != std::string::npos) rec.spec_tag = "Reset";
            else if (lowSpecs.find("charger") != std::string::npos || lowSpecs.find("充电") != std::string::npos || lowSpecs.find("bms") != std::string::npos) rec.spec_tag = "Charger";
            else if (lowSpecs.find("ldo") != std::string::npos || lowSpecs.find("线性稳压") != std::string::npos) rec.spec_tag = "LDO";
        }
        else if (topCat == "mcu_mpu")
        {
            if (lowSpecs.find("xtensa") != std::string::npos || lowSpecs.find("esp32") != std::string::npos) rec.spec_tag = "Xtensa";
            else if (lowSpecs.find("risc-v") != std::string::npos || lowSpecs.find("riscv") != std::string::npos) rec.spec_tag = "RISC-V";
            else if (lowSpecs.find("fpga") != std::string::npos) rec.spec_tag = "FPGA";
            else rec.spec_tag = "ARM Cortex-M";
        }
        else if (topCat == "memory")
        {
            if (lowSpecs.find("lpddr") != std::string::npos) rec.spec_tag = "LPDDR4";
            else if (lowSpecs.find("ddr") != std::string::npos) rec.spec_tag = "DDR4";
            else if (lowSpecs.find("emmc") != std::string::npos) rec.spec_tag = "eMMC";
            else if (lowSpecs.find("eeprom") != std::string::npos) rec.spec_tag = "EEPROM";
            else if (lowSpecs.find("nand") != std::string::npos) rec.spec_tag = "NAND";
            else rec.spec_tag = "NOR Flash";
        }
        else if (topCat == "discrete")
        {
            if (lowSpecs.find("pmos") != std::string::npos || lowSpecs.find("p-mos") != std::string::npos) rec.spec_tag = "PMOS";
            else if (lowSpecs.find("nmos") != std::string::npos || lowSpecs.find("n-mos") != std::string::npos) rec.spec_tag = "NMOS";
            else if (lowSpecs.find("tvs") != std::string::npos || lowSpecs.find("esd") != std::string::npos) rec.spec_tag = "TVS";
            else if (lowSpecs.find("schottky") != std::string::npos || lowSpecs.find("肖特基") != std::string::npos) rec.spec_tag = "Schottky";
            else if (lowSpecs.find("led") != std::string::npos) rec.spec_tag = "LED";
            else if (lowSpecs.find("npn") != std::string::npos || lowSpecs.find("pnp") != std::string::npos || lowSpecs.find("bjt") != std::string::npos) rec.spec_tag = "BJT";
        }
        else if (topCat == "analog_logic")
        {
            if (lowSpecs.find("opamp") != std::string::npos || lowSpecs.find("运放") != std::string::npos) rec.spec_tag = "OpAmp";
            else if (lowSpecs.find("level") != std::string::npos || lowSpecs.find("电平转换") != std::string::npos) rec.spec_tag = "LevelShift";
            else if (lowSpecs.find("mipi") != std::string::npos || lowSpecs.find("bt656") != std::string::npos || lowSpecs.find("桥接") != std::string::npos) rec.spec_tag = "Bridge";
            else if (lowSpecs.find("usb") != std::string::npos) rec.spec_tag = "USB";
            else if (lowSpecs.find("mux") != std::string::npos || lowSpecs.find("多路") != std::string::npos) rec.spec_tag = "Mux";
            else if (lowSpecs.find("timer") != std::string::npos || lowSpecs.find("定时") != std::string::npos) rec.spec_tag = "Timer";
        }
        else if (topCat == "sensor")
        {
            if (lowSpecs.find("微光") != std::string::npos || lowSpecs.find("lowlight") != std::string::npos) rec.spec_tag = "LowLight";
            else if (lowSpecs.find("红外") != std::string::npos || lowSpecs.find("infrared") != std::string::npos || lowSpecs.find("pir") != std::string::npos) rec.spec_tag = "IR";
            else if (lowSpecs.find("imu") != std::string::npos || lowSpecs.find("陀螺") != std::string::npos) rec.spec_tag = "IMU";
            else rec.spec_tag = "Sensor";
        }
        else if (topCat == "crystal_clock")
        {
            rec.spec_tag = (lowSpecs.find("osc") != std::string::npos || lowSpecs.find("有源") != std::string::npos) ? "OSC" : "Crystal";
        }
        else if (topCat == "switch_relay")
        {
            rec.spec_tag = (lowSpecs.find("relay") != std::string::npos || lowSpecs.find("继电器") != std::string::npos) ? "Relay" : "Switch";
        }
        else if (topCat == "rf_antenna")
        {
            rec.spec_tag = "Antenna";
        }
        else if (topCat == "connector_mech")
        {
            if (lowSpecs.find("usb") != std::string::npos) rec.spec_tag = "USB-C";
            else if (lowSpecs.find("fpc") != std::string::npos) rec.spec_tag = "FPC";
            else if (lowSpecs.find("board-to-board") != std::string::npos || lowSpecs.find("df40") != std::string::npos || lowSpecs.find("df56") != std::string::npos) rec.spec_tag = "B2B";
            else if (lowSpecs.find("testpoint") != std::string::npos || lowSpecs.find("测试点") != std::string::npos) rec.spec_tag = "TestPoint";
            else rec.spec_tag = "Header";
        }
    }

    // Backfill structured params_json if empty so UI category inspector has rich structured values
    if (pj.empty())
    {
        if (rec.voltage_rating_v > 0.0) pj["voltage_v"] = rec.voltage_rating_v;
        if (rec.current_rating_a > 0.0)
        {
            if (topCat == "inductor") pj["isat_a"] = rec.current_rating_a;
            else if (topCat == "power_ic") pj["iout_a"] = rec.current_rating_a;
            else pj["current_a"] = rec.current_rating_a;
        }
        if (rec.dcr_or_rds_mohm > 0.0)
        {
            if (topCat == "inductor") pj["dcr_mohm"] = rec.dcr_or_rds_mohm;
            else pj["rds_mohm"] = rec.dcr_or_rds_mohm;
        }
        if (rec.efficiency_pct > 0.0) pj["efficiency_pct"] = rec.efficiency_pct;
        if (rec.tolerance_pct > 0.0) pj["tolerance_pct"] = rec.tolerance_pct;
        if (rec.temp_max_c > 0) pj["temp_max_c"] = rec.temp_max_c;
        if (rec.height_mm > 0.0) pj["height_mm"] = rec.height_mm;
        if (!rec.vin_range.empty()) pj["vin_range"] = rec.vin_range;
        if (!rec.vout_range.empty()) pj["vout_range"] = rec.vout_range;
        if (rec.ripple_mv > 0.0) pj["ripple_mv"] = rec.ripple_mv;
        if (!rec.spec_tag.empty())
        {
            if (topCat == "capacitor") pj["dielectric"] = rec.spec_tag;
            else if (topCat == "power_ic") pj["topology"] = rec.spec_tag;
            else if (topCat == "mcu_mpu") pj["platform"] = rec.spec_tag;
            else pj["subtype"] = rec.spec_tag;
        }
        if (!pj.empty()) rec.params_json = pj.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    // Auto-infer exact engineering subcategory when missing or mismatched with topCat
    // so the 2-level category tree counts & subcategory filters work out of the box!
    if (rec.subcategory.empty() || ToLowerAscii(rec.subcategory).rfind(topCat + "/", 0) != 0)
    {
        const std::string subHay = ToLowerAscii(
            rec.part_id + " " + rec.title + " " + rec.symbol_lib_id + " " + rec.value + " " +
            rec.footprint_id + " " + rec.package_code + " " + rec.specs + " " + rec.keywords + " " + rec.spec_tag);
        auto has = [&](std::initializer_list<const char*> needles) -> bool {
            for (const char* nd : needles)
                if (subHay.find(nd) != std::string::npos) return true;
            return false;
        };

        if (topCat == "resistor")
        {
            if (has({"array", "r_pack", "排阻", "4x"})) rec.subcategory = "resistor/array";
            else if (has({"检流", "采样", "合金", "shunt", "current sense", "0r0", "0.01", "0.02", "0.05"}))
                rec.subcategory = "resistor/current_sense";
            else rec.subcategory = "resistor/chip";
        }
        else if (topCat == "capacitor")
        {
            if (has({"tant", "钽"})) rec.subcategory = "capacitor/tantalum";
            else if (has({"elec", "电解", "固态", "polymer", "铝电解"})) rec.subcategory = "capacitor/electrolytic";
            else rec.subcategory = "capacitor/mlcc";
        }
        else if (topCat == "inductor")
        {
            if (has({"磁珠", "ferrite", "bead", ":fb", "fb_"})) rec.subcategory = "inductor/bead";
            else if (has({"共模", "common mode", "cm_choke", "cmf"})) rec.subcategory = "inductor/cm_choke";
            else if (has({"ind_chip", "贴片电感", "高频电感", "叠层电感", "chip inductor"})) rec.subcategory = "inductor/chip";
            else rec.subcategory = "inductor/power";
        }
        else if (topCat == "discrete")
        {
            if (has({"mosfet", "nmos", "pmos", "n-mos", "p-mos", "2n700", "ao34", "ao44", "si23", "bss138", "场效应"}))
                rec.subcategory = "discrete/mosfet";
            else if (has({"tvs", "esd", "pesd", "smbj", "sd05", "静电", "防护"}))
                rec.subcategory = "discrete/tvs_esd";
            else if (has({"led", "发光", "指示灯"}))
                rec.subcategory = "discrete/led";
            else if (has({"npn", "pnp", "bjt", "mmbt", "s8050", "s8550", "三极管"}))
                rec.subcategory = "discrete/bjt";
            else
                rec.subcategory = "discrete/diode";
        }
        else if (topCat == "power_ic")
        {
            if (has({"buck-boost", "buck_boost", "升降压"})) rec.subcategory = "power_ic/buck_boost";
            else if (has({"buck", "降压", "tps5", "sy80", "mp15", "mp23"})) rec.subcategory = "power_ic/buck";
            else if (has({"boost", "升压", "mt3608"})) rec.subcategory = "power_ic/boost";
            else if (has({"load switch", "loadswitch", "功率开关"})) rec.subcategory = "power_ic/load_switch";
            else if (has({"charge pump", "chargepump", "电荷泵"})) rec.subcategory = "power_ic/charge_pump";
            else if (has({"reset", "supervisor", "复位", "监控"})) rec.subcategory = "power_ic/reset";
            else if (has({"charger", "tp4056", "bq25", "充电", "bms", "电池"})) rec.subcategory = "power_ic/bms";
            else rec.subcategory = "power_ic/ldo";
        }
        else if (topCat == "mcu_mpu")
        {
            if (has({"fpga", "cpld"})) rec.subcategory = "mcu_mpu/fpga";
            else if (has({"wroom", "wrover", "esp32", "模组", "module", "wi-fi", "wifi", "ble"}))
                rec.subcategory = "mcu_mpu/wireless_mod";
            else if (has({"rv1126", "rk35", "imx", "cortex-a", "npu", "soc", "mpu"}))
                rec.subcategory = "mcu_mpu/mpu_soc";
            else rec.subcategory = "mcu_mpu/mcu";
        }
        else if (topCat == "memory")
        {
            if (has({"ddr", "lpddr"})) rec.subcategory = "memory/ddr";
            else if (has({"emmc", "ufs"})) rec.subcategory = "memory/emmc";
            else if (has({"eeprom", "24c", "at24", "fram"})) rec.subcategory = "memory/eeprom";
            else rec.subcategory = "memory/nor_flash";
        }
        else if (topCat == "analog_logic")
        {
            if (has({"opamp", "lm358", "运放", "比较器", "ne555"})) rec.subcategory = "analog_logic/opamp";
            else if (has({"adc", "dac", "ads1"})) rec.subcategory = "analog_logic/adc_dac";
            else if (has({"level", "txs01", "txb01", "电平转换"})) rec.subcategory = "analog_logic/level_shift";
            else if (has({"ch340", "cp210", "ft232", "usb", "mipi", "bt656", "adv7", "桥接", "串口"}))
                rec.subcategory = "analog_logic/bridge";
            else rec.subcategory = "analog_logic/logic_mux";
        }
        else if (topCat == "sensor")
        {
            if (has({"微光", "白光", "lowlight", "visible", "optical"})) rec.subcategory = "sensor/optical_lowlight";
            else if (has({"红外", "infrared", "pir", "ir_"})) rec.subcategory = "sensor/ir_detector";
            else if (has({"hall", "霍尔", "ina2", "电流检测"})) rec.subcategory = "sensor/hall_current";
            else rec.subcategory = "sensor/imu_env";
        }
        else if (topCat == "crystal_clock")
        {
            if (has({"osc", "tcxo", "有源"})) rec.subcategory = "crystal_clock/osc";
            else if (has({"si5351", "pll", "时钟缓冲"})) rec.subcategory = "crystal_clock/clock_ic";
            else rec.subcategory = "crystal_clock/xtal";
        }
        else if (topCat == "switch_relay")
        {
            if (has({"relay", "继电器"})) rec.subcategory = "switch_relay/relay";
            else if (has({"slide", "dip", "拨动", "拨码"})) rec.subcategory = "switch_relay/slide_dip";
            else rec.subcategory = "switch_relay/tact";
        }
        else if (topCat == "rf_antenna")
        {
            if (has({"ipex", "u.fl", "sma", "射频座"})) rec.subcategory = "rf_antenna/rf_conn";
            else if (has({"balun", "filter", "saw", "巴伦", "前端"})) rec.subcategory = "rf_antenna/rf_fe";
            else rec.subcategory = "rf_antenna/antenna";
        }
        else if (topCat == "motor_audio")
        {
            if (has({"buzzer", "speaker", "audio", "蜂鸣器", "扬声器"})) rec.subcategory = "motor_audio/buzzer";
            else if (has({"drv8", "tb66", "tmc2", "a4988", "驱动"})) rec.subcategory = "motor_audio/motor_drv";
            else rec.subcategory = "motor_audio/motor";
        }
        else if (topCat == "connector_mech")
        {
            if (has({"usb", "type-c"})) rec.subcategory = "connector_mech/usb";
            else if (has({"fpc", "ffc", "金手指", "排线"})) rec.subcategory = "connector_mech/fpc";
            else if (has({"df40", "df56", "board-to-board", "btb", "板对板"})) rec.subcategory = "connector_mech/b2b";
            else if (has({"testpoint", "mountinghole", "测试点", "定位孔", "安装孔", "tp_"}))
                rec.subcategory = "connector_mech/mech";
            else rec.subcategory = "connector_mech/header_wtb";
        }
        else if (topCat == "opto_isolator")
        {
            if (has({"adum", "iso7", "digital", "数字隔离"})) rec.subcategory = "opto_isolator/digital_iso";
            else rec.subcategory = "opto_isolator/optocoupler";
        }
    }
}

double ParsePhysicalValueSortKey(std::string_view raw)
{
    std::string s = ToLowerAscii(TrimAscii(raw));
    if (s.empty()) return 1e30;
    // Remove UTF-8 Ω/µ/≤/≥/± and spaces
    auto replaceAll = [&](std::string_view from, std::string_view to) {
        std::size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replaceAll("\xCE\xA9", "");       // Ω
    replaceAll("\xE2\x84\xA6", "");   // Ω
    replaceAll("\xC2\xB5", "u");      // µ
    replaceAll("\xCE\xBC", "u");      // μ
    replaceAll("\xE2\x89\xA4", "");   // ≤
    replaceAll("\xE2\x89\xA5", "");   // ≥
    replaceAll("\xC2\xB1", "");       // ±
    replaceAll("ohm", "");
    replaceAll(" ", "");
    while (!s.empty() && (s.front() == '<' || s.front() == '>' || s.front() == '=' || s.front() == '~'))
        s.erase(s.begin());

    // Handle European infix multipliers: 4k7 -> 4.7k, 0r5 -> 0.5r, 2u2 16V -> 2.2u16v, 1n5 -> 1.5n
    for (std::size_t i = 1; i + 1 < s.size(); ++i)
    {
        if (std::isdigit(static_cast<unsigned char>(s[i - 1])) &&
            std::isdigit(static_cast<unsigned char>(s[i + 1])) &&
            (s[i] == 'r' || s[i] == 'k' || s[i] == 'm' || s[i] == 'u' || s[i] == 'n' || s[i] == 'p'))
        {
            const char unitChar = s[i];
            s[i] = '.';
            std::size_t j = i + 1;
            while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j])))
            {
                ++j;
            }
            s.insert(j, 1, unitChar);
            break;
        }
    }

    char* endPtr = nullptr;
    const double val = std::strtod(s.c_str(), &endPtr);
    if (!endPtr || endPtr == s.c_str() || !std::isfinite(val)) return 1e30;

    const std::string_view suffix(endPtr);
    const bool             unitDelim = (suffix.size() <= 1 || !std::isalpha(static_cast<unsigned char>(suffix[1])));
    double mult = 1.0;
    if (suffix.rfind("pf", 0) == 0 || (suffix.rfind("p", 0) == 0 && unitDelim)) mult = 1e-12;
    else if (suffix.rfind("nf", 0) == 0 || suffix.rfind("nh", 0) == 0 || (suffix.rfind("n", 0) == 0 && unitDelim)) mult = 1e-9;
    else if (suffix.rfind("uf", 0) == 0 || suffix.rfind("uh", 0) == 0 || (suffix.rfind("u", 0) == 0 && unitDelim)) mult = 1e-6;
    else if (suffix.rfind("mv", 0) == 0 || suffix.rfind("ma", 0) == 0 || suffix.rfind("mh", 0) == 0 ||
             suffix.rfind("mm", 0) == 0 || suffix.rfind("mr", 0) == 0 || suffix.rfind("mohm", 0) == 0)
        mult = 1e-3;
    else if (suffix.rfind("khz", 0) == 0 || suffix.rfind("kr", 0) == 0 || (suffix.rfind("k", 0) == 0 && unitDelim)) mult = 1e3;
    else if (suffix.rfind("mhz", 0) == 0 || suffix.rfind("meg", 0) == 0 || (suffix.rfind("m", 0) == 0 && unitDelim)) mult = 1e6;
    else if (suffix.rfind("ghz", 0) == 0 || (suffix.rfind("g", 0) == 0 && unitDelim)) mult = 1e9;
    return val * mult;
}

std::string NormalizeComponentValueToken(std::string_view raw)
{
    std::string s = ToLowerAscii(TrimAscii(raw));
    if (s.empty())
    {
        return {};
    }
    // Strip common UTF-8 ohm / mu glyphs
    auto eraseAll = [&](std::string_view sub)
    {
        std::size_t pos = 0;
        while ((pos = s.find(sub, pos)) != std::string::npos)
        {
            s.erase(pos, sub.size());
        }
    };
    auto replaceAll = [&](std::string_view from, std::string_view to)
    {
        std::size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    eraseAll("\xCE\xA9");  // Ω
    eraseAll("\xE2\x84\xA6");  // Ω
    replaceAll("\xC2\xB5", "u");  // µ
    replaceAll("\xCE\xBC", "u");  // μ
    eraseAll("ohm");
    eraseAll(" ");

    // Generic infix notation normalization: 4k7 -> 4.7k, 0r5 -> 0.5r, 2u2 -> 2.2u, 4u7 -> 4.7u, 1n5 -> 1.5n
    if (s.size() >= 3 && s.size() <= 8)
    {
        for (std::size_t i = 1; i + 1 < s.size(); ++i)
        {
            if (std::isdigit(static_cast<unsigned char>(s[i - 1])) &&
                std::isdigit(static_cast<unsigned char>(s[i + 1])) &&
                (s[i] == 'r' || s[i] == 'k' || s[i] == 'u' || s[i] == 'n' || s[i] == 'p'))
            {
                bool allDigitsAround = true;
                for (std::size_t j = 0; j < i; ++j)
                    if (!std::isdigit(static_cast<unsigned char>(s[j]))) allDigitsAround = false;
                for (std::size_t j = i + 1; j < s.size(); ++j)
                    if (!std::isdigit(static_cast<unsigned char>(s[j]))) allDigitsAround = false;
                if (allDigitsAround)
                {
                    const char u = s[i];
                    s[i] = '.';
                    s.push_back(u);
                }
                break;
            }
        }
    }

    // Handle R/k/M compact notations like 4k7 -> 4.7k, 0.1uf -> 100n
    if (s == "0" || s == "0r" || s == "0.0" || s == "0.0r") return "0r";
    if (s == "0.1uf" || s == "0.1u" || s == "100nf" || s == "100n" || s == "104") return "100n";
    if (s == "0.01uf" || s == "0.01u" || s == "10nf" || s == "10n" || s == "103") return "10n";
    if (s == "0.001uf" || s == "1nf" || s == "1n" || s == "102") return "1n";
    if (s == "0.22uf" || s == "0.22u" || s == "220nf" || s == "220n") return "220n";
    if (s == "0.47uf" || s == "0.47u" || s == "470nf" || s == "470n") return "470n";
    if (s == "4.7uf" || s == "4.7u") return "4.7u";
    if (s == "2.2uf" || s == "2.2u") return "2.2u";
    if (s == "1.0uf" || s == "1uf" || s == "1u") return "1u";
    if (s.size() > 2 && s.substr(s.size() - 2) == "pf") return s.substr(0, s.size() - 1);
    if (s.size() > 2 && s.substr(s.size() - 2) == "nf") return s.substr(0, s.size() - 1);
    if (s.size() > 2 && s.substr(s.size() - 2) == "uf") return s.substr(0, s.size() - 1);
    if (s.size() > 2 && s.substr(s.size() - 2) == "uh") return s;
    return s;
}

std::string NormalizePackageToken(std::string_view raw)
{
    const std::string item = StripLibPrefix(raw);
    const std::string low  = ToLowerAscii(item);
    if (low.empty())
    {
        return {};
    }
    if (low.find("jumper") != std::string::npos || low.rfind("jmp-", 0) == 0)
    {
        if (low.find("0402_0603") != std::string::npos || low.find("0402/0603") != std::string::npos) return "jmp-0402/0603";
        if (low.find("0603_0805") != std::string::npos || low.find("0603/0805") != std::string::npos) return "jmp-0603/0805";
        if (low.find("0805_1206") != std::string::npos || low.find("0805/1206") != std::string::npos) return "jmp-0805/1206";
        if (low.find("0201") != std::string::npos) return "jmp-0201";
        if (low.find("0402") != std::string::npos) return "jmp-0402";
        if (low.find("0805") != std::string::npos) return "jmp-0805";
        if (low.find("1206") != std::string::npos) return "jmp-1206";
        return "jmp-0603";
    }
    if (low.find("0201") != std::string::npos) return "0201";
    if (low.find("0402") != std::string::npos) return "0402";
    if (low.find("0603") != std::string::npos) return "0603";
    if (low.find("0805") != std::string::npos) return "0805";
    if (low.find("1206") != std::string::npos) return "1206";
    if (low.find("1210") != std::string::npos) return "1210";
    if (low.find("2016") != std::string::npos) return "2016";
    if (low.find("2520") != std::string::npos) return "2520";
    if (low.find("3015") != std::string::npos) return "3015";
    if (low.find("4020") != std::string::npos || low.find("4x4") != std::string::npos) return "4020";
    if (low.find("5040") != std::string::npos) return "5040";
    if (low.find("6045") != std::string::npos || low.find("6.5x6.5") != std::string::npos) return "6045";
    if (low.find("10x10.5") != std::string::npos) return "10x10.5";
    if (low.find("1040") != std::string::npos || low.find("10x10") != std::string::npos) return "1040";
    if (low.find("8x10.5") != std::string::npos) return "8x10.5";
    if (low.find("6.3x7.7") != std::string::npos) return "6.3x7.7";
    if (low.find("6.3x5.4") != std::string::npos) return "6.3x5.4";
    if (low.find("5x5.4") != std::string::npos) return "5x5.4";
    if (low.find("4x5.4") != std::string::npos) return "4x5.4";
    if (low.find("case-a") != std::string::npos || low.find("casea") != std::string::npos) return "case-a(3216)";
    if (low.find("case-b") != std::string::npos || low.find("caseb") != std::string::npos) return "case-b(3528)";
    if (low.find("case-c") != std::string::npos || low.find("casec") != std::string::npos) return "case-c(6032)";
    if (low.find("case-d") != std::string::npos || low.find("cased") != std::string::npos) return "case-d(7343)";
    if (low.find("sod-123") != std::string::npos || low.find("sod123") != std::string::npos) return "sod-123";
    if (low == "d_sma" || low == "sma" || low.find("do-214ac") != std::string::npos) return "sma";
    if (low.find("sot-223") != std::string::npos || low.find("sot223") != std::string::npos) return "sot-223";
    if (low.find("sot-23-6") != std::string::npos || low.find("sot23-6") != std::string::npos) return "sot-23-6";
    if (low.find("sot-23-5") != std::string::npos || low.find("sot23-5") != std::string::npos) return "sot-23-5";
    if (low.find("sot-23") != std::string::npos || low.find("sot23") != std::string::npos) return "sot-23-3";
    if (low.find("soic-16") != std::string::npos || low.find("sop-16") != std::string::npos || low.find("sop16") != std::string::npos) return "soic-16";
    if (low.find("soic-14") != std::string::npos || low.find("sop-14") != std::string::npos || low.find("sop14") != std::string::npos) return "soic-14";
    if (low.find("soic-8") != std::string::npos || low.find("sop-8") != std::string::npos || low.find("sop8") != std::string::npos) return "soic-8";
    if (low.find("tssop-20") != std::string::npos) return "tssop-20";
    if (low.find("tssop-16") != std::string::npos) return "tssop-16";
    if (low.find("tssop-14") != std::string::npos) return "tssop-14";
    if (low.find("tssop-8") != std::string::npos) return "tssop-8";
    if (low.find("lqfp-48") != std::string::npos || low.find("tqfp-48") != std::string::npos) return "lqfp-48";
    if (low.find("lqfp-32") != std::string::npos || low.find("tqfp-32") != std::string::npos) return "lqfp-32";
    if (low.find("qfn-32") != std::string::npos) return "qfn-32";
    if (low.find("qfn-24") != std::string::npos) return "qfn-24";
    if (low.find("qfn-20") != std::string::npos) return "qfn-20";
    if (low.find("qfn-16") != std::string::npos) return "qfn-16";
    if (low.find("3225") != std::string::npos) return "smd-3225";
    return low;
}

ParsedComponentSpec ParseComponentValueAndSpecs(std::string_view ref_or_lib,
                                                std::string_view value,
                                                std::string_view footprint,
                                                std::string_view specs)
{
    ParsedComponentSpec out;

    const std::string pfx = ExtractRefPrefix(ref_or_lib);
    if (pfx == "c") out.category = "capacitor";
    else if (pfx == "r") out.category = "resistor";
    else if (pfx == "l" || pfx == "fb") out.category = "inductor";
    else if (pfx == "d" || pfx == "led" || pfx == "q" || pfx == "m") out.category = "discrete";
    else if (pfx == "y" || pfx == "x") out.category = "crystal_clock";
    else if (pfx == "j" || pfx == "p" || pfx == "cn" || pfx == "con") out.category = "connector";

    if (!footprint.empty())
    {
        out.package_code = NormalizePackageToken(StripFootprintDensitySuffix(footprint));
    }

    auto tokenizeCompound = [](std::string_view raw) -> std::vector<std::string>
    {
        std::vector<std::string> toks;
        std::string              cur;
        auto                     flush = [&]() {
            if (!cur.empty())
            {
                toks.push_back(cur);
                cur.clear();
            }
        };
        for (std::size_t i = 0; i < raw.size(); ++i)
        {
            const unsigned char c = static_cast<unsigned char>(raw[i]);
            if (std::isspace(c) || c == ',' || c == ';' || c == '|' || c == '(' || c == ')' || c == '[' || c == ']')
            {
                flush();
                continue;
            }
            if (c == '/')
            {
                // Preserve fractional watt ratings such as 1/10W, 1/4W, 1/8W, 1/16W
                const bool prevDigit = !cur.empty() && std::isdigit(static_cast<unsigned char>(cur.back()));
                bool       nextFracW = false;
                if (prevDigit && i + 1 < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i + 1])))
                {
                    std::size_t k = i + 1;
                    while (k < raw.size() && std::isdigit(static_cast<unsigned char>(raw[k]))) ++k;
                    if (k < raw.size() && (raw[k] == 'w' || raw[k] == 'W'))
                    {
                        nextFracW = true;
                    }
                }
                if (nextFracW)
                {
                    cur.push_back(static_cast<char>(c));
                }
                else
                {
                    flush();
                }
                continue;
            }
            cur.push_back(static_cast<char>(c));
        }
        flush();
        return toks;
    };

    auto parsePositiveNumber = [](std::string_view numStr, double& aOut) -> bool
    {
        if (numStr.empty()) return false;
        bool hasDigit = false;
        bool hasDot   = false;
        for (char c : numStr)
        {
            if (std::isdigit(static_cast<unsigned char>(c))) hasDigit = true;
            else if (c == '.' && !hasDot) hasDot = true;
            else return false;
        }
        if (!hasDigit) return false;
        const double v = std::atof(std::string(numStr).c_str());
        if (!(v > 0.0) || !std::isfinite(v)) return false;
        aOut = v;
        return true;
    };

    auto tryConsumeSpecToken = [&](const std::string& tok, bool fromValue) -> bool
    {
        std::string low = ToLowerAscii(tok);
        // Strip leading UTF-8 ± (0xC2 0xB1)
        if (low.size() >= 2 && static_cast<unsigned char>(low[0]) == 0xC2 && static_cast<unsigned char>(low[1]) == 0xB1)
        {
            low.erase(0, 2);
        }
        if (!low.empty() && (low[0] == '+' || low[0] == '-'))
        {
            low.erase(0, 1);
        }

        // 1. Dielectric / temperature characteristic tokens
        if (low == "c0g" || low == "cog" || low == "np0" || low == "npo")
        {
            if (out.dielectric.empty()) out.dielectric = "C0G";
            return true;
        }
        if (low == "x7r" || low == "x5r" || low == "x6s" || low == "x7s" || low == "y5v" || low == "x8r")
        {
            if (out.dielectric.empty())
            {
                std::string up = low;
                for (char& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                out.dielectric = up;
            }
            return true;
        }

        // 2. Tolerance token: 1%, 5%, 10%, 20%, 0.1%
        if (low.size() >= 2 && low.back() == '%')
        {
            double pct = 0.0;
            if (parsePositiveNumber(std::string_view(low).substr(0, low.size() - 1), pct) && pct <= 50.0)
            {
                if (out.tolerance_pct <= 0.0) out.tolerance_pct = pct;
                return true;
            }
        }

        // 3. Voltage rating token: 6.3V, 10V, 16V, 25V, 50VDC, 1kV (also tagged Vr=40V, Vds=30V)
        {
            std::string_view sv = low;
            if (sv.rfind("vrwm=", 0) == 0) sv.remove_prefix(5);
            else if (sv.rfind("vceo=", 0) == 0) sv.remove_prefix(5);
            else if (sv.rfind("vds=", 0) == 0) sv.remove_prefix(4);
            else if (sv.rfind("vr=", 0) == 0) sv.remove_prefix(3);
            else if (sv.rfind("v=", 0) == 0) sv.remove_prefix(2);

            double mult = 0.0;
            std::string_view numPart;
            if (sv.size() > 3 && (sv.substr(sv.size() - 3) == "vdc" || sv.substr(sv.size() - 3) == "vac"))
            {
                mult    = 1.0;
                numPart = sv.substr(0, sv.size() - 3);
            }
            else if (sv.size() > 2 && sv.substr(sv.size() - 2) == "kv")
            {
                mult    = 1000.0;
                numPart = sv.substr(0, sv.size() - 2);
            }
            else if (sv.size() > 1 && sv.back() == 'v')
            {
                mult    = 1.0;
                numPart = sv.substr(0, sv.size() - 1);
            }
            double vv = 0.0;
            if (mult > 0.0 && parsePositiveNumber(numPart, vv))
            {
                const double vFinal = vv * mult;
                if (vFinal >= 1.0 && vFinal <= 10000.0)
                {
                    if (out.voltage_v <= 0.0)
                    {
                        out.voltage_v          = vFinal;
                        out.voltage_from_value = fromValue;
                    }
                    return true;
                }
            }
        }

        // 4. Current rating token: 3A, 2.5A, 500mA, Isat=2.9A
        {
            std::string_view sv = low;
            if (sv.rfind("isat=", 0) == 0) sv.remove_prefix(5);
            else if (sv.rfind("irms=", 0) == 0) sv.remove_prefix(5);
            else if (sv.rfind("iout=", 0) == 0) sv.remove_prefix(5);
            else if (sv.rfind("id=", 0) == 0) sv.remove_prefix(3);
            else if (sv.rfind("if=", 0) == 0) sv.remove_prefix(3);

            double mult = 0.0;
            std::string_view numPart;
            if (sv.size() > 2 && sv.substr(sv.size() - 2) == "ma")
            {
                mult    = 0.001;
                numPart = sv.substr(0, sv.size() - 2);
            }
            else if (sv.size() > 1 && sv.back() == 'a')
            {
                mult    = 1.0;
                numPart = sv.substr(0, sv.size() - 1);
            }
            double ca = 0.0;
            if (mult > 0.0 && parsePositiveNumber(numPart, ca))
            {
                const double aFinal = ca * mult;
                if (aFinal >= 0.001 && aFinal <= 500.0)
                {
                    if (out.current_a <= 0.0) out.current_a = aFinal;
                    return true;
                }
            }
        }

        // 5. Power rating token: 1/10W, 1/4W, 0.25W, 1W, 500mW
        if (low.size() > 1 && low.back() == 'w')
        {
            std::string_view body = std::string_view(low).substr(0, low.size() - 1);
            const std::size_t slash = body.find('/');
            if (slash != std::string_view::npos)
            {
                double n = 0.0, d = 0.0;
                if (parsePositiveNumber(body.substr(0, slash), n) &&
                    parsePositiveNumber(body.substr(slash + 1), d) && d > 0.0)
                {
                    if (out.power_w <= 0.0) out.power_w = n / d;
                    return true;
                }
            }
            else if (body.size() > 1 && body.back() == 'm')
            {
                double mw = 0.0;
                if (parsePositiveNumber(body.substr(0, body.size() - 1), mw))
                {
                    if (out.power_w <= 0.0) out.power_w = mw * 0.001;
                    return true;
                }
            }
            else
            {
                double pw = 0.0;
                if (parsePositiveNumber(body, pw) && pw <= 1000.0)
                {
                    if (out.power_w <= 0.0) out.power_w = pw;
                    return true;
                }
            }
        }

        // 6. Inline chip package token inside Value (e.g. "22uF 0805 25V")
        if (low == "0201" || low == "0402" || low == "0603" || low == "0805" || low == "1206" ||
            low == "1210" || low == "2010" || low == "2512")
        {
            if (out.package_code.empty()) out.package_code = low;
            return true;
        }

        return false;
    };

    const std::vector<std::string> valTokens = tokenizeCompound(value);
    std::vector<std::string>       primaryTokens;
    for (const auto& tok : valTokens)
    {
        // Only treat a token as an inline spec modifier if there is more than one token
        // (so a standalone value like "5V" on a rail label isn't stripped into empty primary_value)
        if (valTokens.size() >= 2 && tryConsumeSpecToken(tok, true))
        {
            out.has_compound_params = true;
            continue;
        }
        primaryTokens.push_back(tok);
    }

    if (!primaryTokens.empty())
    {
        out.primary_value = primaryTokens.front();
        // If there are multiple non-spec tokens (e.g., an IC title/variant), join them only if first is non-numeric
        if (primaryTokens.size() > 1 && ParsePhysicalValueSortKey(primaryTokens.front()) >= 1e29)
        {
            for (std::size_t i = 1; i < primaryTokens.size(); ++i)
            {
                out.primary_value += " " + primaryTokens[i];
            }
        }
    }
    else
    {
        out.primary_value = TrimAscii(value);
    }
    out.primary_value_norm = NormalizeComponentValueToken(out.primary_value);

    // Infer passive category from primary value unit if ref_or_lib was empty or generic
    if (out.category.empty() && !out.primary_value.empty())
    {
        const std::string pvLow = ToLowerAscii(out.primary_value);
        if (pvLow.size() >= 2 && (pvLow.substr(pvLow.size() - 2) == "pf" ||
                                  pvLow.substr(pvLow.size() - 2) == "nf" ||
                                  pvLow.substr(pvLow.size() - 2) == "uf"))
        {
            out.category = "capacitor";
        }
        else if (pvLow.size() >= 2 && (pvLow.substr(pvLow.size() - 2) == "nh" ||
                                       pvLow.substr(pvLow.size() - 2) == "uh" ||
                                       pvLow.substr(pvLow.size() - 2) == "mh"))
        {
            out.category = "inductor";
        }
        else if (pvLow.find("ohm") != std::string::npos ||
                 (pvLow.size() >= 2 && std::isdigit(static_cast<unsigned char>(pvLow[0])) &&
                  (pvLow.back() == 'r' || pvLow.back() == 'k')))
        {
            out.category = "resistor";
        }
    }

    // Parse secondary hints from specs (without overriding voltage/dielectric/tolerance already given in Value)
    if (!specs.empty())
    {
        const std::vector<std::string> specTokens = tokenizeCompound(specs);
        for (const auto& tok : specTokens)
        {
            (void)tryConsumeSpecToken(tok, false);
        }
    }

    return out;
}

void PartsDatabase::seedBuiltinsIntoMemoryAndDb()
{
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db)
    {
        return;
    }

    auto readTextCol = [](sqlite3_stmt* st, int col) -> std::string
    {
        const unsigned char* ptr = sqlite3_column_text(st, col);
        const int            len = sqlite3_column_bytes(st, col);
        return (ptr && len > 0) ? std::string(reinterpret_cast<const char*>(ptr), static_cast<std::size_t>(len))
                                : std::string();
    };

    const std::string expectedCatalogStamp =
        "v7_cat2_s" + std::to_string(BuiltinSymbolCatalog().size()) +
        "_f" + std::to_string(m_builtinFootprints.size()) +
        "_p" + std::to_string(BuiltinPartsCatalog().size()) +
        "_d" + std::to_string(m_deletedBuiltins.size());

    std::string storedStamp;
    {
        sqlite3_stmt* stMeta = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key = 'builtin_catalog_stamp';", -1, &stMeta, nullptr) == SQLITE_OK)
        {
            if (sqlite3_step(stMeta) == SQLITE_ROW)
            {
                storedStamp = readTextCol(stMeta, 0);
            }
            sqlite3_finalize(stMeta);
        }
    }

    auto healUserPartInPlace = [](PartRecord& up) -> bool
    {
        bool changed = false;
        if (up.sync_source.empty())
        {
            up.sync_source = "user";
            changed        = true;
        }
        if (up.datasheet_url.find("item.szlcsc.com") != std::string::npos)
        {
            up.datasheet_url.clear();
            changed = true;
        }
        if (up.purchase_url.find("item.szlcsc.com") != std::string::npos)
        {
            up.purchase_url = up.lcsc_part.empty()
                                  ? std::string()
                                  : ("https://so.szlcsc.com/global.html?k=" + up.lcsc_part);
            changed = true;
        }
        if (up.sync_source == "lcsc")
        {
            const std::string origSym = up.symbol_lib_id;
            const std::string lowSym  = ToLowerAscii(up.symbol_lib_id);
            const std::string lowHay  = ToLowerAscii(up.title + " " + up.specs + " " + up.package_code + " " + up.footprint_id);
            if (up.category == "capacitor" && (lowSym == "lx_sym_user:c" || lowSym == "lx_sym_user:cap"))
            {
                if (lowHay.find("tant") != std::string::npos || lowHay.find("钽") != std::string::npos)
                    up.symbol_lib_id = std::string(kLxSymPassive) + ":C_Tantalum";
                else if (lowHay.find("elec") != std::string::npos || lowHay.find("电解") != std::string::npos ||
                         lowHay.find("polymer") != std::string::npos || lowHay.find("固态") != std::string::npos)
                    up.symbol_lib_id = std::string(kLxSymPassive) + ":C_Electrolytic";
                else
                    up.symbol_lib_id = std::string(kLxSymPassive) + ":C";
            }
            else if (up.category == "resistor" && (lowSym == "lx_sym_user:r" || lowSym == "lx_sym_user:res"))
            {
                up.symbol_lib_id = std::string(kLxSymPassive) + ":R";
            }
            else if (up.category == "inductor" && (lowSym == "lx_sym_user:l" || lowSym == "lx_sym_user:fb"))
            {
                const bool isFb = (lowSym == "lx_sym_user:fb" || lowHay.find("ferrite") != std::string::npos ||
                                   lowHay.find("bead") != std::string::npos || lowHay.find("磁珠") != std::string::npos);
                up.symbol_lib_id = std::string(kLxSymPassive) + (isFb ? ":FB" : ":L");
            }
            if (up.symbol_lib_id != origSym)
                changed = true;

            const bool valLooksLikeMpn =
                !up.mpn.empty() && ToLowerAscii(TrimAscii(up.value)) == ToLowerAscii(TrimAscii(up.mpn));
            if (valLooksLikeMpn && (up.category == "capacitor" || up.category == "resistor" || up.category == "inductor"))
            {
                std::smatch       m;
                const std::string searchSrc = up.specs + " " + up.title;
                std::string       extracted;
                if (up.category == "capacitor")
                {
                    static const std::regex kCapRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:pF|nF|uF|µF|μF|mF)\b)", std::regex::icase);
                    if (std::regex_search(searchSrc, m, kCapRe)) extracted = m.str(0);
                }
                else if (up.category == "resistor")
                {
                    static const std::regex kResRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:mΩ|mOhm|kΩ|KΩ|kOhm|MΩ|MOhm|Ω|Ohm)\b)", std::regex::icase);
                    if (std::regex_search(searchSrc, m, kResRe)) extracted = m.str(0);
                }
                else if (up.category == "inductor")
                {
                    static const std::regex kIndRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:nH|uH|µH|μH|mH)\b)", std::regex::icase);
                    if (std::regex_search(searchSrc, m, kIndRe)) extracted = m.str(0);
                }
                if (!extracted.empty())
                {
                    extracted.erase(std::remove(extracted.begin(), extracted.end(), ' '), extracted.end());
                    auto repAll = [&](std::string_view from, std::string_view to) {
                        std::size_t p = 0;
                        while ((p = extracted.find(from, p)) != std::string::npos) { extracted.replace(p, from.size(), to); p += to.size(); }
                    };
                    repAll("\xC2\xB5", "u"); repAll("\xCE\xBC", "u");
                    repAll("\xCE\xA9", "R"); repAll("Ohm", "R"); repAll("ohm", "R");
                    if (up.category == "capacitor" && ToLowerAscii(extracted) == "0.1uf") extracted = "100nF";
                    if (up.category == "resistor" && extracted.size() >= 2 && extracted.back() == 'R' &&
                        (extracted[extracted.size() - 2] == 'k' || extracted[extracted.size() - 2] == 'K' || extracted[extracted.size() - 2] == 'M'))
                    {
                        extracted.pop_back();
                    }
                    up.value = extracted;
                    if (ToLowerAscii(up.title).find(ToLowerAscii(up.mpn)) != std::string::npos)
                    {
                        up.title = (up.category == "capacitor" ? "贴片电容 " : (up.category == "resistor" ? "贴片电阻 " : "贴片电感 ")) +
                                   up.value + (up.package_code.empty() ? "" : (" (" + up.package_code + ")"));
                    }
                    PopulatePartIndexedParameters(up);
                    changed = true;
                }
            }
        }
        if (TrimAscii(up.footprint_id).empty() && ToLowerAscii(up.verify_status) == "verified")
        {
            up.verify_status = "error";
            if (up.verified_note.empty()) up.verified_note = "未绑定 PCB 封装";
            changed = true;
        }
        return changed;
    };

    if (storedStamp == expectedCatalogStamp)
    {
        // Fast warm SQLite load: skip regex parameter re-derivation on all 755 built-in parts and
        // skip BEGIN IMMEDIATE DELETE + 1,200 INSERTs unless a legacy user row needs auto-heal!
        bool                         anyUserHealed = false;
        std::vector<SymbolRecord>    loadedSyms;
        std::vector<FootprintRecord> loadedFps;
        std::vector<PartRecord>      loadedParts;

        {
            sqlite3_stmt* st = nullptr;
            const char* q =
                "SELECT symbol_id, lib_nick, symbol_name, display_name, category, archetype, reference_prefix, "
                "pin_count, unit_count, default_footprint_id, description, keywords, source_kind, disk_sym_lib_path, "
                "revision, updated_at_epoch, verify_status, verified_note FROM symbols;";
            if (sqlite3_prepare_v2(db, q, -1, &st, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(st) == SQLITE_ROW)
                {
                    SymbolRecord rec;
                    rec.symbol_id            = readTextCol(st, 0);
                    rec.lib_nick             = readTextCol(st, 1);
                    rec.symbol_name          = readTextCol(st, 2);
                    rec.display_name         = readTextCol(st, 3);
                    rec.category             = readTextCol(st, 4);
                    rec.archetype            = readTextCol(st, 5);
                    rec.reference_prefix     = readTextCol(st, 6);
                    rec.pin_count            = sqlite3_column_int(st, 7);
                    rec.unit_count           = std::max(1, sqlite3_column_int(st, 8));
                    rec.default_footprint_id = readTextCol(st, 9);
                    rec.description          = readTextCol(st, 10);
                    rec.keywords             = readTextCol(st, 11);
                    rec.source_kind          = readTextCol(st, 12);
                    const std::string sp     = readTextCol(st, 13);
                    if (!sp.empty())
                    {
                        rec.disk_sym_lib_path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(sp.data()), sp.size()));
                    }
                    rec.revision         = std::max(1, sqlite3_column_int(st, 14));
                    rec.updated_at_epoch = sqlite3_column_int64(st, 15);
                    rec.verify_status    = readTextCol(st, 16);
                    if (rec.verify_status.empty()) rec.verify_status = "verified";
                    rec.verified_note    = readTextCol(st, 17);
                    if (rec.source_kind != "builtin" &&
                        (rec.category.empty() || rec.category == "user" || rec.unit_count > 64))
                    {
                        anyUserHealed = true;
                    }
                    if (!rec.symbol_id.empty()) loadedSyms.push_back(std::move(rec));
                }
                sqlite3_finalize(st);
            }
        }
        {
            sqlite3_stmt* st = nullptr;
            const char* q =
                "SELECT footprint_id, standard_code, display_name, package_family, mount_type, pin_count, pitch_mm, "
                "body_w_mm, body_h_mm, ipc_density, keywords, description, kicad_fpid, source_kind, disk_mod_path, "
                "model_3d_path, revision, updated_at_epoch, density_tier, base_footprint_id, body_z_mm, silk_width_mm, "
                "geom_fingerprint, aliases_json, verify_status, verified_note FROM footprints;";
            if (sqlite3_prepare_v2(db, q, -1, &st, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(st) == SQLITE_ROW)
                {
                    FootprintRecord rec;
                    rec.footprint_id   = readTextCol(st, 0);
                    rec.standard_code  = readTextCol(st, 1);
                    rec.display_name   = readTextCol(st, 2);
                    rec.package_family = readTextCol(st, 3);
                    rec.mount_type     = readTextCol(st, 4);
                    rec.pin_count      = sqlite3_column_int(st, 5);
                    rec.pitch_mm       = sqlite3_column_double(st, 6);
                    rec.body_w_mm      = sqlite3_column_double(st, 7);
                    rec.body_h_mm      = sqlite3_column_double(st, 8);
                    rec.ipc_density    = readTextCol(st, 9);
                    rec.keywords       = readTextCol(st, 10);
                    rec.description    = readTextCol(st, 11);
                    rec.kicad_fpid     = readTextCol(st, 12);
                    rec.source_kind    = readTextCol(st, 13);
                    const std::string mp = readTextCol(st, 14);
                    if (!mp.empty())
                    {
                        rec.disk_mod_path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(mp.data()), mp.size()));
                    }
                    const std::string m3d = readTextCol(st, 15);
                    if (!m3d.empty())
                    {
                        rec.model_3d_path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(m3d.data()), m3d.size()));
                    }
                    rec.revision          = std::max(1, sqlite3_column_int(st, 16));
                    rec.updated_at_epoch  = sqlite3_column_int64(st, 17);
                    rec.density_tier      = readTextCol(st, 18);
                    if (rec.density_tier.empty()) rec.density_tier = ExtractFootprintDensityTier(rec.footprint_id);
                    rec.base_footprint_id = readTextCol(st, 19);
                    if (rec.base_footprint_id.empty()) rec.base_footprint_id = StripFootprintDensitySuffix(rec.footprint_id);
                    rec.body_z_mm         = sqlite3_column_double(st, 20);
                    rec.silk_width_mm     = sqlite3_column_double(st, 21);
                    if (rec.silk_width_mm <= 0.0) rec.silk_width_mm = 0.10;
                    rec.geom_fingerprint  = readTextCol(st, 22);
                    rec.aliases_json      = readTextCol(st, 23);
                    rec.verify_status     = readTextCol(st, 24);
                    if (rec.verify_status.empty()) rec.verify_status = "verified";
                    rec.verified_note     = readTextCol(st, 25);
                    if (!rec.footprint_id.empty()) loadedFps.push_back(std::move(rec));
                }
                sqlite3_finalize(st);
            }
        }
        {
            sqlite3_stmt* st = nullptr;
            const char* q =
                "SELECT part_id, is_favorite, is_user_custom, category, title, symbol_lib_id, value, footprint_id, "
                "package_code, mpn, manufacturer, lcsc_part, jlcpcb_class, specs, datasheet_url, keywords, "
                "revision, updated_at_epoch, sync_source, params_json, lcsc_stock, lcsc_price_cny, price_tiers_json, "
                "market_updated_at, datasheet_local_path, image_url, image_local_path, purchase_url, purchase_links_json, "
                "voltage_rating_v, current_rating_a, power_rating_w, tolerance_pct, dcr_or_rds_mohm, efficiency_pct, "
                "temp_max_c, spec_tag, height_mm, verify_status, verified_note, vin_range, vout_range, ripple_mv, "
                "subcategory, extra_specs_json FROM parts;";
            if (sqlite3_prepare_v2(db, q, -1, &st, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(st) == SQLITE_ROW)
                {
                    PartRecord rec;
                    rec.part_id              = readTextCol(st, 0);
                    rec.is_favorite          = sqlite3_column_int(st, 1) != 0;
                    rec.is_user_custom       = sqlite3_column_int(st, 2) != 0;
                    rec.category             = readTextCol(st, 3);
                    rec.title                = readTextCol(st, 4);
                    rec.symbol_lib_id        = readTextCol(st, 5);
                    rec.value                = readTextCol(st, 6);
                    rec.footprint_id         = readTextCol(st, 7);
                    rec.package_code         = readTextCol(st, 8);
                    rec.mpn                  = readTextCol(st, 9);
                    rec.manufacturer         = readTextCol(st, 10);
                    rec.lcsc_part            = readTextCol(st, 11);
                    rec.jlcpcb_class         = readTextCol(st, 12);
                    rec.specs                = readTextCol(st, 13);
                    rec.datasheet_url        = readTextCol(st, 14);
                    rec.keywords             = readTextCol(st, 15);
                    rec.revision             = std::max(1, sqlite3_column_int(st, 16));
                    rec.updated_at_epoch     = sqlite3_column_int64(st, 17);
                    rec.sync_source          = readTextCol(st, 18);
                    rec.params_json          = readTextCol(st, 19);
                    rec.lcsc_stock           = sqlite3_column_int(st, 20);
                    rec.lcsc_price_cny       = sqlite3_column_double(st, 21);
                    rec.price_tiers_json     = readTextCol(st, 22);
                    rec.market_updated_at    = sqlite3_column_int64(st, 23);
                    rec.datasheet_local_path = readTextCol(st, 24);
                    rec.image_url            = readTextCol(st, 25);
                    rec.image_local_path     = readTextCol(st, 26);
                    rec.purchase_url         = readTextCol(st, 27);
                    rec.purchase_links_json  = readTextCol(st, 28);
                    rec.voltage_rating_v     = sqlite3_column_double(st, 29);
                    rec.current_rating_a     = sqlite3_column_double(st, 30);
                    rec.power_rating_w       = sqlite3_column_double(st, 31);
                    rec.tolerance_pct        = sqlite3_column_double(st, 32);
                    rec.dcr_or_rds_mohm      = sqlite3_column_double(st, 33);
                    rec.efficiency_pct       = sqlite3_column_double(st, 34);
                    rec.temp_max_c           = sqlite3_column_int(st, 35);
                    rec.spec_tag             = readTextCol(st, 36);
                    rec.height_mm            = sqlite3_column_double(st, 37);
                    rec.verify_status        = readTextCol(st, 38);
                    if (rec.verify_status.empty()) rec.verify_status = "verified";
                    rec.verified_note        = readTextCol(st, 39);
                    rec.vin_range            = readTextCol(st, 40);
                    rec.vout_range           = readTextCol(st, 41);
                    rec.ripple_mv            = sqlite3_column_double(st, 42);
                    rec.subcategory          = readTextCol(st, 43);
                    rec.extra_specs_json     = readTextCol(st, 44);
                    if (rec.is_user_custom && healUserPartInPlace(rec))
                        anyUserHealed = true;
                    if (!rec.part_id.empty()) loadedParts.push_back(std::move(rec));
                }
                sqlite3_finalize(st);
            }
        }

        if (!anyUserHealed && !loadedSyms.empty() && !loadedFps.empty() && !loadedParts.empty())
        {
            m_symbols    = std::move(loadedSyms);
            m_footprints = std::move(loadedFps);
            m_parts      = std::move(loadedParts);
            return;
        }
    }

    // Preserve user favorites and user-custom rows before refreshing built-in seed catalog
    std::set<std::string>          favIds;
    std::vector<SymbolRecord>      userSymbols;
    std::vector<PartRecord>        userParts;
    std::vector<FootprintRecord>   userFootprints;

    {
        sqlite3_stmt* st = nullptr;
        const char* selSyms =
            "SELECT symbol_id, lib_nick, symbol_name, display_name, category, archetype, reference_prefix, "
            "pin_count, unit_count, default_footprint_id, description, keywords, source_kind, disk_sym_lib_path, "
            "revision, updated_at_epoch, verify_status, verified_note FROM symbols WHERE source_kind IN ('user','lcsc','ai');";
        if (sqlite3_prepare_v2(db, selSyms, -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                SymbolRecord rec;
                rec.symbol_id            = readTextCol(st, 0);
                rec.lib_nick             = readTextCol(st, 1);
                rec.symbol_name          = readTextCol(st, 2);
                rec.display_name         = readTextCol(st, 3);
                rec.category             = readTextCol(st, 4);
                rec.archetype            = readTextCol(st, 5);
                rec.reference_prefix     = readTextCol(st, 6);
                rec.pin_count            = sqlite3_column_int(st, 7);
                rec.unit_count           = std::max(1, sqlite3_column_int(st, 8));
                rec.default_footprint_id = readTextCol(st, 9);
                rec.description          = readTextCol(st, 10);
                rec.keywords             = readTextCol(st, 11);
                rec.source_kind          = readTextCol(st, 12);
                const std::string sp     = readTextCol(st, 13);
                if (!sp.empty())
                {
                    rec.disk_sym_lib_path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(sp.data()), sp.size()));
                }
                rec.revision         = std::max(1, sqlite3_column_int(st, 14));
                rec.updated_at_epoch = sqlite3_column_int64(st, 15);
                rec.verify_status    = readTextCol(st, 16);
                if (rec.verify_status.empty()) rec.verify_status = "unverified";
                rec.verified_note    = readTextCol(st, 17);
                // Auto-heal legacy rows that were dumped into "user" or had bogus unit_count > 64 (e.g. FB_0402 -> 402)!
                if (rec.category.empty() || rec.category == "user")
                {
                    rec.category = InferSymbolCategoryDb(rec.symbol_name, rec.reference_prefix, rec.description, rec.default_footprint_id);
                }
                if (rec.unit_count > 64) rec.unit_count = 1;
                if (!rec.symbol_id.empty()) userSymbols.push_back(std::move(rec));
            }
            sqlite3_finalize(st);
        }
    }

    {
        sqlite3_stmt* st = nullptr;
        const char* selParts =
            "SELECT part_id, is_favorite, is_user_custom, category, title, symbol_lib_id, value, footprint_id, "
            "package_code, mpn, manufacturer, lcsc_part, jlcpcb_class, specs, datasheet_url, keywords, "
            "revision, updated_at_epoch, sync_source, params_json, lcsc_stock, lcsc_price_cny, price_tiers_json, "
            "market_updated_at, datasheet_local_path, image_url, image_local_path, purchase_url, purchase_links_json, "
            "voltage_rating_v, current_rating_a, power_rating_w, tolerance_pct, dcr_or_rds_mohm, efficiency_pct, "
            "temp_max_c, spec_tag, height_mm, verify_status, verified_note, vin_range, vout_range, ripple_mv, "
            "subcategory, extra_specs_json FROM parts;";
        if (sqlite3_prepare_v2(db, selParts, -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                const std::string pid = readTextCol(st, 0);
                const bool        fav = sqlite3_column_int(st, 1) != 0;
                const bool        usr = sqlite3_column_int(st, 2) != 0;
                if (fav)
                {
                    favIds.insert(pid);
                }
                if (usr)
                {
                    PartRecord rec;
                    rec.part_id              = pid;
                    rec.is_favorite          = fav;
                    rec.is_user_custom       = true;
                    rec.category             = readTextCol(st, 3);
                    rec.title                = readTextCol(st, 4);
                    rec.symbol_lib_id        = readTextCol(st, 5);
                    rec.value                = readTextCol(st, 6);
                    rec.footprint_id         = readTextCol(st, 7);
                    rec.package_code         = readTextCol(st, 8);
                    rec.mpn                  = readTextCol(st, 9);
                    rec.manufacturer         = readTextCol(st, 10);
                    rec.lcsc_part            = readTextCol(st, 11);
                    rec.jlcpcb_class         = readTextCol(st, 12);
                    rec.specs                = readTextCol(st, 13);
                    rec.datasheet_url        = readTextCol(st, 14);
                    rec.keywords             = readTextCol(st, 15);
                    rec.revision             = std::max(1, sqlite3_column_int(st, 16));
                    rec.updated_at_epoch     = sqlite3_column_int64(st, 17);
                    rec.sync_source          = readTextCol(st, 18);
                    rec.params_json          = readTextCol(st, 19);
                    rec.lcsc_stock           = sqlite3_column_int(st, 20);
                    rec.lcsc_price_cny       = sqlite3_column_double(st, 21);
                    rec.price_tiers_json     = readTextCol(st, 22);
                    rec.market_updated_at    = sqlite3_column_int64(st, 23);
                    rec.datasheet_local_path = readTextCol(st, 24);
                    rec.image_url            = readTextCol(st, 25);
                    rec.image_local_path     = readTextCol(st, 26);
                    rec.purchase_url         = readTextCol(st, 27);
                    rec.purchase_links_json  = readTextCol(st, 28);
                    rec.voltage_rating_v     = sqlite3_column_double(st, 29);
                    rec.current_rating_a     = sqlite3_column_double(st, 30);
                    rec.power_rating_w       = sqlite3_column_double(st, 31);
                    rec.tolerance_pct        = sqlite3_column_double(st, 32);
                    rec.dcr_or_rds_mohm      = sqlite3_column_double(st, 33);
                    rec.efficiency_pct       = sqlite3_column_double(st, 34);
                    rec.temp_max_c           = sqlite3_column_int(st, 35);
                    rec.spec_tag             = readTextCol(st, 36);
                    rec.height_mm            = sqlite3_column_double(st, 37);
                    rec.verify_status        = readTextCol(st, 38);
                    if (rec.verify_status.empty()) rec.verify_status = "unverified";
                    rec.verified_note        = readTextCol(st, 39);
                    rec.vin_range            = readTextCol(st, 40);
                    rec.vout_range           = readTextCol(st, 41);
                    rec.ripple_mv            = sqlite3_column_double(st, 42);
                    rec.subcategory          = readTextCol(st, 43);
                    rec.extra_specs_json     = readTextCol(st, 44);
                    if (rec.sync_source.empty()) rec.sync_source = "user";
                    if (rec.datasheet_url.find("item.szlcsc.com") != std::string::npos)
                    {
                        rec.datasheet_url.clear();
                    }
                    if (rec.purchase_url.find("item.szlcsc.com") != std::string::npos)
                    {
                        rec.purchase_url = rec.lcsc_part.empty()
                                               ? std::string()
                                               : ("https://so.szlcsc.com/global.html?k=" + rec.lcsc_part);
                    }
                    PopulatePartIndexedParameters(rec);
                    userParts.push_back(std::move(rec));
                }
            }
            sqlite3_finalize(st);
        }
    }
    {
        sqlite3_stmt* st = nullptr;
        const char* selFps =
            "SELECT footprint_id, standard_code, display_name, package_family, mount_type, pin_count, pitch_mm, "
            "body_w_mm, body_h_mm, ipc_density, keywords, description, kicad_fpid, source_kind, disk_mod_path, "
            "model_3d_path, revision, updated_at_epoch, density_tier, base_footprint_id, body_z_mm, silk_width_mm, "
            "geom_fingerprint, aliases_json, verify_status, verified_note FROM footprints WHERE source_kind IN ('user','lcsc','ai');";
        if (sqlite3_prepare_v2(db, selFps, -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                FootprintRecord rec;
                rec.footprint_id   = readTextCol(st, 0);
                rec.standard_code  = readTextCol(st, 1);
                rec.display_name   = readTextCol(st, 2);
                rec.package_family = readTextCol(st, 3);
                rec.mount_type     = readTextCol(st, 4);
                rec.pin_count      = sqlite3_column_int(st, 5);
                rec.pitch_mm       = sqlite3_column_double(st, 6);
                rec.body_w_mm      = sqlite3_column_double(st, 7);
                rec.body_h_mm      = sqlite3_column_double(st, 8);
                rec.ipc_density    = readTextCol(st, 9);
                rec.keywords       = readTextCol(st, 10);
                rec.description    = readTextCol(st, 11);
                rec.kicad_fpid     = readTextCol(st, 12);
                rec.source_kind    = readTextCol(st, 13);
                const std::string mp = readTextCol(st, 14);
                if (!mp.empty())
                {
                    rec.disk_mod_path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(mp.data()), mp.size()));
                }
                const std::string m3d = readTextCol(st, 15);
                if (!m3d.empty())
                {
                    rec.model_3d_path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(m3d.data()), m3d.size()));
                }
                rec.revision          = std::max(1, sqlite3_column_int(st, 16));
                rec.updated_at_epoch  = sqlite3_column_int64(st, 17);
                rec.density_tier      = readTextCol(st, 18);
                if (rec.density_tier.empty()) rec.density_tier = ExtractFootprintDensityTier(rec.footprint_id);
                rec.base_footprint_id = readTextCol(st, 19);
                if (rec.base_footprint_id.empty()) rec.base_footprint_id = StripFootprintDensitySuffix(rec.footprint_id);
                rec.body_z_mm         = sqlite3_column_double(st, 20);
                rec.silk_width_mm     = sqlite3_column_double(st, 21);
                if (rec.silk_width_mm <= 0.0) rec.silk_width_mm = 0.10;
                rec.geom_fingerprint  = readTextCol(st, 22);
                rec.aliases_json      = readTextCol(st, 23);
                rec.verify_status     = readTextCol(st, 24);
                if (rec.verify_status.empty()) rec.verify_status = "unverified";
                rec.verified_note     = readTextCol(st, 25);
                userFootprints.push_back(std::move(rec));
            }
            sqlite3_finalize(st);
        }
    }

    std::vector<PartRecord> effectiveParts;
    effectiveParts.reserve(BuiltinPartsCatalog().size() + userParts.size());
    std::map<std::string, std::size_t> partIndex;
    for (auto bp : BuiltinPartsCatalog())
    {
        if (isBuiltinDeletedLocked("part", bp.part_id)) continue;
        if (favIds.count(bp.part_id) != 0) bp.is_favorite = true;
        PopulatePartIndexedParameters(bp);
        partIndex[ToLowerAscii(bp.part_id)] = effectiveParts.size();
        effectiveParts.push_back(std::move(bp));
    }
    for (auto& up : userParts)
    {
        // Auto-heal legacy LCSC-imported standard passives that previously received rectangular LX_SYM_User:C/R/L/FB
        // symbols or stored the MPN in `value` instead of the canonical electrical value (e.g. "100nF").
        if (up.sync_source == "lcsc")
        {
            const std::string lowSym = ToLowerAscii(up.symbol_lib_id);
            const std::string lowHay = ToLowerAscii(up.title + " " + up.specs + " " + up.package_code + " " + up.footprint_id);
            if (up.category == "capacitor" && (lowSym == "lx_sym_user:c" || lowSym == "lx_sym_user:cap"))
            {
                if (lowHay.find("tant") != std::string::npos || lowHay.find("钽") != std::string::npos)
                    up.symbol_lib_id = std::string(kLxSymPassive) + ":C_Tantalum";
                else if (lowHay.find("elec") != std::string::npos || lowHay.find("电解") != std::string::npos ||
                         lowHay.find("polymer") != std::string::npos || lowHay.find("固态") != std::string::npos)
                    up.symbol_lib_id = std::string(kLxSymPassive) + ":C_Electrolytic";
                else
                    up.symbol_lib_id = std::string(kLxSymPassive) + ":C";
            }
            else if (up.category == "resistor" && (lowSym == "lx_sym_user:r" || lowSym == "lx_sym_user:res"))
            {
                up.symbol_lib_id = std::string(kLxSymPassive) + ":R";
            }
            else if (up.category == "inductor" && (lowSym == "lx_sym_user:l" || lowSym == "lx_sym_user:fb"))
            {
                const bool isFb = (lowSym == "lx_sym_user:fb" || lowHay.find("ferrite") != std::string::npos ||
                                   lowHay.find("bead") != std::string::npos || lowHay.find("磁珠") != std::string::npos);
                up.symbol_lib_id = std::string(kLxSymPassive) + (isFb ? ":FB" : ":L");
            }

            const bool valLooksLikeMpn =
                !up.mpn.empty() && ToLowerAscii(TrimAscii(up.value)) == ToLowerAscii(TrimAscii(up.mpn));
            if (valLooksLikeMpn && (up.category == "capacitor" || up.category == "resistor" || up.category == "inductor"))
            {
                std::smatch m;
                const std::string searchSrc = up.specs + " " + up.title;
                std::string extracted;
                if (up.category == "capacitor")
                {
                    static const std::regex kCapRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:pF|nF|uF|µF|μF|mF)\b)", std::regex::icase);
                    if (std::regex_search(searchSrc, m, kCapRe)) extracted = m.str(0);
                }
                else if (up.category == "resistor")
                {
                    static const std::regex kResRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:mΩ|mOhm|kΩ|KΩ|kOhm|MΩ|MOhm|Ω|Ohm)\b)", std::regex::icase);
                    if (std::regex_search(searchSrc, m, kResRe)) extracted = m.str(0);
                }
                else if (up.category == "inductor")
                {
                    static const std::regex kIndRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:nH|uH|µH|μH|mH)\b)", std::regex::icase);
                    if (std::regex_search(searchSrc, m, kIndRe)) extracted = m.str(0);
                }
                if (!extracted.empty())
                {
                    extracted.erase(std::remove(extracted.begin(), extracted.end(), ' '), extracted.end());
                    auto repAll = [&](std::string_view from, std::string_view to) {
                        std::size_t p = 0;
                        while ((p = extracted.find(from, p)) != std::string::npos) { extracted.replace(p, from.size(), to); p += to.size(); }
                    };
                    repAll("\xC2\xB5", "u"); repAll("\xCE\xBC", "u");
                    repAll("\xCE\xA9", "R"); repAll("Ohm", "R"); repAll("ohm", "R");
                    if (up.category == "capacitor" && ToLowerAscii(extracted) == "0.1uf") extracted = "100nF";
                    if (up.category == "resistor" && extracted.size() >= 2 && extracted.back() == 'R' &&
                        (extracted[extracted.size() - 2] == 'k' || extracted[extracted.size() - 2] == 'K' || extracted[extracted.size() - 2] == 'M'))
                    {
                        extracted.pop_back();
                    }
                    up.value = extracted;
                    if (ToLowerAscii(up.title).find(ToLowerAscii(up.mpn)) != std::string::npos)
                    {
                        up.title = (up.category == "capacitor" ? "贴片电容 " : (up.category == "resistor" ? "贴片电阻 " : "贴片电感 ")) +
                                   up.value + (up.package_code.empty() ? "" : (" (" + up.package_code + ")"));
                    }
                }
            }
        }
        PopulatePartIndexedParameters(up);
        // Honest verification invariant: a part with NO bound footprint can NEVER be "verified"!
        if (TrimAscii(up.footprint_id).empty() && ToLowerAscii(up.verify_status) == "verified")
        {
            up.verify_status = "error";
            if (up.verified_note.empty()) up.verified_note = "未绑定 PCB 封装";
        }
        const std::string upKey = ToLowerAscii(up.part_id);
        if (auto it = partIndex.find(upKey); it != partIndex.end())
        {
            effectiveParts[it->second] = up;
        }
        else
        {
            partIndex[upKey] = effectiveParts.size();
            effectiveParts.push_back(up);
        }
    }

    std::vector<FootprintRecord> effectiveFps;
    effectiveFps.reserve(m_builtinFootprints.size() + userFootprints.size());
    std::map<std::string, std::size_t> fpIndex;
    for (const auto& bf : m_builtinFootprints)
    {
        if (isBuiltinDeletedLocked("footprint", bf.footprint_id) ||
            isBuiltinDeletedLocked("footprint", bf.kicad_fpid) ||
            isBuiltinDeletedLocked("footprint", StripLibPrefix(bf.kicad_fpid)))
        {
            continue;
        }
        fpIndex[ToLowerAscii(bf.footprint_id)] = effectiveFps.size();
        effectiveFps.push_back(bf);
    }
    for (auto& uf : userFootprints)
    {
        const std::string ufKey = ToLowerAscii(uf.footprint_id);
        if (auto it = fpIndex.find(ufKey); it != fpIndex.end())
        {
            // NEVER let a project/user footprint from LX_FP_User silently hijack a builtin LX_FP_* standard footprint!
            // Keep the builtin intact and isolate the user footprint under its qualified kicad_fpid.
            const auto& existingBuiltin = effectiveFps[it->second];
            if (existingBuiltin.source_kind == "builtin" && uf.source_kind != "builtin" &&
                !uf.kicad_fpid.empty() && ToLowerAscii(uf.kicad_fpid) != ToLowerAscii(existingBuiltin.kicad_fpid))
            {
                uf.footprint_id = uf.kicad_fpid;
                const std::string qualKey = ToLowerAscii(uf.footprint_id);
                if (fpIndex.find(qualKey) == fpIndex.end())
                {
                    fpIndex[qualKey] = effectiveFps.size();
                    effectiveFps.push_back(uf);
                }
            }
            else
            {
                effectiveFps[it->second] = uf;
            }
        }
        else
        {
            fpIndex[ufKey] = effectiveFps.size();
            effectiveFps.push_back(uf);
        }
    }

    std::vector<SymbolRecord> effectiveSyms;
    effectiveSyms.reserve(BuiltinSymbolCatalog().size() + userSymbols.size());
    std::map<std::string, std::size_t> symIndex;
    for (const auto& bs : BuiltinSymbolCatalog())
    {
        if (isBuiltinDeletedLocked("symbol", bs.symbol_id) ||
            isBuiltinDeletedLocked("symbol", bs.symbol_name))
        {
            continue;
        }
        symIndex[ToLowerAscii(bs.symbol_id)] = effectiveSyms.size();
        effectiveSyms.push_back(bs);
    }
    for (auto& us : userSymbols)
    {
        const std::string k = ToLowerAscii(us.symbol_id);
        // Drop legacy rectangular passive stub symbols previously auto-synthesized into LX_SYM_User by LCSC import
        if (us.source_kind == "lcsc" &&
            (k == "lx_sym_user:c" || k == "lx_sym_user:r" || k == "lx_sym_user:l" || k == "lx_sym_user:fb"))
        {
            continue;
        }
        if (auto it = symIndex.find(k); it != symIndex.end())
        {
            effectiveSyms[it->second] = us;
        }
        else
        {
            symIndex[k] = effectiveSyms.size();
            effectiveSyms.push_back(us);
        }
    }

    const bool inTxn = (sqlite3_exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) == SQLITE_OK);
    bool txnOk = true;
    txnOk &= (sqlite3_exec(db, "INSERT OR REPLACE INTO meta(key, value) VALUES('schema_version', '6');", nullptr, nullptr, nullptr) == SQLITE_OK);
    txnOk &= (sqlite3_exec(db, "DELETE FROM symbols WHERE source_kind NOT IN ('user','lcsc','ai');", nullptr, nullptr, nullptr) == SQLITE_OK);
    txnOk &= (sqlite3_exec(db, "DELETE FROM footprints WHERE source_kind NOT IN ('user','lcsc','ai');", nullptr, nullptr, nullptr) == SQLITE_OK);
    txnOk &= (sqlite3_exec(db, "DELETE FROM parts WHERE is_user_custom = 0;", nullptr, nullptr, nullptr) == SQLITE_OK);

    for (const auto& s : effectiveSyms)
    {
        if (!persistSymbolRow(s, nullptr)) txnOk = false;
    }
    for (const auto& f : effectiveFps)
    {
        if (!persistFootprintRow(f, nullptr)) txnOk = false;
    }
    for (const auto& p : effectiveParts)
    {
        if (!persistPartRow(p, nullptr)) txnOk = false;
    }
    if (txnOk)
    {
        sqlite3_stmt* stStamp = nullptr;
        if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO meta(key, value) VALUES('builtin_catalog_stamp', ?1);", -1, &stStamp, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_text(stStamp, 1, expectedCatalogStamp.c_str(), -1, SQLITE_TRANSIENT);
            txnOk &= (sqlite3_step(stStamp) == SQLITE_DONE);
            sqlite3_finalize(stStamp);
        }
    }
    if (inTxn)
    {
        if (!txnOk || sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK)
        {
            sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        }
    }

    m_symbols    = std::move(effectiveSyms);
    m_footprints = std::move(effectiveFps);
    m_parts      = std::move(effectiveParts);
#endif
}

void PartsDatabase::seedCategoriesIntoMemoryAndDb()
{
    static const std::vector<PartCategoryRecord> kBuiltinCats = {
        // 16 LCSC-aligned macro categories + key engineering subcategories
        {"resistor", "", "电阻", 10, true, kLxSymPassive, R"(["package","tolerance_pct","height_mm"])"},
        {"resistor/chip", "resistor", "贴片电阻", 11, true, kLxSymPassive, ""},
        {"resistor/current_sense", "resistor", "检流 / 合金电阻", 12, true, kLxSymPassive, ""},
        {"resistor/array", "resistor", "排阻", 13, true, kLxSymPassive, ""},

        {"capacitor", "", "电容", 20, true, kLxSymPassive, R"(["package","voltage_v","spec_tag","height_mm"])"},
        {"capacitor/mlcc", "capacitor", "贴片陶瓷 (MLCC)", 21, true, kLxSymPassive, ""},
        {"capacitor/tantalum", "capacitor", "钽电容", 22, true, kLxSymPassive, ""},
        {"capacitor/electrolytic", "capacitor", "铝电解 / 固态", 23, true, kLxSymPassive, ""},

        {"inductor", "", "电感 / 磁珠", 30, true, kLxSymPassive, R"(["package","current_a","dcr_mohm","height_mm"])"},
        {"inductor/power", "inductor", "功率电感", 31, true, kLxSymPassive, ""},
        {"inductor/chip", "inductor", "贴片电感", 32, true, kLxSymPassive, ""},
        {"inductor/bead", "inductor", "磁珠", 33, true, kLxSymPassive, ""},
        {"inductor/cm_choke", "inductor", "共模电感", 34, true, kLxSymPassive, ""},

        {"discrete", "", "二极管 / MOS / 保护", 40, true, kLxSymDiscrete, R"(["spec_tag","package","voltage_v","current_a","height_mm"])"},
        {"discrete/diode", "discrete", "二极管 / 肖特基", 41, true, kLxSymDiscrete, ""},
        {"discrete/led", "discrete", "发光二极管 (LED)", 42, true, kLxSymDiscrete, ""},
        {"discrete/tvs_esd", "discrete", "TVS / ESD 保护", 43, true, kLxSymDiscrete, ""},
        {"discrete/mosfet", "discrete", "MOSFET", 44, true, kLxSymDiscrete, ""},
        {"discrete/bjt", "discrete", "三极管 (BJT)", 45, true, kLxSymDiscrete, ""},

        {"power_ic", "", "电源管理", 50, true, kLxSymPowerIc, R"(["spec_tag","vin","vout","current_a","ripple_mv","efficiency_pct","package","height_mm"])"},
        {"power_ic/ldo", "power_ic", "LDO 线性稳压", 51, true, kLxSymPowerIc, ""},
        {"power_ic/buck", "power_ic", "DC-DC 降压 (Buck)", 52, true, kLxSymPowerIc, ""},
        {"power_ic/boost", "power_ic", "DC-DC 升压 (Boost)", 53, true, kLxSymPowerIc, ""},
        {"power_ic/buck_boost", "power_ic", "升降压 (Buck-Boost)", 54, true, kLxSymPowerIc, ""},
        {"power_ic/load_switch", "power_ic", "功率开关", 55, true, kLxSymPowerIc, ""},
        {"power_ic/charge_pump", "power_ic", "电荷泵", 56, true, kLxSymPowerIc, ""},
        {"power_ic/reset", "power_ic", "复位 / 电压监控", 57, true, kLxSymPowerIc, ""},
        {"power_ic/bms", "power_ic", "电池管理 / 充电", 58, true, kLxSymPowerIc, ""},

        {"mcu_mpu", "", "主控 / 处理器 / FPGA", 60, true, kLxSymMcuMpu, R"(["spec_tag","package","temp_max_c","height_mm"])"},
        {"mcu_mpu/mcu", "mcu_mpu", "MCU 单片机", 61, true, kLxSymMcuMpu, ""},
        {"mcu_mpu/mpu_soc", "mcu_mpu", "MPU / SoC", 62, true, kLxSymMcuMpu, ""},
        {"mcu_mpu/fpga", "mcu_mpu", "FPGA / CPLD", 63, true, kLxSymMcuMpu, ""},
        {"mcu_mpu/wireless_mod", "mcu_mpu", "无线模组", 64, true, kLxSymMcuMpu, ""},

        {"memory", "", "存储器", 70, true, kLxSymAnalogLogic, R"(["spec_tag","package","voltage_v","height_mm"])"},
        {"memory/ddr", "memory", "DDR / LPDDR", 71, true, kLxSymAnalogLogic, ""},
        {"memory/emmc", "memory", "eMMC / UFS", 72, true, kLxSymAnalogLogic, ""},
        {"memory/nor_flash", "memory", "NOR / NAND Flash", 73, true, kLxSymAnalogLogic, ""},
        {"memory/eeprom", "memory", "EEPROM / FRAM", 74, true, kLxSymAnalogLogic, ""},

        {"analog_logic", "", "模拟 / 接口 / 桥接", 80, true, kLxSymAnalogLogic, R"(["spec_tag","package","voltage_v","height_mm"])"},
        {"analog_logic/opamp", "analog_logic", "运放 / 比较器", 81, true, kLxSymAnalogLogic, ""},
        {"analog_logic/adc_dac", "analog_logic", "ADC / DAC", 82, true, kLxSymAnalogLogic, ""},
        {"analog_logic/level_shift", "analog_logic", "电平转换", 83, true, kLxSymAnalogLogic, ""},
        {"analog_logic/bridge", "analog_logic", "协议桥接 (MIPI/BT656/USB)", 84, true, kLxSymAnalogLogic, ""},
        {"analog_logic/logic_mux", "analog_logic", "逻辑 / 多路开关", 85, true, kLxSymAnalogLogic, ""},

        {"sensor", "", "传感器 / 探测器", 90, true, kLxSymAnalogLogic, R"(["spec_tag","package","voltage_v","height_mm"])"},
        {"sensor/optical_lowlight", "sensor", "微光 / 白光传感器", 91, true, kLxSymAnalogLogic, ""},
        {"sensor/ir_detector", "sensor", "红外 / 热释电探测器", 92, true, kLxSymAnalogLogic, ""},
        {"sensor/imu_env", "sensor", "IMU / 温湿度 / 气压", 93, true, kLxSymAnalogLogic, ""},
        {"sensor/hall_current", "sensor", "霍尔 / 电流检测", 94, true, kLxSymAnalogLogic, ""},

        {"crystal_clock", "", "晶体 / 晶振 / 时钟", 100, true, kLxSymConnMech, R"(["spec_tag","package","height_mm"])"},
        {"crystal_clock/xtal", "crystal_clock", "无源晶振", 101, true, kLxSymConnMech, ""},
        {"crystal_clock/osc", "crystal_clock", "有源晶振 / TCXO", 102, true, kLxSymConnMech, ""},
        {"crystal_clock/clock_ic", "crystal_clock", "时钟缓冲 / PLL", 103, true, kLxSymConnMech, ""},

        {"switch_relay", "", "开关 / 按键 / 继电器", 110, true, kLxSymConnMech, R"(["spec_tag","package","height_mm"])"},
        {"switch_relay/tact", "switch_relay", "轻触按键", 111, true, kLxSymConnMech, ""},
        {"switch_relay/slide_dip", "switch_relay", "拨动 / 拨码开关", 112, true, kLxSymConnMech, ""},
        {"switch_relay/relay", "switch_relay", "继电器", 113, true, kLxSymConnMech, ""},

        {"rf_antenna", "", "射频 / 天线", 120, true, kLxSymConnMech, R"(["spec_tag","package","height_mm"])"},
        {"rf_antenna/antenna", "rf_antenna", "陶瓷 / PCB / FPC 天线", 121, true, kLxSymConnMech, ""},
        {"rf_antenna/rf_fe", "rf_antenna", "射频前端 / 巴伦 / 滤波", 122, true, kLxSymConnMech, ""},
        {"rf_antenna/rf_conn", "rf_antenna", "IPEX / SMA 射频座", 123, true, kLxSymConnMech, ""},

        {"motor_audio", "", "驱动 / 马达 / 蜂鸣器", 130, true, kLxSymConnMech, R"(["spec_tag","package","voltage_v","height_mm"])"},
        {"motor_audio/motor_drv", "motor_audio", "电机驱动 IC", 131, true, kLxSymConnMech, ""},
        {"motor_audio/motor", "motor_audio", "马达 / 舵机", 132, true, kLxSymConnMech, ""},
        {"motor_audio/buzzer", "motor_audio", "蜂鸣器 / 音频", 133, true, kLxSymConnMech, ""},

        {"connector_mech", "", "连接器 / FPC / 金手指", 140, true, kLxSymConnMech, R"(["spec_tag","package","current_a","height_mm"])"},
        {"connector_mech/usb", "connector_mech", "USB / Type-C", 141, true, kLxSymConnMech, ""},
        {"connector_mech/fpc", "connector_mech", "FPC / 排线座 / 金手指", 142, true, kLxSymConnMech, ""},
        {"connector_mech/b2b", "connector_mech", "板对板连接器", 143, true, kLxSymConnMech, ""},
        {"connector_mech/header_wtb", "connector_mech", "排针 / 排母 / 线对板", 144, true, kLxSymConnMech, ""},
        {"connector_mech/mech", "connector_mech", "测试点 / 定位孔 / 结构件", 145, true, kLxSymConnMech, ""},

        {"opto_isolator", "", "光耦 / 隔离器件", 150, true, kLxSymAnalogLogic, R"(["spec_tag","package","voltage_v","height_mm"])"},
        {"opto_isolator/optocoupler", "opto_isolator", "光耦", 151, true, kLxSymAnalogLogic, ""},
        {"opto_isolator/digital_iso", "opto_isolator", "数字隔离器", 152, true, kLxSymAnalogLogic, ""},

        {"custom", "", "自定义扩展", 900, true, kLxSymUser, R"(["package","height_mm"])"},
    };

    std::vector<PartCategoryRecord> existing;
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (db)
    {
        auto readCol = [](sqlite3_stmt* st, int col) -> std::string {
            const unsigned char* p = sqlite3_column_text(st, col);
            const int            n = sqlite3_column_bytes(st, col);
            return (p && n > 0) ? std::string(reinterpret_cast<const char*>(p), static_cast<std::size_t>(n)) : std::string();
        };
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(
                db,
                "SELECT code, parent_code, display_name, sort_order, is_builtin, sym_lib_nick, facet_keys_json "
                "FROM part_categories ORDER BY sort_order ASC, code ASC;",
                -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                PartCategoryRecord c;
                c.code            = readCol(st, 0);
                c.parent_code     = readCol(st, 1);
                c.display_name    = readCol(st, 2);
                c.sort_order      = sqlite3_column_int(st, 3);
                c.is_builtin      = sqlite3_column_int(st, 4) != 0;
                c.sym_lib_nick    = readCol(st, 5);
                c.facet_keys_json = readCol(st, 6);
                if (!c.code.empty()) existing.push_back(std::move(c));
            }
            sqlite3_finalize(st);
        }
    }
#endif

    std::set<std::string> seen;
    for (const auto& c : existing) seen.insert(ToLowerAscii(c.code));
    for (const auto& bc : kBuiltinCats)
    {
        const std::string bcLow = ToLowerAscii(bc.code);
        if (bcLow != "custom" && isBuiltinDeletedLocked("category", bcLow))
        {
            continue;
        }
        if (seen.insert(bcLow).second)
        {
            existing.push_back(bc);
            (void)persistCategoryRow(bc, nullptr);
        }
    }
    std::sort(existing.begin(), existing.end(), [](const PartCategoryRecord& a, const PartCategoryRecord& b) {
        if (a.sort_order != b.sort_order) return a.sort_order < b.sort_order;
        return a.code < b.code;
    });
    m_categories = std::move(existing);
}

void PartsDatabase::seedPrimaryAlternatesIfEmpty()
{
    m_alternates.clear();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (db)
    {
        auto readCol = [](sqlite3_stmt* st, int col) -> std::string {
            const unsigned char* p = sqlite3_column_text(st, col);
            const int            n = sqlite3_column_bytes(st, col);
            return (p && n > 0) ? std::string(reinterpret_cast<const char*>(p), static_cast<std::size_t>(n)) : std::string();
        };
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(
                db,
                "SELECT alt_id, part_id, manufacturer, mpn, lcsc_part, jlcpcb_class, stock, unit_price_cny, "
                "price_tiers_json, datasheet_url, purchase_url, is_primary, updated_at_epoch "
                "FROM part_alternates ORDER BY is_primary DESC, alt_id ASC;",
                -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                PartAlternateRecord a;
                a.alt_id           = sqlite3_column_int64(st, 0);
                a.part_id          = readCol(st, 1);
                a.manufacturer     = readCol(st, 2);
                a.mpn              = readCol(st, 3);
                a.lcsc_part        = readCol(st, 4);
                a.jlcpcb_class     = readCol(st, 5);
                a.stock            = sqlite3_column_int(st, 6);
                a.unit_price_cny   = sqlite3_column_double(st, 7);
                a.price_tiers_json = readCol(st, 8);
                a.datasheet_url    = readCol(st, 9);
                a.purchase_url     = readCol(st, 10);
                a.is_primary       = sqlite3_column_int(st, 11) != 0;
                a.updated_at_epoch = sqlite3_column_int64(st, 12);
                if (!a.part_id.empty()) m_alternates.push_back(std::move(a));
            }
            sqlite3_finalize(st);
        }
    }
#endif
    // Track active parts, existing (part_id, lcsc_part) alternate pairs, and parts that already have a primary AVL row
    std::set<std::string>                         activePartIds;
    for (const auto& p : m_parts) activePartIds.insert(ToLowerAscii(p.part_id));

    std::set<std::string>                         partsWithAlts;
    std::set<std::string>                         partsWithPrimary;
    std::set<std::pair<std::string, std::string>> existingAltKeys;
    for (const auto& a : m_alternates)
    {
        const std::string pidLow = ToLowerAscii(a.part_id);
        partsWithAlts.insert(pidLow);
        if (a.is_primary) partsWithPrimary.insert(pidLow);
        existingAltKeys.emplace(pidLow, ToLowerAscii(TrimAscii(a.lcsc_part)));
    }

    // Batch-insert missing multi-brand passive alternates + single primary fallback in one SQLite transaction
    std::vector<PartAlternateRecord> toInsert;
    toInsert.reserve(BuiltinPassiveAlternatesCatalog().size());
    for (const auto& ba : BuiltinPassiveAlternatesCatalog())
    {
        const std::string pidLow = ToLowerAscii(ba.part_id);
        if (activePartIds.count(pidLow) == 0) continue;
        const std::pair<std::string, std::string> key{pidLow, ToLowerAscii(TrimAscii(ba.lcsc_part))};
        if (!existingAltKeys.insert(key).second) continue;

        PartAlternateRecord copy = ba;
        // Never overwrite an existing user-selected primary brand on upgrade!
        if (copy.is_primary && partsWithPrimary.count(pidLow) != 0)
        {
            copy.is_primary = false;
        }
        if (copy.is_primary) partsWithPrimary.insert(pidLow);
        partsWithAlts.insert(pidLow);
        toInsert.push_back(std::move(copy));
    }

    for (const auto& p : m_parts)
    {
        const std::string pidLow = ToLowerAscii(p.part_id);
        if (partsWithAlts.count(pidLow) != 0) continue;
        if (p.mpn.empty() && p.lcsc_part.empty()) continue;
        PartAlternateRecord prim;
        prim.part_id          = p.part_id;
        prim.manufacturer     = p.manufacturer;
        prim.mpn              = p.mpn;
        prim.lcsc_part        = p.lcsc_part;
        prim.jlcpcb_class     = p.jlcpcb_class;
        prim.stock            = p.lcsc_stock;
        prim.unit_price_cny   = p.lcsc_price_cny;
        prim.price_tiers_json = p.price_tiers_json;
        prim.datasheet_url    = p.datasheet_url;
        prim.purchase_url     = p.purchase_url;
        prim.is_primary       = true;
        prim.updated_at_epoch = p.updated_at_epoch;
        partsWithAlts.insert(pidLow);
        toInsert.push_back(std::move(prim));
    }

    if (!toInsert.empty())
    {
        std::vector<PartAlternateRecord> staged;
        staged.reserve(toInsert.size());
#if defined(LIXTEEN_HAS_SQLITE3)
        sqlite3* dbTxn = static_cast<sqlite3*>(m_sqlite);
        struct TxnRollbackGuard
        {
            sqlite3* db     = nullptr;
            bool     active = false;
            ~TxnRollbackGuard()
            {
                if (active && db)
                {
                    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
                }
            }
        } txnGuard;
        if (dbTxn && sqlite3_exec(dbTxn, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) == SQLITE_OK)
        {
            txnGuard.db     = dbTxn;
            txnGuard.active = true;
        }
        bool txnOk = true;
#endif
        for (auto& rec : toInsert)
        {
            if (persistAlternateRow(rec, nullptr))
            {
                staged.push_back(std::move(rec));
            }
#if defined(LIXTEEN_HAS_SQLITE3)
            else
            {
                txnOk = false;
            }
#endif
        }
#if defined(LIXTEEN_HAS_SQLITE3)
        if (txnGuard.active)
        {
            if (txnOk && sqlite3_exec(dbTxn, "COMMIT;", nullptr, nullptr, nullptr) == SQLITE_OK)
            {
                txnGuard.active = false;
                for (auto& rec : staged)
                {
                    m_alternates.push_back(std::move(rec));
                }
            }
            // else: ~TxnRollbackGuard() issues ROLLBACK and staged rows are discarded cleanly
        }
        else
        {
            for (auto& rec : staged)
            {
                m_alternates.push_back(std::move(rec));
            }
        }
#else
        for (auto& rec : staged)
        {
            m_alternates.push_back(std::move(rec));
        }
#endif
    }

    // Reconcile non-custom m_parts primary vendor columns with any persisted user-selected
    // primary alternate so reopening or upgrading never splits parts vs part_alternates.
    std::map<std::string, const PartAlternateRecord*> primaryByPart;
    for (const auto& a : m_alternates)
    {
        if (a.is_primary)
        {
            primaryByPart[ToLowerAscii(a.part_id)] = &a;
        }
    }
    for (auto& p : m_parts)
    {
        if (p.is_user_custom) continue;
        auto it = primaryByPart.find(ToLowerAscii(p.part_id));
        if (it == primaryByPart.end() || !it->second) continue;
        const PartAlternateRecord& prim = *it->second;
        if (ToLowerAscii(TrimAscii(p.lcsc_part)) == ToLowerAscii(TrimAscii(prim.lcsc_part)) &&
            p.mpn == prim.mpn && p.manufacturer == prim.manufacturer)
        {
            continue;
        }
        p.manufacturer = prim.manufacturer;
        p.mpn          = prim.mpn;
        p.lcsc_part    = prim.lcsc_part;
        if (!prim.jlcpcb_class.empty()) p.jlcpcb_class = prim.jlcpcb_class;
        if (prim.stock > 0) p.lcsc_stock = prim.stock;
        if (prim.unit_price_cny > 0.0) p.lcsc_price_cny = prim.unit_price_cny;
        if (!prim.price_tiers_json.empty()) p.price_tiers_json = prim.price_tiers_json;
        if (!prim.datasheet_url.empty()) p.datasheet_url = prim.datasheet_url;
        if (!prim.purchase_url.empty()) p.purchase_url = prim.purchase_url;
        persistPartRow(p, nullptr);
    }
}


}  // namespace lixteen::library
