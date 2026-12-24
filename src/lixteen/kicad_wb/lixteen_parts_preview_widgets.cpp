#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "kicad_wb/parts_db/parts_preview_internal.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/time.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>

namespace lixteen::wb
{

namespace
{

using lixteen::util::TrimAscii;
using namespace lixteen::wb::preview_detail;

std::string FormatNumClean(double v, const char* suffix)
{
    char buf[48]{};
    if (std::abs(v - std::round(v)) < 0.005)
        std::snprintf(buf, sizeof(buf), "%.0f%s", v, suffix);
    else if (std::abs(v * 10.0 - std::round(v * 10.0)) < 0.05)
        std::snprintf(buf, sizeof(buf), "%.1f%s", v, suffix);
    else
        std::snprintf(buf, sizeof(buf), "%.2f%s", v, suffix);
    return std::string(buf);
}

std::string RegexFirstGroup(const std::string& text, const char* pattern)
{
    try
    {
        std::smatch m;
        if (std::regex_search(text, m, std::regex(pattern, std::regex::icase)) && m.size() >= 2)
        {
            return TrimAscii(m[1].str());
        }
    }
    catch (...) {}
    return {};
}

std::string StripParenthesizedSuffix(const std::string& s)
{
    const size_t p = s.find(" (");
    if (p != std::string::npos) return TrimAscii(s.substr(0, p));
    const size_t p2 = s.find('(');
    if (p2 != std::string::npos && p2 > 2) return TrimAscii(s.substr(0, p2));
    return TrimAscii(s);
}

std::string CategoryDisplayNameCn(const std::string& cat)
{
    const std::size_t sl = cat.find('/');
    const std::string top = (sl == std::string::npos) ? cat : cat.substr(0, sl);
    if (top == "resistor") return "电阻";
    if (top == "capacitor") return "电容";
    if (top == "inductor") return "电感 / 磁珠";
    if (top == "discrete") return "分立半导体";
    if (top == "power_ic") return "电源管理";
    if (top == "mcu_mpu") return "主控 / 处理器";
    if (top == "memory") return "存储器";
    if (top == "analog_logic") return "模拟 / 接口";
    if (top == "sensor") return "传感器 / 探测器";
    if (top == "crystal_clock") return "晶体 / 晶振";
    if (top == "switch_relay") return "开关 / 继电器";
    if (top == "rf_antenna") return "射频 / 天线";
    if (top == "motor_audio") return "驱动 / 马达";
    if (top == "connector_mech") return "连接器 / 结构";
    if (top == "opto_isolator") return "光耦 / 隔离";
    if (top == "custom") return "自定义分类";
    return cat.empty() ? "通用物料" : cat;
}

// ============================================================================
// Lightweight Z-Sorted 3D Box / Prism Shaded Renderer
// ============================================================================
struct Vec3
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Normalize(const Vec3& v)
{
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-9) return {0.0, 0.0, 1.0};
    return {v.x / len, v.y / len, v.z / len};
}

struct Quad3D
{
    std::array<Vec3, 4> pts;
    wxColour            baseCol;
    wxColour            edgeCol;
    bool                doubleSided = false;
    int                 layer       = 2;  // 0=PCB substrate, 1=ENIG copper pads, 2=component body/leads/balls
    double              depth       = 0.0;
    wxColour            shadedCol;
    std::array<wxPoint2DDouble, 4> screenPts;
};

void AddBoxQuads(std::vector<Quad3D>& out,
                 double x0, double x1,
                 double y0, double y1,
                 double z0, double z1,
                 const wxColour& col,
                 const wxColour& edgeCol = wxColour(),
                 int layer = 2)
{
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    if (z1 < z0) std::swap(z0, z1);

    const Vec3 p000{x0, y0, z0}, p100{x1, y0, z0}, p110{x1, y1, z0}, p010{x0, y1, z0};
    const Vec3 p001{x0, y0, z1}, p101{x1, y0, z1}, p111{x1, y1, z1}, p011{x0, y1, z1};

    // Outward-facing CCW quads
    out.push_back({{p001, p101, p111, p011}, col, edgeCol, false, layer});  // +Z top
    out.push_back({{p000, p010, p110, p100}, col, edgeCol, false, layer});  // -Z bottom
    out.push_back({{p000, p100, p101, p001}, col, edgeCol, false, layer});  // -Y back
    out.push_back({{p110, p010, p011, p111}, col, edgeCol, false, layer});  // +Y front
    out.push_back({{p100, p110, p111, p101}, col, edgeCol, false, layer});  // +X right
    out.push_back({{p010, p000, p001, p011}, col, edgeCol, false, layer});  // -X left
}

void AddTopQuad(std::vector<Quad3D>& out,
                double x0, double x1,
                double y0, double y1,
                double z,
                const wxColour& col,
                const wxColour& edgeCol = wxColour(),
                int layer = 2)
{
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    out.push_back({{{Vec3{x0, y0, z}, Vec3{x1, y0, z}, Vec3{x1, y1, z}, Vec3{x0, y1, z}}},
                   col, edgeCol, true, layer});
}

wxColour ShadeColor(const wxColour& base, double factor)
{
    auto ch = [factor](unsigned char c) -> unsigned char {
        return static_cast<unsigned char>(std::clamp(static_cast<int>(std::lround(c * factor)), 0, 255));
    };
    return wxColour(ch(base.Red()), ch(base.Green()), ch(base.Blue()), base.Alpha());
}

}  // namespace

// ============================================================================
// Clean Part Display Name & Description Helpers
// ============================================================================
std::string FormatCleanPartDisplayName(const library::PartRecord& aPart)
{
    const std::string cat = aPart.category;
    const std::string val = TrimAscii(aPart.value);
    const std::string mpn = TrimAscii(aPart.mpn);
    const std::string ttl = StripParenthesizedSuffix(aPart.title);

    if (cat == "power_ic" || cat == "mcu_mpu" || cat == "analog_logic" || cat == "memory" || cat == "sensor")
    {
        if (!val.empty() && val.find(' ') == std::string::npos && val.size() >= 3)
            return val;
        if (!mpn.empty()) return mpn;
        return ttl;
    }

    if (cat == "discrete")
    {
        const std::string lowVal = LowerAscii(val);
        if (lowVal.rfind("led_", 0) == 0 || lowVal == "led")
        {
            if (lowVal.find("red") != std::string::npos) return "贴片红光 LED";
            if (lowVal.find("green") != std::string::npos) return "贴片翠绿光 LED";
            if (lowVal.find("blue") != std::string::npos) return "贴片蓝光 LED";
            return "贴片 LED 指示灯";
        }
        if (!mpn.empty() && mpn.size() <= 20) return mpn;
        if (!val.empty()) return val;
        return ttl;
    }

    if (cat == "resistor")
    {
        std::string r = val;
        if (!mpn.empty() && LowerAscii(r) == LowerAscii(mpn))
        {
            const std::string ext = RegexFirstGroup(aPart.specs + " " + aPart.title,
                                                    R"(([0-9]+(?:\.[0-9]+)?\s*(?:mΩ|mOhm|kΩ|KΩ|kOhm|MΩ|MOhm|Ω|Ohm)))");
            if (!ext.empty()) r = ext;
        }
        if (!r.empty() && r.back() != 'R' && r.find("Ω") == std::string::npos) r += "Ω";
        return r + " 贴片电阻";
    }

    if (cat == "capacitor")
    {
        std::string cVal = val;
        if (!mpn.empty() && LowerAscii(cVal) == LowerAscii(mpn))
        {
            const std::string ext = RegexFirstGroup(aPart.specs + " " + aPart.title,
                                                    R"(([0-9]+(?:\.[0-9]+)?\s*(?:pF|nF|uF|µF|μF|mF)))");
            if (!ext.empty()) cVal = ext;
        }
        const std::string lowCap = LowerAscii(aPart.symbol_lib_id + " " + aPart.subcategory + " " + aPart.specs + " " + aPart.title);
        std::string suffix = " 贴片电容";
        if (lowCap.find("c_tantalum") != std::string::npos || lowCap.find("tantalum") != std::string::npos ||
            lowCap.find("钽") != std::string::npos)
            suffix = " 贴片钽电容";
        else if (lowCap.find("c_electrolytic") != std::string::npos || lowCap.find("electrolytic") != std::string::npos ||
                 lowCap.find("铝电解") != std::string::npos || lowCap.find("电解") != std::string::npos)
            suffix = " 贴片铝电解电容";

        std::string name = cVal;
        if (aPart.voltage_rating_v > 0.5)
        {
            name += " " + FormatNumClean(aPart.voltage_rating_v, "V");
        }
        if (!aPart.spec_tag.empty() && aPart.spec_tag != "Elec" && aPart.spec_tag != "Tant")
            name += " " + aPart.spec_tag;
        return name + suffix;
    }

    if (cat == "inductor")
    {
        std::string lVal = val;
        if (!mpn.empty() && LowerAscii(lVal) == LowerAscii(mpn))
        {
            const std::string ext = RegexFirstGroup(aPart.specs + " " + aPart.title,
                                                    R"(([0-9]+(?:\.[0-9]+)?\s*(?:nH|uH|µH|μH|mH)))");
            if (!ext.empty()) lVal = ext;
        }
        const std::string lowHay = LowerAscii(aPart.symbol_lib_id + " " + aPart.title);
        if (lowHay.find("fb") != std::string::npos || lowHay.find("磁珠") != std::string::npos)
            return lVal + " 滤波磁珠";
        if (aPart.current_rating_a >= 1.0)
            return lVal + " 功率电感 (" + FormatNumClean(aPart.current_rating_a, "A") + ")";
        return lVal + " 贴片电感";
    }

    if (cat == "connector_mech")
    {
        if (!ttl.empty()) return ttl;
        return !val.empty() ? val : mpn;
    }

    return !val.empty() ? val : (!mpn.empty() ? mpn : ttl);
}

std::string FormatCleanPartSubtitle(const library::PartRecord& aPart)
{
    const std::string cat = aPart.category;
    const std::string cleanTitle = StripParenthesizedSuffix(aPart.title);
    const std::string dispName   = FormatCleanPartDisplayName(aPart);

    std::string roleHint;
    if (cat == "power_ic" || cat == "mcu_mpu" || cat == "analog_logic" || cat == "discrete")
    {
        // Extract concise Chinese role prefix before the model name if present in title
        std::string prefix = cleanTitle;
        const auto stripToken = [&](const std::string& tok) {
            if (tok.size() < 3) return;
            const size_t pos = prefix.find(tok);
            if (pos != std::string::npos)
            {
                prefix.erase(pos, tok.size());
            }
        };
        stripToken(aPart.mpn);
        stripToken(aPart.value);
        stripToken(dispName);
        prefix = TrimAscii(prefix);
        if (!prefix.empty() && prefix.size() <= 40) roleHint = prefix;
    }

    std::string out;
    auto appendPart = [&](const std::string& piece) {
        const std::string t = TrimAscii(piece);
        if (t.empty()) return;
        if (!out.empty()) out += " · ";
        out += t;
    };

    if (!roleHint.empty()) appendPart(roleHint);
    if (!aPart.specs.empty()) appendPart(aPart.specs);
    if (!aPart.manufacturer.empty()) appendPart(aPart.manufacturer);
    if (out.empty() && !aPart.mpn.empty()) out = aPart.mpn;
    return out;
}

// ============================================================================
// Categorized Structured Specifications Builder
// ============================================================================
std::vector<SpecSection> BuildPartStructuredSpecs(const library::PartRecord&      aPart,
                                                  const library::FootprintRecord* aFootprint)
{
    std::vector<SpecSection> sections;
    const std::string& cat   = aPart.category;
    const std::string& specs = aPart.specs;
    const std::string  low   = LowerAscii(specs + " " + aPart.title);

    SpecSection elec;
    elec.title = CategoryDisplayNameCn(cat) + " · 核心电气规格";
    auto addE = [&](const std::string& k, const std::string& v, bool hi = false) {
        if (!v.empty()) elec.items.push_back({k, v, hi});
    };

    if (cat == "power_ic")
    {
        std::string topo = aPart.spec_tag;
        if (topo.empty())
        {
            if (low.find("ldo") != std::string::npos) topo = "LDO 线性稳压";
            else if (low.find("buck") != std::string::npos) topo = "Buck 同步降压";
            else if (low.find("boost") != std::string::npos) topo = "Boost 升压";
            else if (low.find("charger") != std::string::npos || low.find("充电") != std::string::npos) topo = "锂电充电管理";
        }
        else if (topo == "LDO") topo = "LDO 线性稳压";
        else if (topo == "Buck") topo = "Buck 降压 DC-DC";
        else if (topo == "Charger") topo = "锂电充电管理";

        const std::string vin   = !aPart.vin_range.empty() ? aPart.vin_range : RegexFirstGroup(specs, R"(Vin\s*=\s*([^\s]+))");
        const std::string vout  = !aPart.vout_range.empty() ? aPart.vout_range : RegexFirstGroup(specs, R"(Vout\s*=\s*([^\s]+))");
        const std::string iout  = RegexFirstGroup(specs, R"(Iout\s*=\s*([^\s]+))");
        const std::string drop  = RegexFirstGroup(specs, R"(压差\s*([0-9.]+m?V))");
        const std::string rip   = (aPart.ripple_mv > 0.0)
                                      ? FormatNumClean(aPart.ripple_mv, "mV")
                                      : RegexFirstGroup(specs, R"(纹波\s*([<>≤~0-9.]+m?V))");
        const std::string fsw   = RegexFirstGroup(specs, R"(([0-9.]+\s*[kM]Hz))");
        const std::string iq    = RegexFirstGroup(specs, R"(Iq\s*=\s*([^\s]+))");
        const std::string psrr  = RegexFirstGroup(specs, R"(PSRR\s*=\s*([^\s]+))");

        addE("电源拓扑", topo, true);
        addE("输入电压 Vin", vin.empty() ? "-" : vin);
        addE("输出电压 Vout", vout.empty() ? "-" : vout, true);
        addE("输出电流 Iout", !iout.empty() ? iout : (aPart.current_rating_a > 0 ? FormatNumClean(aPart.current_rating_a, "A") : "-"), true);
        if (aPart.efficiency_pct > 1.0)
            addE("峰值效率", FormatNumClean(aPart.efficiency_pct, "%"));
        else if (!drop.empty())
            addE("压差 Dropout", drop);
        else if (!iq.empty())
            addE("静态电流 Iq", iq);
        if (!rip.empty() || !fsw.empty())
            addE("纹波 / 频率", (!rip.empty() && !fsw.empty()) ? (rip + " · " + fsw) : (!rip.empty() ? rip : fsw));
        else if (!psrr.empty())
            addE("纹波抑制 PSRR", psrr);
    }
    else if (cat == "capacitor")
    {
        std::string capVal = aPart.value;
        if (!aPart.mpn.empty() && LowerAscii(TrimAscii(capVal)) == LowerAscii(TrimAscii(aPart.mpn)))
        {
            const std::string ext = RegexFirstGroup(specs + " " + aPart.title,
                                                    R"(([0-9]+(?:\.[0-9]+)?\s*(?:pF|nF|uF|µF|μF|mF)))");
            if (!ext.empty()) capVal = ext;
        }
        addE("标称容值", capVal, true);
        addE("额定耐压", aPart.voltage_rating_v > 0 ? FormatNumClean(aPart.voltage_rating_v, "V") : "-", true);
        std::string diel = !aPart.spec_tag.empty() ? aPart.spec_tag : RegexFirstGroup(specs, R"((C0G|NP0|X7R|X5R|Y5V|钽|电解))");
        if (diel == "Elec")
            diel = aPart.footprint_id.starts_with("CB_Elec_") ? "铝电解 (双极性)" : "铝电解 (有极性)";
        else if (diel == "Tant") diel = "钽电容 (有极性)";
        addE("介质材质", diel);
        const std::string tol = RegexFirstGroup(specs, R"((±[0-9.]+%))");
        addE("容差精度", !tol.empty() ? tol : (aPart.tolerance_pct > 0 ? ("±" + FormatNumClean(aPart.tolerance_pct, "%")) : "-"));
    }
    else if (cat == "resistor")
    {
        std::string resVal = aPart.value;
        if (!aPart.mpn.empty() && LowerAscii(TrimAscii(resVal)) == LowerAscii(TrimAscii(aPart.mpn)))
        {
            const std::string ext = RegexFirstGroup(specs + " " + aPart.title,
                                                    R"(([0-9]+(?:\.[0-9]+)?\s*(?:mΩ|mOhm|kΩ|KΩ|kOhm|MΩ|MOhm|Ω|Ohm)))");
            if (!ext.empty()) resVal = ext;
        }
        addE("标称阻值", resVal, true);
        const std::string tol = RegexFirstGroup(specs, R"((±[0-9.]+%))");
        addE("阻值精度", !tol.empty() ? tol : (aPart.tolerance_pct > 0 ? ("±" + FormatNumClean(aPart.tolerance_pct, "%")) : "±1%"), true);
        const std::string pwr = RegexFirstGroup(specs, R"(([0-9]+/[0-9]+W|[0-9.]+W))");
        addE("额定功率", !pwr.empty() ? pwr : "1/10W");
        const std::string note = RegexFirstGroup(specs, R"(W\s+(.+)$)");
        if (!note.empty()) addE("典型用途", note);
    }
    else if (cat == "inductor")
    {
        const bool isFb = (low.find("磁珠") != std::string::npos || LowerAscii(aPart.symbol_lib_id).find(":fb") != std::string::npos);
        addE(isFb ? "阻抗特性" : "标称感值", aPart.value, true);
        const std::string isat = RegexFirstGroup(specs, R"(Isat\s*=\s*([^\s]+))");
        addE("饱和电流 Isat", !isat.empty() ? isat : (aPart.current_rating_a > 0 ? FormatNumClean(aPart.current_rating_a, "A") : "-"), true);
        const std::string irms = RegexFirstGroup(specs, R"(Irms\s*=\s*([^\s]+))");
        if (!irms.empty()) addE("温升电流 Irms", irms);
        const std::string dcr = RegexFirstGroup(specs, R"(DCR\s*=\s*([^\s]+))");
        addE("直流内阻 DCR", !dcr.empty() ? dcr : (aPart.dcr_or_rds_mohm > 0 ? FormatNumClean(aPart.dcr_or_rds_mohm, "mΩ") : "-"));
        if (low.find("全屏蔽") != std::string::npos) addE("屏蔽结构", "一体成型全屏蔽");
    }
    else if (cat == "discrete")
    {
        std::string sub = aPart.spec_tag;
        if (low.find("肖特基") != std::string::npos) sub = "肖特基二极管";
        else if (low.find("开关二极管") != std::string::npos) sub = "高速开关二极管";
        else if (low.find("nmos") != std::string::npos) sub = "N 沟道 MOSFET";
        else if (low.find("pmos") != std::string::npos) sub = "P 沟道 MOSFET";
        else if (low.find("npn") != std::string::npos) sub = "NPN 三极管";
        else if (low.find("pnp") != std::string::npos) sub = "PNP 三极管";
        else if (low.find("led") != std::string::npos) sub = "贴片 LED 指示灯";
        else if (low.find("esd") != std::string::npos || low.find("tvs") != std::string::npos) sub = "TVS / ESD 防护管";
        addE("器件类型", sub, true);

        const std::string v = RegexFirstGroup(specs, R"((?:Vr|Vds|Vceo|Vrwm)\s*=\s*([^\s]+))");
        const std::string i = RegexFirstGroup(specs, R"((?:If|Id|Ic)\s*=\s*([^\s]+))");
        const std::string vf = RegexFirstGroup(specs, R"((?:Vf|Rds|Vgs\(th\))\s*=\s*([^\s]+))");
        const std::string wl = RegexFirstGroup(specs, R"(([0-9]+nm))");
        const std::string esd = RegexFirstGroup(specs, R"((±[0-9]+kV|600W))");
        const std::string hfe = RegexFirstGroup(specs, R"(hFE\s*=\s*([^\s]+))");

        if (!v.empty()) addE("耐压 Vr/Vds", v, true);
        else if (!wl.empty()) addE("发光波长", wl, true);

        if (!i.empty()) addE("额定电流", i, true);
        else if (low.find("20ma") != std::string::npos) addE("工作电流", "20mA");

        if (!vf.empty()) addE(low.find("rds") != std::string::npos ? "导通内阻 Rds(on)" : "正向压降 Vf", vf);
        else if (!esd.empty()) addE("浪涌 / ESD", esd);
        else if (!hfe.empty()) addE("放大倍数 hFE", hfe);
    }
    else if (cat == "mcu_mpu")
    {
        const std::string core = RegexFirstGroup(specs, R"((ARM\s+Cortex-[A-Za-z0-9+]+|Xtensa\s+[A-Za-z0-9]+|RISC-V[^\s]*))");
        const std::string clk  = RegexFirstGroup(specs, R"(([0-9]+\s*MHz(?:\s+[0-9]+DMIPS)?))");
        const std::string fl   = RegexFirstGroup(specs, R"(([0-9]+[KM]B\s+Flash))");
        const std::string ram  = RegexFirstGroup(specs, R"(([0-9]+[KM]B\s+(?:S?RAM|PSRAM)))");
        const std::string temp = RegexFirstGroup(specs, R"((-?[0-9]+~[0-9]+°C))");
        addE("内核平台", !core.empty() ? core : aPart.spec_tag, true);
        addE("主频 / 算力", !clk.empty() ? clk : "-", true);
        addE("存储资源", (!fl.empty() && !ram.empty()) ? (fl + " / " + ram) : (!fl.empty() ? fl : ram));
        addE("工作温度", !temp.empty() ? temp : (aPart.temp_max_c > 0 ? ("-40~" + std::to_string(aPart.temp_max_c) + "°C") : "-40~85°C"));
    }
    else if (cat == "analog_logic")
    {
        const std::string v    = RegexFirstGroup(specs, R"(([0-9.]+~[0-9.]+V|3\.3V/5V))");
        const std::string rate = RegexFirstGroup(specs, R"(([0-9.]+\s*(?:MHz|kHz|Mbps)))");
        const std::string cap  = RegexFirstGroup(specs, R"((4MB|256×8bit|双路运放|8\s*通道|USB\s*2\.0))");
        addE("功能特性", !cap.empty() ? cap : aPart.value, true);
        addE("供电电压", !v.empty() ? v : "-");
        addE("速率 / 带宽", !rate.empty() ? rate : "-");
        addE("详细说明", specs);
    }
    else
    {
        const std::string freq = RegexFirstGroup(specs, R"(([0-9.]+\s*MHz))");
        const std::string ppm  = RegexFirstGroup(specs, R"((±[0-9]+ppm))");
        const std::string cur  = RegexFirstGroup(specs, R"(([0-9.]+m?A))");
        const std::string pit  = RegexFirstGroup(specs, R"(([0-9.]+mm))");
        if (!freq.empty()) addE("标称频率", freq, true);
        if (!ppm.empty()) addE("频偏精度", ppm);
        if (!pit.empty()) addE("引脚间距", pit);
        if (!cur.empty()) addE("额定电流", cur, true);
        if (elec.items.size() < 2) addE("规格说明", specs.empty() ? aPart.title : specs);
    }

    if (elec.items.empty())
    {
        addE("规格参数", specs.empty() ? "-" : specs);
    }
    sections.push_back(std::move(elec));

    // Section 2: Package, Mechanical Height & Sourcing
    SpecSection pkg;
    pkg.title = "封装与采购";
    const std::string fpDisp = aFootprint
        ? (aFootprint->standard_code + " (" + FormatMm(aFootprint->body_w_mm) + "×" + FormatMm(aFootprint->body_h_mm) + "mm)")
        : (!aPart.package_code.empty() ? aPart.package_code : aPart.footprint_id);
    const double effHeight = (aPart.height_mm > 0.05) ? aPart.height_mm
                             : ((aFootprint && aFootprint->body_z_mm > 0.05) ? aFootprint->body_z_mm : 0.0);
    pkg.items.push_back({"型号 MPN", aPart.mpn.empty() ? aPart.value : aPart.mpn, true});
    pkg.items.push_back({"品牌厂商", aPart.manufacturer.empty() ? "-" : aPart.manufacturer, false});
    pkg.items.push_back({"封装", fpDisp.empty() ? "未绑定" : fpDisp, false});
    pkg.items.push_back({"高度", effHeight > 0.05 ? (FormatMm(effHeight) + " mm") : "-", effHeight > 0.05});
    pkg.items.push_back({"立创编号",
                         aPart.lcsc_part.empty()
                             ? "自建"
                             : (aPart.lcsc_part + (LowerAscii(aPart.jlcpcb_class) == "basic" ? " · 基础库" : " · 扩展库")),
                         !aPart.lcsc_part.empty()});
    pkg.items.push_back({"符号", aPart.symbol_lib_id.empty() ? "-" : aPart.symbol_lib_id, false});
    sections.push_back(std::move(pkg));

    return sections;
}

// ============================================================================
// Cascading Major Category -> Sub-Category & Package Options
// ============================================================================
std::vector<CategorySubOption> GetSubCategoriesForMajorCategory(const std::string& aCategory)
{
    if (aCategory == "resistor")
        return {{"", "全部电阻"}, {"r_1pct", "1% 精密"}, {"r_0r", "0Ω 跳线"}, {"r_0402", "高密 0402"}};
    if (aCategory == "capacitor")
        return {{"", "全部电容"}, {"c_x7r", "X7R 去耦"}, {"c_x5r", "X5R 储能"}, {"c_c0g", "C0G 晶振"}};
    if (aCategory == "inductor")
        return {{"", "全部电感"}, {"l_pwr", "一体成型功率电感"}, {"l_chip", "叠层电感"}, {"l_fb", "滤波磁珠"}};
    if (aCategory == "discrete")
        return {{"", "全部分立"}, {"d_schottky", "肖特基"}, {"d_switch", "开关二极管"}, {"d_tvs", "TVS/ESD"},
                {"d_led", "LED"}, {"q_nmos", "N-MOS"}, {"q_pmos", "P-MOS"}, {"q_bjt", "三极管"}};
    if (aCategory == "power_ic")
        return {{"", "全部电源"}, {"p_ldo", "LDO 线性稳压"}, {"p_buck", "Buck 同步降压"}, {"p_chg", "锂电充电"}};
    if (aCategory == "mcu_mpu")
        return {{"", "全部处理器"}, {"m_arm", "ARM Cortex-M"}, {"m_wifi", "Wi-Fi/BLE 无线"}, {"m_multi", "多分区主控"}};
    if (aCategory == "analog_logic")
        return {{"", "全部模拟"}, {"a_opamp", "运放/定时"}, {"a_usb", "USB 转串口"}, {"a_mem", "Flash/EEPROM"}, {"a_mux", "I2C 开关"}};
    if (aCategory == "connector_mech")
        return {{"", "全部接口"}, {"c_usbc", "USB-C"}, {"c_hdr", "2.54mm 排针"}, {"c_xtal", "无源晶振"}, {"c_sw", "按键/测试点"}};
    return {{"", "全部"}, {"all_passive", "阻容感"}, {"all_discrete", "分立器件"}, {"all_power", "电源芯片"},
            {"all_mcu", "处理器/MCU"}, {"all_analog", "模拟/存储"}, {"all_conn", "接口/晶振"}};
}

std::vector<CategorySubOption> GetPackageOptionsForMajorCategory(const std::string& aCategory)
{
    if (aCategory == "resistor")
        return {{"", "全部封装"}, {"0402", "0402"}, {"0603", "0603"}, {"0805", "0805"}, {"1206", "1206"}};
    if (aCategory == "capacitor")
        return {{"", "全部封装"}, {"0402", "0402"}, {"0603", "0603"}, {"0805", "0805"}, {"1206", "1206"}};
    if (aCategory == "inductor")
        return {{"", "全部封装"}, {"0603", "0603"}, {"0805", "0805"}, {"4x4", "4×4 一体成型"}, {"6.5x6.5", "6.5×6.5 大电流"}};
    if (aCategory == "discrete")
        return {{"", "全部封装"}, {"0603", "0603 (LED)"}, {"sod-123", "SOD-123"}, {"sma", "SMA"}, {"sot-23-3", "SOT-23-3"}, {"soic-8", "SOIC-8"}};
    if (aCategory == "power_ic")
        return {{"", "全部封装"}, {"sot-23-3", "SOT-23-3"}, {"sot-23-5", "SOT-23-5"}, {"sot-23-6", "SOT-23-6"},
                {"sot-223", "SOT-223"}, {"soic-8", "SOIC-8"}, {"to-252", "TO-252"}};
    if (aCategory == "mcu_mpu")
        return {{"", "全部封装"}, {"qfn-16", "QFN-16"}, {"qfn-32", "QFN-32"}, {"qfn-56", "QFN-56"},
                {"lqfp-48", "LQFP-48"}, {"lqfp-100", "LQFP-100"}, {"bga", "BGA / WLCSP"}, {"wroom", "无线模组"}};
    if (aCategory == "analog_logic")
        return {{"", "全部封装"}, {"soic-8", "SOIC-8"}, {"qfn-24", "QFN-24"}, {"tssop-20", "TSSOP-20"}};
    if (aCategory == "connector_mech")
        return {{"", "全部封装"}, {"3225", "SMD-3225 晶振"}, {"usb", "USB-C 16P"}, {"pinheader", "2.54mm 排针"}, {"sw", "贴片按键"}, {"tp", "测试点"}};
    return {{"", "全部封装"}, {"0402", "0402"}, {"0603", "0603"}, {"0805", "0805"}, {"1206", "1206"},
            {"sod", "SOD/SMA"}, {"sot-23", "SOT-23"}, {"sot-223", "SOT-223"}, {"soic", "SOIC"},
            {"qfn", "QFN"}, {"lqfp", "LQFP"}, {"bga", "BGA / WLCSP"}, {"usb", "USB-C"}, {"pinheader", "2.54 排针"}};
}

bool MatchesPartSubCategory(const library::PartRecord& aPart,
                            const std::string&         aMajorCategory,
                            const std::string&         aSubKey)
{
    (void)aMajorCategory;
    if (aSubKey.empty()) return true;
    const std::string hay = LowerAscii(aPart.part_id + " " + aPart.title + " " + aPart.symbol_lib_id + " " +
                                       aPart.value + " " + aPart.footprint_id + " " + aPart.package_code + " " +
                                       aPart.specs + " " + aPart.keywords + " " + aPart.spec_tag);

    if (aSubKey == "all_passive") return aPart.category == "resistor" || aPart.category == "capacitor" || aPart.category == "inductor";
    if (aSubKey == "all_discrete") return aPart.category == "discrete";
    if (aSubKey == "all_power") return aPart.category == "power_ic";
    if (aSubKey == "all_mcu") return aPart.category == "mcu_mpu";
    if (aSubKey == "all_analog") return aPart.category == "analog_logic";
    if (aSubKey == "all_conn") return aPart.category == "connector_mech";

    if (aSubKey == "r_1pct") return hay.find("1%") != std::string::npos && LowerAscii(aPart.value) != "0r";
    if (aSubKey == "r_0r") return LowerAscii(aPart.value) == "0r" || hay.find("跳线") != std::string::npos;
    if (aSubKey == "r_0402") return hay.find("0402") != std::string::npos;

    if (aSubKey == "c_x7r") return hay.find("x7r") != std::string::npos;
    if (aSubKey == "c_x5r") return hay.find("x5r") != std::string::npos;
    if (aSubKey == "c_c0g") return hay.find("c0g") != std::string::npos || hay.find("np0") != std::string::npos;

    if (aSubKey == "l_pwr") return hay.find("l_pwr") != std::string::npos || hay.find("一体成型") != std::string::npos;
    if (aSubKey == "l_chip") return hay.find("叠层") != std::string::npos || (hay.find("0805") != std::string::npos && hay.find("磁珠") == std::string::npos);
    if (aSubKey == "l_fb") return hay.find("磁珠") != std::string::npos || hay.find(":fb") != std::string::npos;

    if (aSubKey == "d_schottky") return hay.find("肖特基") != std::string::npos || hay.find("schottky") != std::string::npos;
    if (aSubKey == "d_switch") return hay.find("开关二极管") != std::string::npos || hay.find("1n4148") != std::string::npos;
    if (aSubKey == "d_tvs") return hay.find("tvs") != std::string::npos || hay.find("esd") != std::string::npos;
    if (aSubKey == "d_led") return hay.find("led") != std::string::npos;
    if (aSubKey == "q_nmos") return hay.find("nmos") != std::string::npos;
    if (aSubKey == "q_pmos") return hay.find("pmos") != std::string::npos;
    if (aSubKey == "q_bjt") return hay.find("npn") != std::string::npos || hay.find("pnp") != std::string::npos || hay.find("三极管") != std::string::npos;

    if (aSubKey == "p_ldo") return hay.find("ldo") != std::string::npos;
    if (aSubKey == "p_buck") return hay.find("buck") != std::string::npos || hay.find("降压") != std::string::npos;
    if (aSubKey == "p_chg") return hay.find("charger") != std::string::npos || hay.find("充电") != std::string::npos;

    if (aSubKey == "m_arm") return hay.find("arm") != std::string::npos || hay.find("cortex") != std::string::npos;
    if (aSubKey == "m_wifi") return hay.find("wi-fi") != std::string::npos || hay.find("wifi") != std::string::npos || hay.find("xtensa") != std::string::npos;
    if (aSubKey == "m_multi") return hay.find("多分区") != std::string::npos || hay.find("lqfp-48") != std::string::npos || hay.find("lqfp-100") != std::string::npos || hay.find("qfn-56") != std::string::npos || hay.find("esp32") != std::string::npos;

    if (aSubKey == "a_opamp") return hay.find("运放") != std::string::npos || hay.find("定时") != std::string::npos;
    if (aSubKey == "a_usb") return hay.find("usb") != std::string::npos || hay.find("串口") != std::string::npos;
    if (aSubKey == "a_mem") return hay.find("eeprom") != std::string::npos || hay.find("flash") != std::string::npos;
    if (aSubKey == "a_mux") return hay.find("多路") != std::string::npos || hay.find("pca9548") != std::string::npos;

    if (aSubKey == "c_usbc") return hay.find("usb") != std::string::npos || hay.find("type-c") != std::string::npos;
    if (aSubKey == "c_hdr") return hay.find("排针") != std::string::npos || hay.find("hdr") != std::string::npos;
    if (aSubKey == "c_xtal") return hay.find("晶振") != std::string::npos || hay.find("crystal") != std::string::npos;
    if (aSubKey == "c_sw") return hay.find("按键") != std::string::npos || hay.find("测试点") != std::string::npos;

    return true;
}

// ============================================================================
// FootprintPreviewCanvas — 2D Pad + Interactive Drag-to-Rotate 3D Package
// ============================================================================
FootprintPreviewCanvas::FootprintPreviewCanvas(wxWindow* aParent, int aHeightDip, bool aDark, bool aCompact)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxSize(-1, aHeightDip), wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_compact(aCompact)
    , m_resizeSettleTimer(this)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(FromDIP(aCompact ? 110 : 260), FromDIP(aHeightDip)));
    Bind(wxEVT_PAINT, &FootprintPreviewCanvas::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        m_frameCacheDirty = true;
        Refresh(false);
    }, m_resizeSettleTimer.GetId());
    Bind(wxEVT_LEFT_DOWN, &FootprintPreviewCanvas::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &FootprintPreviewCanvas::onLeftUp, this);
    Bind(wxEVT_MOTION, &FootprintPreviewCanvas::onMotion, this);
    Bind(wxEVT_MOUSEWHEEL, &FootprintPreviewCanvas::onMouseWheel, this);
    Bind(wxEVT_LEFT_DCLICK, &FootprintPreviewCanvas::onLeftDClick, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &FootprintPreviewCanvas::onCaptureLost, this);
}

void FootprintPreviewCanvas::invalidateFrameCache()
{
    m_frameCacheDirty = true;
    Refresh(false);
}

void FootprintPreviewCanvas::SetData(const library::FootprintRecord*          aRec,
                                     const library::FootprintPreviewGeometry& aGeom)
{
    if (aRec)
    {
        m_hasRec = true;
        m_rec    = *aRec;
    }
    else
    {
        m_hasRec = false;
        m_rec    = library::FootprintRecord{};
    }
    m_geom   = aGeom;
    m_zoom2D = 1.0;
    m_pan2DX = 0.0;
    m_pan2DY = 0.0;
    m_highlightPadNum.clear();
    if (m_view3D)
    {
        loadExternal3dMeshIfNeeded();
    }
    invalidateFrameCache();
}

void FootprintPreviewCanvas::SetPartContext(const library::PartRecord* aPart)
{
    m_partCategory = aPart ? aPart->category : std::string();
    m_partValue    = aPart ? aPart->value : std::string();
    m_partHeightMm = aPart ? aPart->height_mm : 0.0;
    invalidateFrameCache();
}

void FootprintPreviewCanvas::SetView3D(bool aEnable3D)
{
    if (m_view3D != aEnable3D)
    {
        m_view3D = aEnable3D;
        if (m_view3D)
        {
            loadExternal3dMeshIfNeeded();
        }
        SetCursor(m_view3D ? wxCursor(wxCURSOR_SIZING) : wxNullCursor);
        invalidateFrameCache();
    }
}

void FootprintPreviewCanvas::SetRotation3D(double aYawDeg, double aPitchDeg, double aZoom)
{
    m_yawDeg   = aYawDeg;
    m_pitchDeg = std::clamp(aPitchDeg, -88.0, 88.0);
    m_zoom3D   = std::clamp(aZoom, 0.45, 8.0);
    invalidateFrameCache();
}

void FootprintPreviewCanvas::Reset3DView()
{
    m_yawDeg   = -36.0;
    m_pitchDeg = 34.0;
    m_zoom3D   = 1.0;
    invalidateFrameCache();
}

void FootprintPreviewCanvas::Reset2DView()
{
    m_zoom2D = 1.0;
    m_pan2DX = 0.0;
    m_pan2DY = 0.0;
    invalidateFrameCache();
}

void FootprintPreviewCanvas::SetShowDimensions(bool aShow)
{
    m_showDims = aShow;
    invalidateFrameCache();
}

void FootprintPreviewCanvas::SetHighlightedPadNumber(const std::string& aPadNum)
{
    if (m_highlightPadNum != aPadNum)
    {
        m_highlightPadNum = aPadNum;
        invalidateFrameCache();
    }
}

void FootprintPreviewCanvas::loadExternal3dMeshIfNeeded()
{
    const std::string pathStr = m_hasRec ? lixteen::util::PathToUtf8(m_rec.model_3d_path) : std::string();
    if (pathStr == m_loadedMeshPath) return;

    m_loadedMeshPath  = pathStr;
    m_loadedMeshFaces.clear();
    m_loadedMeshValid = false;
    m_loadedMeshMinZ  = 0.0;
    m_loadedMeshMaxZ  = 0.0;
    m_loadedMeshSpan  = 2.0;

    if (!m_hasRec || m_rec.model_3d_path.empty() || lixteen::util::IsUncOrDevicePath(m_rec.model_3d_path)) return;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(m_rec.model_3d_path, ec)) return;
    const std::string ext = LowerAscii(lixteen::util::PathToUtf8(m_rec.model_3d_path.extension()));
    if (ext != ".wrl") return;

    // Lightweight VRML2 IndexedFaceSet loader (converts KiCad 0.1-inch units * 2.54 -> mm, capped at 2400 tris)
    std::ifstream ifs(m_rec.model_3d_path, std::ios::binary);
    if (!ifs.is_open()) return;
    const std::string txt((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (txt.empty() || txt.size() > 16 * 1024 * 1024) return;

    std::size_t pos = 0;
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9, minZ = 1e9, maxZ = -1e9;
    std::vector<LoadedMeshFace> faces;
    faces.reserve(512);
    const bool procedural = txt.find("# Lixteen EDA Procedural 3D Model: ") < 64;
    auto includeVertex = [&](double x, double y, double z) {
        minX = (std::min)(minX, x); maxX = (std::max)(maxX, x);
        minY = (std::min)(minY, y); maxY = (std::max)(maxY, y);
        minZ = (std::min)(minZ, z); maxZ = (std::max)(maxZ, z);
    };

    while ((pos = txt.find("Shape", pos)) != std::string::npos && faces.size() < 2400)
    {
        const std::size_t shapeStart = pos;
        const std::size_t nextShape = txt.find("Shape", pos + 5);
        const std::string_view chunk = (nextShape == std::string::npos)
                                           ? std::string_view(txt).substr(pos)
                                           : std::string_view(txt).substr(pos, nextShape - pos);
        pos = (nextShape == std::string::npos) ? txt.size() : nextShape;

        wxColour matCol(164, 174, 188);
        if (const std::size_t dc = chunk.find("diffuseColor"); dc != std::string_view::npos)
        {
            std::istringstream cs(std::string(chunk.substr(dc + 12, (std::min<std::size_t>)(48, chunk.size() - dc - 12))));
            double r = 0.6, g = 0.6, b = 0.6;
            if (cs >> r >> g >> b)
            {
                matCol = wxColour(static_cast<unsigned char>(std::clamp(r * 255.0, 16.0, 245.0)),
                                  static_cast<unsigned char>(std::clamp(g * 255.0, 16.0, 245.0)),
                                  static_cast<unsigned char>(std::clamp(b * 255.0, 16.0, 245.0)));
            }
        }

        // EmitVrmlBox writes a single translation per box. Its leads, base
        // and polarity stripe participate in both the mesh and the Z extent.
        // Do not infer the transform of arbitrary third-party VRML scenes.
        constexpr std::string_view boxTag = "geometry Box { size ";
        if (const auto box = chunk.find(boxTag); procedural && box != std::string_view::npos)
        {
            const std::size_t begin = shapeStart > 160 ? shapeStart - 160 : 0;
            const auto prefix = std::string_view(txt).substr(begin, shapeStart - begin);
            const auto transform = prefix.rfind("Transform {");
            if (transform == std::string_view::npos) continue;
            std::istringstream move{std::string(prefix.substr(transform + 11))};
            std::istringstream size{std::string(chunk.substr(box + boxTag.size(), 96))};
            std::string translate, children, bracket;
            double x, y, z, w, h, d;
            if (!(move >> translate >> x >> y >> z >> children >> bracket) || translate != "translation"
                || children != "children" || bracket != "[" || !(size >> w >> h >> d)
                || !(w > 0 && h > 0 && d > 0)
                || !(std::abs(x) + std::abs(y) + std::abs(z) + w + h + d < 1e6))
                continue;
            std::array<std::array<double, 3>, 8> corners;
            for (int i = 0; i < 8; ++i)
            {
                auto& v = corners[i];
                v = {(x + ((i & 1) ? w : -w) * .5) * 2.54,
                     (y + ((i & 2) ? h : -h) * .5) * 2.54,
                     (z + ((i & 4) ? d : -d) * .5) * 2.54};
                includeVertex(v[0], v[1], v[2]);
            }
            constexpr int sides[][4] = {{0,2,3,1}, {4,5,7,6}, {0,1,5,4},
                                        {2,6,7,3}, {0,4,6,2}, {1,3,7,5}};
            for (const auto& s : sides)
            {
                if (faces.size() + 2 > 2400) break;
                faces.push_back({corners[s[0]], corners[s[1]], corners[s[2]], matCol});
                faces.push_back({corners[s[0]], corners[s[2]], corners[s[3]], matCol});
            }
            continue;
        }
        const std::size_t ptPos = chunk.find("point");
        const std::size_t ciPos = chunk.find("coordIndex");
        if (ptPos == std::string_view::npos || ciPos == std::string_view::npos) continue;
        const std::size_t pOpen  = chunk.find('[', ptPos);
        const std::size_t pClose = (pOpen != std::string_view::npos) ? chunk.find(']', pOpen) : std::string_view::npos;
        const std::size_t iOpen  = chunk.find('[', ciPos);
        const std::size_t iClose = (iOpen != std::string_view::npos) ? chunk.find(']', iOpen) : std::string_view::npos;
        if (pClose == std::string_view::npos || iClose == std::string_view::npos) continue;

        std::string pStr(chunk.substr(pOpen + 1, pClose - pOpen - 1));
        std::replace(pStr.begin(), pStr.end(), ',', ' ');
        std::istringstream pss(pStr);
        std::vector<std::array<double, 3>> verts;
        double vx = 0, vy = 0, vz = 0;
        while (pss >> vx >> vy >> vz && verts.size() < 200000)
        {
            if (!std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz)) continue;
            const double mx = vx * 2.54;
            const double my = vy * 2.54;
            const double mz = vz * 2.54;
            if (!std::isfinite(mx) || !std::isfinite(my) || !std::isfinite(mz)) continue;
            includeVertex(mx, my, mz);
            verts.push_back({mx, my, mz});
        }
        if (verts.size() < 3) continue;

        std::string iStr(chunk.substr(iOpen + 1, iClose - iOpen - 1));
        std::replace(iStr.begin(), iStr.end(), ',', ' ');
        std::istringstream iss(iStr);
        std::vector<int> poly;
        int idx = 0;
        while (iss >> idx)
        {
            if (idx < 0)
            {
                if (poly.size() >= 3)
                {
                    for (std::size_t k = 1; k + 1 < poly.size() && faces.size() < 2400; ++k)
                    {
                        const int a = poly[0], b = poly[k], c = poly[k + 1];
                        if (a >= 0 && b >= 0 && c >= 0 &&
                            static_cast<std::size_t>(a) < verts.size() &&
                            static_cast<std::size_t>(b) < verts.size() &&
                            static_cast<std::size_t>(c) < verts.size())
                        {
                            faces.push_back({verts[static_cast<std::size_t>(a)],
                                             verts[static_cast<std::size_t>(b)],
                                             verts[static_cast<std::size_t>(c)],
                                             matCol});
                        }
                    }
                }
                poly.clear();
            }
            else
            {
                poly.push_back(idx);
            }
        }
    }

    if (faces.size() >= 4 && maxX > minX)
    {
        const double cx = (minX + maxX) * 0.5;
        const double cy = (minY + maxY) * 0.5;
        for (auto& f : faces)
        {
            f.v0[0] -= cx; f.v0[1] -= cy; f.v0[2] -= minZ;
            f.v1[0] -= cx; f.v1[1] -= cy; f.v1[2] -= minZ;
            f.v2[0] -= cx; f.v2[1] -= cy; f.v2[2] -= minZ;
        }
        m_loadedMeshFaces = std::move(faces);
        m_loadedMeshMinZ  = 0.0;
        m_loadedMeshMaxZ  = (std::max)(0.2, maxZ - minZ);
        m_loadedMeshSpan  = (std::max)({maxX - minX, maxY - minY, m_loadedMeshMaxZ, 1.0});
        m_loadedMeshValid = true;
    }
}

void FootprintPreviewCanvas::ApplyTheme(bool aDark)
{
    if (m_dark != aDark)
    {
        m_dark = aDark;
        invalidateFrameCache();
    }
    else
    {
        Refresh(false);
    }
}

void FootprintPreviewCanvas::onLeftDown(wxMouseEvent& aEvt)
{
    const wxPoint pos = aEvt.GetPosition();
    if (m_btn2dRect.Contains(pos))
    {
        SetView3D(false);
        return;
    }
    if (m_btn3dRect.Contains(pos))
    {
        SetView3D(true);
        return;
    }
    if (!m_view3D && m_btnDimRect.Contains(pos))
    {
        SetShowDimensions(!m_showDims);
        return;
    }
    if (m_view3D && m_btnIsoRect.Contains(pos))
    {
        SetRotation3D(-36.0, 34.0, m_zoom3D);
        return;
    }
    if (m_view3D && m_btnTopRect.Contains(pos))
    {
        SetRotation3D(0.0, 87.0, m_zoom3D);
        return;
    }
    if (m_view3D && m_btnBotRect.Contains(pos))
    {
        SetRotation3D(0.0, -87.0, m_zoom3D);
        return;
    }
    if (m_btnResetRect.Contains(pos))
    {
        if (m_view3D) Reset3DView();
        else Reset2DView();
        return;
    }
    m_dragging    = true;
    m_lastDragPos = pos;
    if (!HasCapture()) CaptureMouse();
    aEvt.Skip();
}

void FootprintPreviewCanvas::onLeftUp(wxMouseEvent& aEvt)
{
    if (m_dragging)
    {
        m_dragging = false;
        if (HasCapture()) ReleaseMouse();
    }
    aEvt.Skip();
}

void FootprintPreviewCanvas::onCaptureLost(wxMouseCaptureLostEvent&)
{
    m_dragging = false;
}

void FootprintPreviewCanvas::onMotion(wxMouseEvent& aEvt)
{
    const wxPoint pos = aEvt.GetPosition();
    if (m_dragging)
    {
        const int dx = pos.x - m_lastDragPos.x;
        const int dy = pos.y - m_lastDragPos.y;
        m_lastDragPos = pos;
        if (m_view3D)
        {
            m_yawDeg += dx * 0.85;
            m_pitchDeg = std::clamp(m_pitchDeg + dy * 0.65, -88.0, 88.0);
        }
        else
        {
            m_pan2DX += dx;
            m_pan2DY += dy;
        }
        invalidateFrameCache();
        return;
    }
    if (m_btn2dRect.Contains(pos) || m_btn3dRect.Contains(pos) || m_btnResetRect.Contains(pos) ||
        (!m_view3D && m_btnDimRect.Contains(pos)) ||
        (m_view3D && (m_btnIsoRect.Contains(pos) || m_btnTopRect.Contains(pos) || m_btnBotRect.Contains(pos))))
    {
        SetCursor(wxCursor(wxCURSOR_HAND));
    }
    else if (m_view3D || m_zoom2D > 1.01)
    {
        SetCursor(wxCursor(wxCURSOR_SIZING));
    }
    else
    {
        SetCursor(wxNullCursor);
    }
    aEvt.Skip();
}

void FootprintPreviewCanvas::onMouseWheel(wxMouseEvent& aEvt)
{
    const int rot = aEvt.GetWheelRotation();
    if (rot == 0)
    {
        aEvt.Skip();
        return;
    }
    if (m_view3D)
    {
        const double factor = (rot > 0) ? 1.15 : (1.0 / 1.15);
        m_zoom3D = std::clamp(m_zoom3D * factor, 0.45, 8.0);
        invalidateFrameCache();
        return;
    }
    if (aEvt.ControlDown())
    {
        const double factor = (rot > 0) ? 1.18 : (1.0 / 1.18);
        m_zoom2D = std::clamp(m_zoom2D * factor, 0.60, 10.0);
        invalidateFrameCache();
        return;
    }
    aEvt.Skip();
}

void FootprintPreviewCanvas::onLeftDClick(wxMouseEvent& aEvt)
{
    const wxPoint pos = aEvt.GetPosition();
    if (!m_btn2dRect.Contains(pos) && !m_btn3dRect.Contains(pos) && !m_btnResetRect.Contains(pos))
    {
        if (m_view3D) Reset3DView();
        else if (m_zoom2D > 1.05 || std::abs(m_pan2DX) > 2.0 || std::abs(m_pan2DY) > 2.0) Reset2DView();
        else SetView3D(true);
    }
}

void FootprintPreviewCanvas::onPaint(wxPaintEvent&)
{
    wxPaintDC    paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 4 || sz.y <= 4) return;

    if (!m_frameCacheDirty && m_frameCache.IsOk())
    {
        const wxSize cachedSz = m_frameCache.GetSize();
        if (cachedSz == sz)
        {
            paintDc.DrawBitmap(m_frameCache, 0, 0, false);
            return;
        }
        if (!m_dragging)
        {
            wxMemoryDC srcDc(m_frameCache);
            paintDc.StretchBlit(0, 0, sz.x, sz.y, &srcDc, 0, 0, cachedSz.x, cachedSz.y);
            srcDc.SelectObject(wxNullBitmap);
            m_resizeSettleTimer.StartOnce(40);
            return;
        }
    }

    if (!m_frameCache.IsOk() || m_frameCache.GetSize() != sz)
        m_frameCache.Create(sz.x, sz.y, 24);
    if (!m_frameCache.IsOk()) return;

    wxMemoryDC dc(m_frameCache);
    const wxColour canvasBg = m_dark ? wxColour(17, 22, 32) : wxColour(23, 30, 44);
    const wxColour borderC  = m_dark ? wxColour(48, 56, 72) : wxColour(64, 76, 98);
    dc.SetBackground(wxBrush(canvasBg));
    dc.Clear();

    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            if (m_view3D) paint3D(*gc, sz);
            else paint2D(*gc, sz, canvasBg);

            paintModeToggle(*gc, sz);

            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(wxPen(borderC, 1.0));
            gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));
        }
    }
    dc.SelectObject(wxNullBitmap);
    m_frameCacheDirty   = false;
    m_lastVectorPaintMs = wxGetLocalTimeMillis().GetValue();
    paintDc.DrawBitmap(m_frameCache, 0, 0, false);
}

void FootprintPreviewCanvas::paintModeToggle(wxGraphicsContext& gc, const wxSize& sz)
{
    const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.5);
    gc.SetFont(f, wxColour(255, 255, 255));

    double sampleW = 0, sampleH = 0, sd = 0, se = 0;
    gc.GetTextExtent(wxS("3D"), &sampleW, &sampleH, &sd, &se);
    const int h   = std::max(FromDIP(18), static_cast<int>(std::ceil(sampleH)) + FromDIP(6));
    const int bw  = std::max(FromDIP(22), static_cast<int>(std::ceil(sampleW)) + FromDIP(10));
    const int pad = FromDIP(6);
    const int y0  = FromDIP(6);
    int curRight  = sz.x - pad;

    // 2D | 3D capsule at far top-right
    const int capW = bw * 2 + 4;
    const int capX = curRight - capW;
    if (capX < FromDIP(8))
    {
        m_btn2dRect = m_btn3dRect = m_btnResetRect = m_btnDimRect = m_btnIsoRect = m_btnTopRect = m_btnBotRect = wxRect();
        return;
    }

    gc.SetBrush(wxBrush(wxColour(15, 23, 42, 224)));
    gc.SetPen(wxPen(wxColour(71, 85, 105, 190), 1.0));
    gc.DrawRoundedRectangle(capX - 1, y0 - 1, capW + 2, h + 2, (h + 2) * 0.5);

    m_btn2dRect = wxRect(capX, y0, bw, h);
    m_btn3dRect = wxRect(capX + bw + 2, y0, bw, h);
    curRight    = capX - FromDIP(4);

    auto drawSeg = [&](const wxRect& r, const char* lbl, bool active) {
        if (active)
        {
            gc.SetBrush(wxBrush(wxColour(37, 99, 235)));
            gc.SetPen(*wxTRANSPARENT_PEN);
            gc.DrawRoundedRectangle(r.x, r.y, r.width, r.height, r.height * 0.5);
        }
        gc.SetFont(f, active ? wxColour(255, 255, 255) : wxColour(148, 163, 184));
        double tw = 0, th = 0, td = 0, te = 0;
        const wxString ws = wxString::FromUTF8(lbl);
        gc.GetTextExtent(ws, &tw, &th, &td, &te);
        gc.DrawText(ws, r.x + (r.width - tw) * 0.5, r.y + (r.height - th) * 0.5);
    };
    drawSeg(m_btn2dRect, "2D", !m_view3D);
    drawSeg(m_btn3dRect, "3D", m_view3D);

    const int minRightX = FromDIP(m_compact ? 64 : 74);  // Preserve left package badge clearance

    auto tryDrawSmallBtn = [&](const char* lbl, bool active) -> wxRect {
        const wxString ws = wxString::FromUTF8(lbl);
        gc.SetFont(f, active ? wxColour(255, 255, 255) : wxColour(190, 206, 228));
        double tw = 0, th = 0, td = 0, te = 0;
        gc.GetTextExtent(ws, &tw, &th, &td, &te);
        const int w = std::max(FromDIP(22), static_cast<int>(std::ceil(tw)) + FromDIP(10));
        if (curRight - w < minRightX) return wxRect();
        curRight -= w;
        const wxRect r(curRight, y0, w, h);
        curRight -= FromDIP(3);
        gc.SetBrush(wxBrush(active ? wxColour(37, 99, 235, 220) : wxColour(30, 41, 59, 220)));
        gc.SetPen(wxPen(active ? wxColour(96, 165, 250) : wxColour(71, 85, 105), 0.9));
        gc.DrawRoundedRectangle(r.x, r.y, r.width, r.height, FromDIP(5));
        gc.DrawText(ws, r.x + (r.width - tw) * 0.5, r.y + (r.height - th) * 0.5);
        return r;
    };

    m_btnResetRect = tryDrawSmallBtn("重置", false);

    if (m_view3D)
    {
        m_btnDimRect = wxRect();
        if (!m_compact)
        {
            m_btnBotRect = tryDrawSmallBtn("底", m_pitchDeg < -60.0);
            m_btnTopRect = tryDrawSmallBtn("顶", m_pitchDeg > 70.0);
            m_btnIsoRect = tryDrawSmallBtn("等轴", m_pitchDeg >= 15.0 && m_pitchDeg <= 55.0);
        }
        else
        {
            m_btnBotRect = tryDrawSmallBtn("底", m_pitchDeg < -60.0);
            m_btnTopRect = wxRect();
            m_btnIsoRect = wxRect();
        }
    }
    else
    {
        m_btnIsoRect = wxRect();
        m_btnTopRect = wxRect();
        m_btnBotRect = wxRect();
        m_btnDimRect = tryDrawSmallBtn("标尺", m_showDims);
    }
}

void FootprintPreviewCanvas::paint2D(wxGraphicsContext& gc, const wxSize& sz, const wxColour& canvasBg)
{
    constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;

    if (m_geom.missing_disk_mod || (!m_hasRec && m_geom.pads.empty()))
    {
        const bool unbound = (!m_hasRec && m_geom.pads.empty());
        wxFont titleF = GetFont();
        titleF.SetPointSize(m_compact ? 8 : 9);
        titleF.SetWeight(wxFONTWEIGHT_BOLD);
        gc.SetFont(titleF, unbound ? wxColour(148, 163, 184) : wxColour(251, 191, 36));
        const wxString t1 = wxString::FromUTF8(unbound ? "未绑定 PCB 封装" : "未找到本地 .kicad_mod 封装文件");
        double tw = 0, th = 0, td = 0, te = 0;
        gc.GetTextExtent(t1, &tw, &th, &td, &te);
        gc.DrawText(t1, (sz.x - tw) * 0.5, sz.y * 0.42 - th * 0.5);

        wxFont subF = GetFont();
        subF.SetPointSize(7);
        gc.SetFont(subF, wxColour(186, 198, 218));
        const wxString t2 = wxString::FromUTF8(
            unbound ? "点击「编辑」可为此器件绑定标准封装"
                    : "严格保真模式：拒绝合成假焊盘，请重新入库或指定封装路径");
        gc.GetTextExtent(t2, &tw, &th, &td, &te);
        gc.DrawText(t2, (std::max)(static_cast<double>(FromDIP(8)), (sz.x - tw) * 0.5), sz.y * 0.56);
        return;
    }

    double minX = (m_geom.crtyd_w_mm > 0.2) ? (-m_geom.crtyd_w_mm * 0.5) : 1e9;
    double maxX = (m_geom.crtyd_w_mm > 0.2) ? ( m_geom.crtyd_w_mm * 0.5) : -1e9;
    double minY = (m_geom.crtyd_h_mm > 0.2) ? (-m_geom.crtyd_h_mm * 0.5) : 1e9;
    double maxY = (m_geom.crtyd_h_mm > 0.2) ? ( m_geom.crtyd_h_mm * 0.5) : -1e9;
    if (m_geom.from_real_disk_file && !m_geom.pads.empty())
    {
        // Real disk footprints may be off-center (e.g. pin-1 origin connectors) — compute exact bounds!
        minX = 1e9; maxX = -1e9; minY = 1e9; maxY = -1e9;
    }
    for (const auto& p : m_geom.pads)
    {
        const double rad = std::abs(p.rot_deg) * kDeg2Rad;
        const double c   = std::abs(std::cos(rad));
        const double s   = std::abs(std::sin(rad));
        const double rw  = p.w_mm * c + p.h_mm * s;
        const double rh  = p.w_mm * s + p.h_mm * c;
        minX = (std::min)(minX, p.x_mm - rw * 0.55);
        maxX = (std::max)(maxX, p.x_mm + rw * 0.55);
        minY = (std::min)(minY, p.y_mm - rh * 0.55);
        maxY = (std::max)(maxY, p.y_mm + rh * 0.55);
    }
    for (const auto& seg : m_geom.silk_lines)
    {
        minX = (std::min)(minX, (std::min)(seg[0], seg[2]));
        maxX = (std::max)(maxX, (std::max)(seg[0], seg[2]));
        minY = (std::min)(minY, (std::min)(seg[1], seg[3]));
        maxY = (std::max)(maxY, (std::max)(seg[1], seg[3]));
    }
    if (minX > maxX || minY > maxY)
    {
        minX = -2.0; maxX = 2.0; minY = -1.5; maxY = 1.5;
    }
    const double worldW = (std::max)(0.8, maxX - minX);
    const double worldH = (std::max)(0.8, maxY - minY);
    const double padTop = FromDIP(28);
    const double padBot = FromDIP(22);
    const double padX   = FromDIP(m_compact ? 14 : 22);
    const double availW = (std::max)(20.0, static_cast<double>(sz.x) - padX * 2.0);
    const double availH = (std::max)(20.0, static_cast<double>(sz.y) - padTop - padBot);
    const double scale  = (std::min)(availW / worldW, availH / worldH) * m_zoom2D;
    const double cx     = sz.x * 0.5 + m_pan2DX;
    const double cy     = padTop + availH * 0.5 + m_pan2DY;
    const double wCx    = (minX + maxX) * 0.5;
    const double wCy    = (minY + maxY) * 0.5;

    auto toSX = [&](double wx) -> double { return cx + (wx - wCx) * scale; };
    auto toSY = [&](double wy) -> double { return cy + (wy - wCy) * scale; };

    gc.PushState();
    const double clipW = (std::max)(1.0, static_cast<double>(sz.x) - FromDIP(4));
    const double clipH = (std::max)(1.0, static_cast<double>(sz.y) - padTop - padBot + FromDIP(4));
    gc.Clip(FromDIP(2), padTop - FromDIP(2), clipW, clipH);

    gc.SetPen(wxPen(wxColour(44, 54, 72), 1.0));
    gc.StrokeLine(cx, padTop + 3, cx, sz.y - padBot - 3);
    gc.StrokeLine(padX, cy, sz.x - padX, cy);

    if (!m_geom.from_real_disk_file && m_geom.crtyd_w_mm > 0.2 && m_geom.crtyd_h_mm > 0.2)
    {
        wxPen crtydPen(wxColour(100, 116, 139), 1.0, wxPENSTYLE_SHORT_DASH);
        gc.SetPen(crtydPen);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.DrawRectangle(toSX(-m_geom.crtyd_w_mm * 0.5), toSY(-m_geom.crtyd_h_mm * 0.5),
                         m_geom.crtyd_w_mm * scale, m_geom.crtyd_h_mm * scale);
    }

    if (m_geom.from_real_disk_file && !m_geom.silk_lines.empty())
    {
        // Render authentic F.SilkS segments from the real .kicad_mod file!
        gc.SetPen(wxPen(wxColour(218, 226, 238), 1.2));
        for (const auto& seg : m_geom.silk_lines)
        {
            gc.StrokeLine(toSX(seg[0]), toSY(seg[1]), toSX(seg[2]), toSY(seg[3]));
        }
    }
    else if (m_geom.body_w_mm > 0.2 && m_geom.body_h_mm > 0.2)
    {
        const double bx = toSX((m_geom.from_real_disk_file ? wCx : 0.0) - m_geom.body_w_mm * 0.5);
        const double by = toSY((m_geom.from_real_disk_file ? wCy : 0.0) - m_geom.body_h_mm * 0.5);
        const double bw = m_geom.body_w_mm * scale;
        const double bh = m_geom.body_h_mm * scale;
        gc.SetBrush(wxBrush(wxColour(30, 39, 54, 150)));
        gc.SetPen(wxPen(wxColour(203, 213, 225), 1.2));
        if (m_hasRec && m_rec.mount_type == "MECH") gc.DrawEllipse(bx, by, bw, bh);
        else gc.DrawRoundedRectangle(bx, by, bw, bh, 2.0);
    }

    wxFont padFont = GetFont();
    padFont.SetPointSize(7);
    padFont.SetWeight(wxFONTWEIGHT_BOLD);

    for (std::size_t i = 0; i < m_geom.pads.size(); ++i)
    {
        const auto&  pad    = m_geom.pads[i];
        const double pw     = (std::max)(2.4, pad.w_mm * scale);
        const double ph     = (std::max)(2.4, pad.h_mm * scale);
        const double pcx    = toSX(pad.x_mm);
        const double pcy    = toSY(pad.y_mm);
        const bool   isPin1 = (pad.number == "1" || pad.number == "A" || pad.number == "A1" || i == 0);
        const bool   rotated = (std::abs(pad.rot_deg) > 0.5);

        gc.PushState();
        gc.Translate(pcx, pcy);
        if (rotated) gc.Rotate(-pad.rot_deg * kDeg2Rad);

        const double lx = -pw * 0.5;
        const double ly = -ph * 0.5;

        if (pad.is_thru_hole)
        {
            gc.SetBrush(wxBrush(wxColour(218, 173, 66)));
            gc.SetPen(wxPen(isPin1 ? wxColour(253, 224, 71) : wxColour(245, 198, 92), isPin1 ? 1.5 : 1.0));
            if (isPin1 && !pad.is_circle) gc.DrawRoundedRectangle(lx, ly, pw, ph, (std::min)(pw, ph) * 0.18);
            else gc.DrawEllipse(lx, ly, pw, ph);
            if (pad.drill_mm > 0.05)
            {
                const double dr = (std::max)(2.0, pad.drill_mm * scale);
                gc.SetBrush(wxBrush(canvasBg));
                gc.SetPen(*wxTRANSPARENT_PEN);
                gc.DrawEllipse(-dr * 0.5, -dr * 0.5, dr, dr);
            }
        }
        else
        {
            gc.SetBrush(wxBrush(wxColour(219, 77, 70)));
            gc.SetPen(wxPen(isPin1 ? wxColour(245, 158, 11) : wxColour(242, 114, 108), isPin1 ? 1.5 : 0.85));
            if (pad.is_circle) gc.DrawEllipse(lx, ly, pw, ph);
            else gc.DrawRoundedRectangle(lx, ly, pw, ph, (std::min)(pw, ph) * 0.22);
        }
        gc.PopState();

        const double rad = std::abs(pad.rot_deg) * kDeg2Rad;
        const double effW = pw * std::abs(std::cos(rad)) + ph * std::abs(std::sin(rad));
        const double effH = pw * std::abs(std::sin(rad)) + ph * std::abs(std::cos(rad));
        if (!pad.number.empty() && effW >= FromDIP(12) && effH >= FromDIP(11))
        {
            const wxString numStr = wxString::FromUTF8(pad.number);
            double tw = 0, th = 0, td = 0, te = 0;
            gc.SetFont(padFont, wxColour(255, 255, 255));
            gc.GetTextExtent(numStr, &tw, &th, &td, &te);
            if (tw <= effW + 2.0) gc.DrawText(numStr, pcx - tw * 0.5, pcy - th * 0.5);
        }

        // Pin<->Pad cross-highlight ring for LRC Verify Drawer
        if (!m_highlightPadNum.empty() && LowerAscii(pad.number) == LowerAscii(m_highlightPadNum))
        {
            gc.SetBrush(*wxTRANSPARENT_BRUSH);
            gc.SetPen(wxPen(wxColour(56, 189, 248), 2.2));
            gc.DrawRoundedRectangle(pcx - effW * 0.5 - 3.0, pcy - effH * 0.5 - 3.0, effW + 6.0, effH + 6.0, 3.0);
        }
    }

    // Optional Auto-Dimension Ruler Overlay (Span X/Y, Pitch, Body)
    if (m_showDims && !m_geom.pads.empty())
    {
        double pMinX = 1e9, pMaxX = -1e9, pMinY = 1e9, pMaxY = -1e9;
        for (const auto& p : m_geom.pads)
        {
            pMinX = (std::min)(pMinX, p.x_mm);
            pMaxX = (std::max)(pMaxX, p.x_mm);
            pMinY = (std::min)(pMinY, p.y_mm);
            pMaxY = (std::max)(pMaxY, p.y_mm);
        }
        const double spanX = pMaxX - pMinX;
        const double spanY = pMaxY - pMinY;
        wxFont dimF = GetFont();
        dimF.SetPointSize(7);
        dimF.SetWeight(wxFONTWEIGHT_BOLD);
        gc.SetPen(wxPen(wxColour(56, 189, 248, 210), 1.1));
        if (spanX > 0.1)
        {
            const double x1 = toSX(pMinX), x2 = toSX(pMaxX);
            const double dy = toSY(maxY) + FromDIP(9);
            gc.StrokeLine(x1, dy, x2, dy);
            gc.StrokeLine(x1, dy - 3, x1, dy + 3);
            gc.StrokeLine(x2, dy - 3, x2, dy + 3);
            gc.SetFont(dimF, wxColour(125, 211, 252));
            const wxString sxLbl = wxString::FromUTF8(FormatMm(spanX) + " mm");
            double tw = 0, th = 0, td = 0, te = 0;
            gc.GetTextExtent(sxLbl, &tw, &th, &td, &te);
            gc.DrawText(sxLbl, (x1 + x2 - tw) * 0.5, dy + 1);
        }
        if (spanY > 0.1)
        {
            const double y1 = toSY(pMinY), y2 = toSY(pMaxY);
            const double dx = toSX(maxX) + FromDIP(9);
            gc.StrokeLine(dx, y1, dx, y2);
            gc.StrokeLine(dx - 3, y1, dx + 3, y1);
            gc.StrokeLine(dx - 3, y2, dx + 3, y2);
            gc.SetFont(dimF, wxColour(125, 211, 252));
            gc.DrawText(wxString::FromUTF8(FormatMm(spanY) + " mm"), dx + 3, (y1 + y2) * 0.5 - FromDIP(5));
        }
    }
    gc.PopState();

    wxFont badgeFont = GetFont();
    badgeFont.SetPointSize(7);
    badgeFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);

    const std::string codeStr = m_hasRec ? m_rec.standard_code : "2D";
    wxString drawCode = wxString::FromUTF8(codeStr);
    const double maxBadgeW = std::max<double>(FromDIP(42), sz.x - FromDIP(m_compact ? 156 : 196));
    double ctw = 0.0, cth = 0.0, ctd = 0.0, cte = 0.0;
    gc.SetFont(badgeFont, wxColour(255, 255, 255));
    gc.GetTextExtent(drawCode, &ctw, &cth, &ctd, &cte);
    if (ctw + FromDIP(14) > maxBadgeW && drawCode.length() > 4)
    {
        while (drawCode.length() > 4)
        {
            drawCode.RemoveLast();
            gc.GetTextExtent(drawCode + wxS("…"), &ctw, &cth, &ctd, &cte);
            if (ctw + FromDIP(14) <= maxBadgeW)
                break;
        }
        drawCode += wxS("…");
    }
    double w1 = 0.0;
    DrawPillBadge(gc, badgeFont, drawCode,
                  FromDIP(7), FromDIP(6), FromDIP(17),
                  wxColour(37, 99, 235, 210), wxColour(96, 165, 250, 140),
                  wxColour(255, 255, 255), FromDIP(6), &w1);
    if (!m_compact)
    {
        const int pinCnt = m_geom.from_real_disk_file
                               ? static_cast<int>(m_geom.pads.size())
                               : (m_hasRec ? m_rec.pin_count : static_cast<int>(m_geom.pads.size()));
        const std::string tagStr = std::to_string(pinCnt) + "P · " + (m_hasRec ? m_rec.mount_type : "SMD");
        DrawPillBadge(gc, badgeFont,
                      wxString::FromUTF8(tagStr),
                      FromDIP(11) + w1, FromDIP(6), FromDIP(17),
                      wxColour(30, 41, 59, 220), wxColour(71, 85, 105),
                      wxColour(226, 232, 240), FromDIP(6));
    }

    wxFont infoFont = GetFont();
    infoFont.SetPointSize(7);
    gc.SetFont(infoFont, wxColour(178, 194, 218));
    const double hMm = m_hasRec ? m_rec.body_z_mm : 0.0;
    const std::string zoomPct = std::to_string(static_cast<int>(std::lround(m_zoom2D * 100.0))) + "%";
    std::string info = m_compact
        ? (FormatMm(m_geom.body_w_mm) + "×" + FormatMm(m_geom.body_h_mm) + (hMm > 0.05 ? ("×" + FormatMm(hMm)) : "") + "mm")
        : ("P" + (m_geom.pitch_mm > 0.05 ? FormatMm(m_geom.pitch_mm) : std::string("-")) +
           " · " + FormatMm(m_geom.body_w_mm) + "×" + FormatMm(m_geom.body_h_mm) +
           (hMm > 0.05 ? ("×H" + FormatMm(hMm)) : "") + "mm · " + zoomPct);
    gc.DrawText(wxString::FromUTF8(info), FromDIP(8), sz.y - FromDIP(18));
}

void FootprintPreviewCanvas::paint3D(wxGraphicsContext& gc, const wxSize& sz)
{
    // Subtle studio gradient backdrop for 3D viewer
    wxGraphicsBrush bgGrad = gc.CreateLinearGradientBrush(
        0, 0, 0, sz.y, wxColour(20, 28, 44), wxColour(12, 16, 26));
    gc.SetBrush(bgGrad);
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.DrawRectangle(0, 0, sz.x, sz.y);

    if (m_geom.missing_disk_mod || (!m_hasRec && m_geom.pads.empty()))
    {
        const bool unbound = (!m_hasRec && m_geom.pads.empty());
        wxFont titleF = GetFont();
        titleF.SetPointSize(m_compact ? 8 : 9);
        titleF.SetWeight(wxFONTWEIGHT_BOLD);
        gc.SetFont(titleF, unbound ? wxColour(148, 163, 184) : wxColour(251, 191, 36));
        const wxString t1 = wxString::FromUTF8(unbound ? "未绑定 PCB 封装（无 3D 模型）" : "未找到本地 .kicad_mod 封装文件");
        double tw = 0, th = 0, td = 0, te = 0;
        gc.GetTextExtent(t1, &tw, &th, &td, &te);
        gc.DrawText(t1, (sz.x - tw) * 0.5, sz.y * 0.44 - th * 0.5);

        if (unbound)
        {
            wxFont subF = GetFont();
            subF.SetPointSize(7);
            gc.SetFont(subF, wxColour(148, 163, 184));
            const wxString t2 = wxString::FromUTF8("点击「编辑」可选择并绑定封装");
            gc.GetTextExtent(t2, &tw, &th, &td, &te);
            gc.DrawText(t2, (std::max)(static_cast<double>(FromDIP(8)), (sz.x - tw) * 0.5), sz.y * 0.58);
        }
        return;
    }

    // Center real-disk off-origin footprints around their pad center for clean 3D orbit
    double offX = 0.0, offY = 0.0;
    if (m_geom.from_real_disk_file && !m_geom.pads.empty())
    {
        double pMinX = 1e9, pMaxX = -1e9, pMinY = 1e9, pMaxY = -1e9;
        for (const auto& p : m_geom.pads)
        {
            pMinX = (std::min)(pMinX, p.x_mm);
            pMaxX = (std::max)(pMaxX, p.x_mm);
            pMinY = (std::min)(pMinY, p.y_mm);
            pMaxY = (std::max)(pMaxY, p.y_mm);
        }
        offX = (pMinX + pMaxX) * 0.5;
        offY = (pMinY + pMaxY) * 0.5;
    }

    const double bw   = (std::max)(0.6, m_geom.body_w_mm > 0.2 ? m_geom.body_w_mm : (m_hasRec ? m_rec.body_w_mm : 3.0));
    const double bh   = (std::max)(0.4, m_geom.body_h_mm > 0.2 ? m_geom.body_h_mm : (m_hasRec ? m_rec.body_h_mm : 2.0));
    const double cw   = (std::max)(bw + 0.8, m_geom.crtyd_w_mm);
    const double ch   = (std::max)(bh + 0.8, m_geom.crtyd_h_mm);
    const std::string fam = m_hasRec ? LowerAscii(m_rec.package_family) : std::string();
    const std::string fid = m_hasRec ? LowerAscii(m_rec.footprint_id + " " + m_rec.standard_code) : std::string();

    double bz = (m_hasRec && m_rec.body_z_mm > 0.15) ? m_rec.body_z_mm : 1.0;
    if (fam == "chip") bz = (bw <= 1.1) ? 0.45 : (bw <= 1.8 ? 0.62 : 0.85);
    else if (fam == "power_ind") bz = (std::max)(1.8, bw * 0.48);
    else if (fid.find("sot-223") != std::string::npos) bz = 1.65;
    else if (fid.find("to-252") != std::string::npos) bz = 2.30;
    else if (fid.find("sot-23") != std::string::npos) bz = 1.05;
    else if (fid.find("sod") != std::string::npos || fid.find("sma") != std::string::npos) bz = (bw >= 3.5) ? 2.1 : 1.15;
    else if (fid.find("qfn") != std::string::npos || fid.find("dfn") != std::string::npos) bz = 0.80;
    else if (fid.find("usb") != std::string::npos) bz = 3.20;
    else if (fid.find("pinheader") != std::string::npos || fid.find("hdr") != std::string::npos) bz = 2.50;
    else if (fid.find("crystal") != std::string::npos || fid.find("3225") != std::string::npos) bz = 0.80;
    const bool usePartHeight = std::isfinite(m_partHeightMm) && m_partHeightMm > 0.0;
    if (usePartHeight)
        bz = m_partHeightMm;

    std::vector<Quad3D> quads;
    quads.reserve(260);

    // 1. Subtle reference plane bounds (NO fake green PCB slab — Bottom View stays 100% unobstructed!)
    const double pcbW = cw * 0.5 + 0.55;
    const double pcbH = ch * 0.5 + 0.55;
    if (m_loadedMeshValid && !m_loadedMeshFaces.empty())
    {
        bz = (std::max)(0.25, m_loadedMeshMaxZ);
        for (const auto& mf : m_loadedMeshFaces)
        {
            const Vec3 p0{mf.v0[0], mf.v0[1], mf.v0[2]};
            const Vec3 p1{mf.v1[0], mf.v1[1], mf.v1[2]};
            const Vec3 p2{mf.v2[0], mf.v2[1], mf.v2[2]};
            quads.push_back({{{p0, p1, p2, p2}}, mf.color, wxColour(), true, 2});
        }
    }
    else
    {
        // 2. ENIG Gold / Tin PCB Pads (visible cleanly from BOTH Top and Bottom View!)
        constexpr double kPadDeg2Rad = 3.14159265358979323846 / 180.0;
        for (const auto& p : m_geom.pads)
        {
            const wxColour padCol = p.is_thru_hole ? wxColour(226, 184, 72) : wxColour(216, 174, 74);
            const double px = p.x_mm - offX;
            const double py = p.y_mm - offY;
            if (std::abs(p.rot_deg) > 0.5)
            {
                const double r  = -p.rot_deg * kPadDeg2Rad;
                const double ca = std::cos(r), sa = std::sin(r);
                const double hw = p.w_mm * 0.5, hh = p.h_mm * 0.5;
                auto rotPt = [&](double lx, double ly) -> Vec3 {
                    return {px + lx * ca - ly * sa, py + lx * sa + ly * ca, 0.015};
                };
                quads.push_back({{{rotPt(-hw, -hh), rotPt(hw, -hh), rotPt(hw, hh), rotPt(-hw, hh)}},
                                 padCol, wxColour(170, 132, 46), true, 1});
            }
            else
            {
                AddTopQuad(quads, px - p.w_mm * 0.5, px + p.w_mm * 0.5,
                           py - p.h_mm * 0.5, py + p.h_mm * 0.5,
                           0.015, padCol, wxColour(170, 132, 46), 1);
            }
        }
    }

    const wxColour metalSilver(206, 214, 224);
    const wxColour metalEdge(138, 150, 166);
    const wxColour metalGold(236, 194, 78);
    const wxColour epoxyDark(46, 52, 62);
    const wxColour epoxyEdge(28, 33, 42);

    // 3. Realistic 3D Package Geometry by Family (skipped when real external 3D mesh loaded)
    if (m_loadedMeshValid && !m_loadedMeshFaces.empty())
    {
        // Real external 3D mesh already populated above
    }
    else if (fam == "chip")
    {
        const bool isLed = (fid.find("led") != std::string::npos || LowerAscii(m_partValue).find("led") != std::string::npos);
        const bool isCap = (fid.rfind("c_", 0) == 0 || m_partCategory == "capacitor");
        const bool isInd = (fid.rfind("l_", 0) == 0 || m_partCategory == "inductor");
        const double capW = bw * 0.22;

        // End-cap tin electrodes
        AddBoxQuads(quads, -bw * 0.5, -bw * 0.5 + capW, -bh * 0.5, bh * 0.5, 0.03, bz + 0.02, metalSilver, metalEdge);
        AddBoxQuads(quads, bw * 0.5 - capW, bw * 0.5, -bh * 0.5, bh * 0.5, 0.03, bz + 0.02, metalSilver, metalEdge);

        if (isLed)
        {
            // White ceramic base + glowing tinted dome lens
            AddBoxQuads(quads, -bw * 0.5 + capW * 0.8, bw * 0.5 - capW * 0.8, -bh * 0.5, bh * 0.5, 0.03, bz * 0.55,
                        wxColour(238, 240, 244), wxColour(180, 188, 200));
            const std::string lv = LowerAscii(m_partValue);
            wxColour lensCol(244, 76, 76);
            if (lv.find("green") != std::string::npos) lensCol = wxColour(42, 214, 118);
            else if (lv.find("blue") != std::string::npos) lensCol = wxColour(62, 148, 255);
            AddBoxQuads(quads, -bw * 0.24, bw * 0.24, -bh * 0.36, bh * 0.36, bz * 0.55, bz * 1.15, lensCol, ShadeColor(lensCol, 0.72));
        }
        else if (isCap)
        {
            // Classic MLCC warm ceramic tan body
            AddBoxQuads(quads, -bw * 0.5 + capW * 0.9, bw * 0.5 - capW * 0.9, -bh * 0.48, bh * 0.48, 0.04, bz,
                        wxColour(182, 134, 86), wxColour(132, 92, 54));
        }
        else if (isInd)
        {
            // Dark slate ferrite bead / chip inductor
            AddBoxQuads(quads, -bw * 0.5 + capW * 0.9, bw * 0.5 - capW * 0.9, -bh * 0.48, bh * 0.48, 0.04, bz,
                        wxColour(78, 86, 98), wxColour(50, 56, 66));
        }
        else
        {
            // Chip resistor: white alumina substrate + matte charcoal resistive film top
            AddBoxQuads(quads, -bw * 0.5 + capW * 0.9, bw * 0.5 - capW * 0.9, -bh * 0.48, bh * 0.48, 0.04, bz * 0.78,
                        wxColour(228, 232, 238), wxColour(168, 174, 184));
            AddTopQuad(quads, -bw * 0.5 + capW, bw * 0.5 - capW, -bh * 0.44, bh * 0.44, bz * 0.80,
                       wxColour(38, 44, 54), wxColour(24, 28, 36));
        }
    }
    else if (fam == "power_ind")
    {
        // Molded shielded power inductor cube + beveled metallic top pad markers
        AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, 0.08, bz,
                    wxColour(82, 88, 98), wxColour(54, 60, 70));
        AddTopQuad(quads, -bw * 0.42, bw * 0.42, -bh * 0.42, bh * 0.42, bz + 0.02,
                   wxColour(96, 103, 114), wxColour(68, 74, 84));
        // Side solder terminals wrapping underneath
        for (const auto& p : m_geom.pads)
        {
            AddBoxQuads(quads, p.x_mm - p.w_mm * 0.35, p.x_mm + p.w_mm * 0.35,
                        p.y_mm - p.h_mm * 0.38, p.y_mm + p.h_mm * 0.38,
                        0.03, 0.32, metalSilver, metalEdge);
        }
    }
    else if (fid.find("pinheader") != std::string::npos || fid.find("hdr") != std::string::npos || fid.find("conn_xh") != std::string::npos)
    {
        // Black plastic header housing + tall gold square pins
        AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, 0.04, bz,
                    wxColour(40, 44, 52), wxColour(24, 28, 34));
        for (const auto& p : m_geom.pads)
        {
            const double pw = 0.32;
            AddBoxQuads(quads, p.x_mm - pw, p.x_mm + pw, p.y_mm - pw, p.y_mm + pw,
                        0.04, bz + 3.2, metalGold, wxColour(176, 136, 36));
        }
    }
    else if (fid.find("usb") != std::string::npos)
    {
        // Stainless steel Type-C receptacle shell + dark recessed mouth
        AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, 0.05, bz,
                    wxColour(188, 198, 210), wxColour(124, 136, 152));
        AddBoxQuads(quads, -bw * 0.38, bw * 0.38, bh * 0.44, bh * 0.52, bz * 0.20, bz * 0.80,
                    wxColour(28, 32, 40), wxColour(18, 22, 28));
    }
    else if (fid.find("esp32") != std::string::npos || fid.find("wroom") != std::string::npos)
    {
        // Module carrier PCB + metallic RF shield can + PCB antenna zone
        AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, 0.05, 0.85,
                    wxColour(32, 38, 48), wxColour(20, 24, 32));
        AddBoxQuads(quads, -bw * 0.44, bw * 0.44, -bh * 0.18, bh * 0.46, 0.85, 2.80,
                    wxColour(198, 206, 216), wxColour(138, 148, 160));
        AddTopQuad(quads, -bw * 0.38, bw * 0.38, -bh * 0.44, -bh * 0.24, 0.88,
                   wxColour(214, 174, 72), wxColour(164, 128, 44));
    }
    else if (fid.find("crystal") != std::string::npos || fid.find("3225") != std::string::npos)
    {
        // Ceramic base + brushed metallic champagne lid
        AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, 0.04, bz * 0.45,
                    wxColour(54, 58, 66), wxColour(34, 38, 46));
        AddBoxQuads(quads, -bw * 0.46, bw * 0.46, -bh * 0.46, bh * 0.46, bz * 0.45, bz,
                    wxColour(216, 196, 150), wxColour(156, 138, 98));
    }
    else if (fid.find("sw_") != std::string::npos)
    {
        // Tactile push switch housing + round actuator button
        AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, 0.04, bz * 0.72,
                    wxColour(220, 224, 232), wxColour(152, 160, 174));
        AddBoxQuads(quads, -bw * 0.22, bw * 0.22, -bh * 0.22, bh * 0.22, bz * 0.72, bz * 1.25,
                    wxColour(48, 54, 66), wxColour(28, 32, 40));
    }
    else if (m_hasRec && m_rec.mount_type == "MECH")
    {
        // Mounting hole copper ring
        AddBoxQuads(quads, -bw * 0.55, bw * 0.55, -bh * 0.55, bh * 0.55, 0.01, 0.05,
                    metalGold, wxColour(164, 124, 34));
    }
    else
    {
        // IC / Diode / SOT / SOIC / TSSOP / QFN / LQFP / BGA / WLCSP
        const bool isQfn   = (fid.find("qfn") != std::string::npos || fid.find("dfn") != std::string::npos);
        const bool isWlcsp = (fid.find("wlcsp") != std::string::npos || fid.find("csp-") != std::string::npos || fid.find("csp_") != std::string::npos);
        const bool isBga   = (fid.find("bga") != std::string::npos || isWlcsp);
        const bool isDiode = (fid.find("sod") != std::string::npos || fid.find("sma") != std::string::npos);
        const double standoff = isQfn ? 0.04 : (isBga ? 0.28 : 0.14);

        if (isBga && !isWlcsp)
        {
            // Authentic BGA: layer 2 = silver solder balls (added below),
            // layer 3 = dark-green BT interposer substrate, layer 4 = slightly inset charcoal epoxy overmold
            const double subTop = standoff + 0.26;
            AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, standoff, subTop,
                        wxColour(22, 74, 44), wxColour(14, 48, 28), 3);
            AddBoxQuads(quads, -bw * 0.47, bw * 0.47, -bh * 0.47, bh * 0.47, subTop, (std::max)(bz, subTop + 0.55),
                        epoxyDark, epoxyEdge, 4);
        }
        else if (isWlcsp)
        {
            // Authentic WLCSP: dark silicon die cleanly above solder bumps (layer 3)
            AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, standoff, (std::max)(bz, standoff + 0.35),
                        wxColour(40, 46, 56), wxColour(24, 28, 36), 3);
        }
        else
        {
            // Molded black epoxy package body
            AddBoxQuads(quads, -bw * 0.5, bw * 0.5, -bh * 0.5, bh * 0.5, standoff, bz, epoxyDark, epoxyEdge, 3);
        }

        const double topMarkZ = isBga ? ((std::max)(bz, standoff + 0.26 + 0.55) + 0.025) : (bz + 0.025);
        if (isDiode)
        {
            // Silver cathode polarity stripe near Pin 1 (left end)
            AddTopQuad(quads, -bw * 0.44, -bw * 0.26, -bh * 0.46, bh * 0.46, bz + 0.02,
                       wxColour(210, 218, 228), wxColour(150, 160, 174), 5);
        }
        else
        {
            // Pin-1 / Ball-A1 laser recess marker cleanly on top face (layer 5)
            double p1x = -bw * 0.34, p1y = -bh * 0.34;
            if (!m_geom.pads.empty())
            {
                const auto& p1 = m_geom.pads.front();
                p1x = std::clamp(p1.x_mm * 0.55, -bw * 0.36, bw * 0.36);
                p1y = std::clamp(p1.y_mm * 0.55, -bh * 0.36, bh * 0.36);
            }
            const double dotR = (std::clamp)((std::min)(bw, bh) * 0.075, 0.12, 0.45);
            AddTopQuad(quads, p1x - dotR, p1x + dotR, p1y - dotR, p1y + dotR, topMarkZ,
                       wxColour(220, 228, 240), wxColour(), 5);
        }

        // Metallic leads / fillets / solder balls connecting body to pads (skip for custom real-disk connectors)
        const bool isCustomRealConn = (m_geom.from_real_disk_file && (fam == "connector" || fam == "conn" || m_geom.pads.size() > 64));
        const double leadH = (std::clamp)(bz * 0.22, 0.12, 0.30);
        const double midZ  = standoff + (bz - standoff) * 0.38;
        constexpr double kLeadDeg2Rad = 3.14159265358979323846 / 180.0;
        for (const auto& p : m_geom.pads)
        {
            if (isCustomRealConn) break;
            const double px = p.x_mm - offX;
            const double py = p.y_mm - offY;
            const double rad = std::abs(p.rot_deg) * kLeadDeg2Rad;
            const double pwEff = p.w_mm * std::abs(std::cos(rad)) + p.h_mm * std::abs(std::sin(rad));
            const double phEff = p.w_mm * std::abs(std::sin(rad)) + p.h_mm * std::abs(std::cos(rad));
            if (isBga)
            {
                const double r = (std::min)(pwEff, phEff) * 0.38;
                AddBoxQuads(quads, px - r, px + r, py - r, py + r, 0.03, standoff, metalSilver, metalEdge);
                continue;
            }
            if (isQfn)
            {
                // Perimeter exposed side-wettable solder fillet
                if (std::abs(px) < bw * 0.32 && std::abs(py) < bh * 0.32) continue;  // skip EP inside
                AddBoxQuads(quads, px - pwEff * 0.38, px + pwEff * 0.38,
                            py - phEff * 0.38, py + phEff * 0.38,
                            0.03, 0.24, metalSilver, metalEdge);
                continue;
            }
            // Gull-wing or tab lead from body edge to pad
            const bool insideBody = (std::abs(px) < bw * 0.45 && std::abs(py) < bh * 0.45);
            if (insideBody) continue;

            // Foot resting on pad
            const double fw = pwEff * 0.62;
            const double fh = phEff * 0.62;
            AddBoxQuads(quads, px - fw * 0.5, px + fw * 0.5,
                        py - fh * 0.5, py + fh * 0.5,
                        0.03, leadH, metalSilver, metalEdge);

            // Shoulder bridging from body perimeter to pad center
            const double bxEdge = std::clamp(px, -bw * 0.5, bw * 0.5);
            const double byEdge = std::clamp(py, -bh * 0.5, bh * 0.5);
            const double sx0 = (std::min)(bxEdge, px) - (std::abs(bxEdge - px) < 0.05 ? fw * 0.42 : 0.0);
            const double sx1 = (std::max)(bxEdge, px) + (std::abs(bxEdge - px) < 0.05 ? fw * 0.42 : 0.0);
            const double sy0 = (std::min)(byEdge, py) - (std::abs(byEdge - py) < 0.05 ? fh * 0.42 : 0.0);
            const double sy1 = (std::max)(byEdge, py) + (std::abs(byEdge - py) < 0.05 ? fh * 0.42 : 0.0);
            AddBoxQuads(quads, sx0, sx1, sy0, sy1, leadH * 0.5, midZ, metalSilver, metalEdge);
        }
    }

    // 4. Camera Transform (Yaw around Z, Pitch around X) + Painter's Algorithm Sort
    constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
    const double yaw   = m_yawDeg * kDeg2Rad;
    const double pitch = m_pitchDeg * kDeg2Rad;
    const double cy = std::cos(yaw), sy = std::sin(yaw);
    const double cp = std::cos(pitch), sp = std::sin(pitch);

    const double maxSpan = m_loadedMeshValid
                               ? (std::max)(m_loadedMeshSpan * 1.15, 1.5)
                               : (std::max)({pcbW * 2.0, pcbH * 2.0, bz * 2.2, 2.0});
    const double availW  = (std::max)(30.0, static_cast<double>(sz.x) - FromDIP(24));
    const double availH  = (std::max)(30.0, static_cast<double>(sz.y) - FromDIP(46));
    const double baseSc  = (std::min)(availW, availH) * 0.72 * m_zoom3D / maxSpan;
    const double screenCx = sz.x * 0.5;
    const double screenCy = sz.y * 0.54;
    const double zCenter  = bz * 0.42;

    auto toCam = [&](const Vec3& v) -> Vec3 {
        const double zc = v.z - zCenter;
        // Rotate yaw around Z
        const double x1 = v.x * cy - v.y * sy;
        const double y1 = v.x * sy + v.y * cy;
        // Rotate pitch around X (supports full -88..+88 deg sphere including Bottom View!)
        const double y2 = y1 * sp - zc * cp;
        const double z2 = y1 * cp + zc * sp;
        return {x1, y2, z2};
    };

    const Vec3 lightDir = Normalize(m_pitchDeg >= 0.0 ? Vec3{-0.38, 0.48, 0.79} : Vec3{-0.38, -0.48, -0.79});
    const double camDist = maxSpan * 4.2;

    // Draw subtle translucent XY reference grid on z=0 (never obstructs Bottom View!)
    {
        auto projPt = [&](double x, double y, double z) -> wxPoint2DDouble {
            const Vec3 c = toCam({x, y, z});
            const double persp = camDist / (std::max)(1.0, camDist - c.z);
            return wxPoint2DDouble(screenCx + c.x * baseSc * persp, screenCy + c.y * baseSc * persp);
        };
        const double gHalf = maxSpan * 0.42;
        gc.SetPen(wxPen(wxColour(64, 78, 102, 75), 0.75));
        for (int i = -2; i <= 2; ++i)
        {
            const double v = gHalf * (static_cast<double>(i) / 2.0);
            const auto a1 = projPt(-gHalf, v, 0.0), b1 = projPt(gHalf, v, 0.0);
            const auto a2 = projPt(v, -gHalf, 0.0), b2 = projPt(v, gHalf, 0.0);
            gc.StrokeLine(a1.m_x, a1.m_y, b1.m_x, b1.m_y);
            gc.StrokeLine(a2.m_x, a2.m_y, b2.m_x, b2.m_y);
        }
    }

    std::vector<Quad3D*> visible;
    visible.reserve(quads.size());

    for (auto& q : quads)
    {
        std::array<Vec3, 4> cpPts;
        double sumZ = 0.0;
        for (int i = 0; i < 4; ++i)
        {
            cpPts[i] = toCam(q.pts[i]);
            sumZ += cpPts[i].z;
            // Larger camZ = closer to viewer -> stronger perspective enlargement
            const double persp = camDist / (std::max)(1.0, camDist - cpPts[i].z);
            q.screenPts[i] = wxPoint2DDouble(
                screenCx + cpPts[i].x * baseSc * persp,
                screenCy + cpPts[i].y * baseSc * persp);
        }
        const Vec3 nWorld = Normalize(Cross(q.pts[1] - q.pts[0], q.pts[2] - q.pts[0]));
        const Vec3 nCam   = Normalize(Cross(cpPts[1] - cpPts[0], cpPts[2] - cpPts[0]));
        // In this camera basis, +Z points toward the viewer; cull faces pointing away (nCam.z < 0).
        if (!q.doubleSided && nCam.z < -0.05) continue;

        const double diff  = (std::max)(0.0, Dot(nWorld, lightDir));
        const double shade = 0.50 + 0.58 * diff;
        q.shadedCol = ShadeColor(q.baseCol, shade);
        q.depth     = sumZ * 0.25;
        if (std::isfinite(q.depth)) visible.push_back(&q);
    }

    // When viewing from below (pitch < 0) or rendering a real 3D mesh, sort strictly by camera depth
    // so bottom pads / BGA balls draw cleanly in front of the package body!
    const bool depthOnlySort = (m_pitchDeg < 0.0 || m_loadedMeshValid);
    std::sort(visible.begin(), visible.end(), [depthOnlySort](const Quad3D* a, const Quad3D* b) {
        if (!depthOnlySort && a->layer != b->layer) return a->layer < b->layer;
        return a->depth < b->depth;
    });

    for (const Quad3D* q : visible)
    {
        wxGraphicsPath path = gc.CreatePath();
        path.MoveToPoint(q->screenPts[0]);
        path.AddLineToPoint(q->screenPts[1]);
        path.AddLineToPoint(q->screenPts[2]);
        path.AddLineToPoint(q->screenPts[3]);
        path.CloseSubpath();
        gc.SetBrush(wxBrush(q->shadedCol));
        gc.SetPen(q->edgeCol.IsOk() ? wxPen(q->edgeCol, 0.7) : wxPen(ShadeColor(q->shadedCol, 0.85), 0.45));
        gc.FillPath(path);
        gc.StrokePath(path);
    }

    // Top-left 3D badge & concise bottom status
    wxFont badgeFont = GetFont();
    badgeFont.SetPointSize(7);
    badgeFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    const std::string codeStr = m_hasRec ? ("3D · " + m_rec.standard_code) : "3D";
    DrawPillBadge(gc, badgeFont, wxString::FromUTF8(codeStr),
                  FromDIP(7), FromDIP(6), FromDIP(17),
                  wxColour(16, 185, 129, 200), wxColour(52, 211, 153, 140),
                  wxColour(255, 255, 255), FromDIP(6));

    const wxFont hintF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    gc.SetFont(hintF, wxColour(158, 176, 202));
    const std::string heightSource = m_loadedMeshValid ? "模型" : (usePartHeight ? "器件" : "估算");
    const std::string zStr = heightSource + " H " + FormatMm(bz) + " mm · " +
                             std::to_string(static_cast<int>(std::lround(m_zoom3D * 100.0))) + "%";
    gc.DrawText(wxString::FromUTF8(zStr), FromDIP(8), sz.y - FromDIP(18));
}


StructuredSpecPanel::StructuredSpecPanel(wxWindow* aParent, bool aDark, bool aCompact)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_compact(aCompact)
    , m_resizeSettleTimer(this)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(FromDIP(wxSize(aCompact ? 200 : 320, aCompact ? 115 : 220)));
    Bind(wxEVT_PAINT, &StructuredSpecPanel::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        m_frameCacheDirty = true;
        Refresh(false);
    }, m_resizeSettleTimer.GetId());
}

void StructuredSpecPanel::invalidateFrameCache()
{
    m_frameCacheDirty = true;
    Refresh(false);
}

void StructuredSpecPanel::SetPart(const library::PartRecord* aPart, const library::FootprintRecord* aFootprint)
{
    m_sections.clear();
    if (!aPart)
    {
        m_emptyText = "请从左侧列表选择元器件查看分类规格参数";
    }
    else
    {
        m_emptyText.clear();
        m_sections = BuildPartStructuredSpecs(*aPart, aFootprint);
    }
    invalidateFrameCache();
}

void StructuredSpecPanel::ApplyTheme(bool aDark)
{
    if (m_dark != aDark)
    {
        m_dark = aDark;
        invalidateFrameCache();
    }
    else
    {
        Refresh(false);
    }
}

void StructuredSpecPanel::onPaint(wxPaintEvent&)
{
    wxPaintDC             paintDc(this);
    const MacThemePalette pal = GetMacPalette(m_dark);
    const wxSize          sz  = GetClientSize();
    if (sz.x <= 4 || sz.y <= 4) return;

    if (!m_frameCacheDirty && m_frameCache.IsOk())
    {
        const wxSize cachedSz = m_frameCache.GetSize();
        if (cachedSz == sz)
        {
            paintDc.DrawBitmap(m_frameCache, 0, 0, false);
            return;
        }
        {
            wxMemoryDC srcDc(m_frameCache);
            paintDc.StretchBlit(0, 0, sz.x, sz.y, &srcDc, 0, 0, cachedSz.x, cachedSz.y);
            srcDc.SelectObject(wxNullBitmap);
            m_resizeSettleTimer.StartOnce(40);
            return;
        }
    }

    if (!m_frameCache.IsOk() || m_frameCache.GetSize() != sz)
        m_frameCache.Create(sz.x, sz.y, 24);
    if (!m_frameCache.IsOk()) return;

    wxMemoryDC dc(m_frameCache);
    struct CacheCommitGuard
    {
        wxMemoryDC& dc;
        wxPaintDC&  paintDc;
        wxBitmap&   bmp;
        bool&       dirty;
        long long&  stampMs;
        ~CacheCommitGuard()
        {
            dc.SelectObject(wxNullBitmap);
            dirty   = false;
            stampMs = wxGetLocalTimeMillis().GetValue();
            paintDc.DrawBitmap(bmp, 0, 0, false);
        }
    } commitGuard{dc, paintDc, m_frameCache, m_frameCacheDirty, m_lastVectorPaintMs};

    dc.SetBackground(wxBrush(pal.surfaceBg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    if (m_sections.empty())
    {
        const wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        gc->SetFont(f, pal.textSecondary);
        gc->DrawText(wxString::FromUTF8(m_emptyText), FromDIP(8), FromDIP(12));
        return;
    }

    wxFont secF = GetFont();
    secF.SetPointSize(8);
    secF.SetWeight(wxFONTWEIGHT_BOLD);

    wxFont lblF = GetFont();
    lblF.SetPointSize(7);

    wxFont valF = GetFont();
    valF.SetPointSize(m_compact ? 8 : 9);
    valF.SetWeight(wxFONTWEIGHT_SEMIBOLD);

    const double padX     = FromDIP(2);
    const double cellGap  = FromDIP(5);
    const double cellW    = (std::max)(60.0, (static_cast<double>(sz.x) - padX * 2.0 - cellGap) * 0.5);
    const double cellH    = FromDIP(m_compact ? 32 : 38);
    const double secGap   = FromDIP(m_compact ? 6 : 10);
    double       curY     = FromDIP(2);

    const wxColour cellBg     = m_dark ? wxColour(26, 32, 44) : wxColour(246, 248, 252);
    const wxColour cellBd     = m_dark ? wxColour(44, 52, 68) : wxColour(224, 230, 240);
    const wxColour hiCellBg   = m_dark ? wxColour(24, 38, 62) : wxColour(238, 245, 255);
    const wxColour hiCellBd   = m_dark ? wxColour(52, 92, 152) : wxColour(191, 219, 254);

    const size_t maxSecs = m_compact ? 1 : m_sections.size();
    for (size_t sIdx = 0; sIdx < maxSecs; ++sIdx)
    {
        const auto& sec = m_sections[sIdx];
        if (curY + FromDIP(18) > sz.y) break;

        // Section header bar with subtle accent dot
        gc->SetBrush(wxBrush(sIdx == 0 ? pal.accent : pal.textSecondary));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawEllipse(padX + FromDIP(1), curY + FromDIP(4), FromDIP(5), FromDIP(5));

        gc->SetFont(secF, sIdx == 0 ? pal.accentSoftFg : pal.textSecondary);
        gc->DrawText(wxString::FromUTF8(sec.title), padX + FromDIP(10), curY);
        curY += FromDIP(18);

        for (size_t i = 0; i < sec.items.size(); i += 2)
        {
            if (curY + cellH > sz.y + 2) break;
            const bool isSpanFull = (i + 1 >= sec.items.size());

            for (size_t col = 0; col < (isSpanFull ? 1 : 2); ++col)
            {
                const auto& kv = sec.items[i + col];
                const double x = padX + col * (cellW + cellGap);
                const double w = isSpanFull ? (cellW * 2.0 + cellGap) : cellW;

                gc->SetBrush(wxBrush(kv.highlight ? hiCellBg : cellBg));
                gc->SetPen(wxPen(kv.highlight ? hiCellBd : cellBd, 1.0));
                gc->DrawRoundedRectangle(x, curY, w, cellH, FromDIP(6));

                gc->Clip(x + FromDIP(7), curY + FromDIP(2), (std::max)(10.0, w - FromDIP(14)), cellH - FromDIP(4));
                gc->SetFont(lblF, pal.textSecondary);
                gc->DrawText(wxString::FromUTF8(kv.label), x + FromDIP(8), curY + FromDIP(4));

                gc->SetFont(valF, kv.highlight ? (m_dark ? wxColour(147, 197, 253) : wxColour(29, 78, 216)) : pal.textPrimary);
                gc->DrawText(wxString::FromUTF8(kv.value), x + FromDIP(8), curY + FromDIP(m_compact ? 16 : 19));
                gc->ResetClip();
            }
            curY += cellH + FromDIP(5);
        }
        curY += secGap - FromDIP(5);
    }
}

}  // namespace lixteen::wb
