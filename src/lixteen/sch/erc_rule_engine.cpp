#include <lixteen/sch/erc_rule_engine.h>

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace lixteen::sch
{
namespace
{

std::string Trim(std::string_view aSv)
{
    size_t b = 0;
    while (b < aSv.size() && std::isspace(static_cast<unsigned char>(aSv[b])))
        ++b;
    size_t e = aSv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(aSv[e - 1])))
        --e;
    return std::string(aSv.substr(b, e - b));
}

std::string ToUpperAscii(std::string_view aSv)
{
    std::string s(aSv);
    for (char& ch : s)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}

std::string StripHierPrefix(std::string_view aName)
{
    std::string s = Trim(aName);
    const size_t slash = s.rfind('/');
    if (slash != std::string::npos)
        s = s.substr(slash + 1);
    return s;
}

std::string ExtractAlphaPrefixUpper(std::string_view aRef)
{
    std::string t = Trim(aRef);
    std::string out;
    for (char ch : t)
    {
        if (std::isalpha(static_cast<unsigned char>(ch)))
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        else
            break;
    }
    return out;
}

std::vector<std::string> SplitAlphaNumTokensUpper(std::string_view aText)
{
    std::vector<std::string> tokens;
    std::string              cur;
    for (char ch : aText)
    {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (std::isalnum(u))
        {
            cur.push_back(static_cast<char>(std::toupper(u)));
        }
        else if (!cur.empty())
        {
            tokens.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty())
        tokens.push_back(std::move(cur));
    return tokens;
}

bool ContainsAnySubstr(const std::string& aUpper, const std::vector<const char*>& aNeedles)
{
    for (const char* n : aNeedles)
    {
        if (aUpper.find(n) != std::string::npos)
            return true;
    }
    return false;
}

bool IsLowOhmOrZeroOhmValue(std::string_view aValue)
{
    const std::string u = ToUpperAscii(Trim(aValue));
    if (u.empty() || u == "DNP" || u == "NC" || u == "NF" || u == "DNI")
        return false;
    if (u == "0" || u == "0R" || u == "0R0" || u == "0.0" || u == "0.0R" || u == "0OHM" || u == "0Ω"
        || u == "0.0Ω" || u == "SHORT" || u == "JUMPER")
        return true;

    // Parse simple low-ohm numeric values <= 22 Ohm (e.g. 0.01R, 0.1, 1R, 2R2, 4.7R, 10R, 22)
    // Reject k/M suffixes (e.g. 10K, 1M)
    if (u.find('K') != std::string::npos || u.find('M') != std::string::npos)
        return false;

    std::string numStr;
    bool        seenDot = false;
    for (size_t i = 0; i < u.size(); ++i)
    {
        const char c = u[i];
        if (std::isdigit(static_cast<unsigned char>(c)))
        {
            numStr.push_back(c);
        }
        else if ((c == '.' || c == 'R') && !seenDot)
        {
            seenDot = true;
            numStr.push_back('.');
        }
        else
        {
            break;
        }
    }
    if (numStr.empty() || numStr == ".")
        return false;
    try
    {
        const double val = std::stod(numStr);
        return val >= 0.0 && val <= 22.0;
    }
    catch (...)
    {
        return false;
    }
}

} // namespace

bool IsStandardPowerPortName(std::string_view aName)
{
    std::string u = ToUpperAscii(StripHierPrefix(aName));
    if (u.empty())
        return false;
    if (u.rfind("POWER:", 0) == 0)
        u = u.substr(6);

    static const char* const kExact[] = {
        "GND", "AGND", "DGND", "PGND", "SGND", "CGND", "EGND", "FGND", "GNDA", "GNDD", "GNDP",
        "EARTH", "PE", "CHASSIS", "VSS", "VSSA", "VSSD", "VEE", "COM",
        "VCC", "VCCA", "VCCD", "VDD", "VDDA", "VDDD", "VDDIO", "VDDQ", "AVDD", "DVDD", "PVDD", "IOVDD",
        "VBUS", "VBAT", "VIN", "VOUT", "VSYS", "VPP", "VREF", "PWR_FLAG",
        "5V", "+5V", "-5V", "3V3", "+3V3", "3.3V", "+3.3V", "1V8", "+1V8", "1.8V", "+1.8V",
        "1V2", "+1V2", "1.2V", "+1.2V", "1V5", "+1V5", "2V5", "+2V5", "0V9", "+0V9",
        "12V", "+12V", "-12V", "24V", "+24V", "48V", "+48V", "9V", "+9V"
    };
    for (const char* k : kExact)
    {
        if (u == k)
            return true;
    }

    static const char* const kPrefixes[] = {
        "GND_", "AGND_", "DGND_", "PGND_", "VSS_", "VCC_", "VDD_", "AVDD_", "DVDD_",
        "VBUS_", "VBAT_", "VSYS_", "VIN_", "VOUT_", "PWR_",
        "+3V", "+5V", "+1V", "+2V", "+12V", "+24V", "+48V", "-5V", "-12V", "-15V",
        "3V3_", "5V_", "12V_", "24V_", "1V8_", "1V2_"
    };
    for (const char* p : kPrefixes)
    {
        if (u.rfind(p, 0) == 0)
            return true;
    }

    // Numeric voltage rail pattern like +3.3VA, +5V_USB, 1V8_CORE, -5V_ANA
    if ((u[0] == '+' || u[0] == '-') && u.size() >= 3 && std::isdigit(static_cast<unsigned char>(u[1]))
        && u.find('V') != std::string::npos)
    {
        return true;
    }

    return false;
}

bool IsSeriesPowerPassiveComponent(std::string_view aRefDes,
                                   std::string_view aValue,
                                   int              aPinCount)
{
    if (aPinCount != 2)
        return false;

    const std::string pfx = ExtractAlphaPrefixUpper(aRefDes);
    const std::string val = ToUpperAscii(Trim(aValue));

    if (pfx == "FB" || pfx == "B" || pfx == "L" || pfx == "F" || pfx == "FU"
        || pfx == "PTC" || pfx == "JP" || pfx == "SJ" || pfx == "NT" || pfx == "FL")
    {
        return true;
    }

    if (pfx == "R" && IsLowOhmOrZeroOhmValue(val))
        return true;

    if (ContainsAnySubstr(val, { "BEAD", "FERRITE", "FUSE", "PTC", "POLY" }))
        return true;

    return false;
}

bool IsConnectorOrNonIcReference(std::string_view aRefDes,
                                 std::string_view aLibName,
                                 std::string_view aValue,
                                 int              aPinCount)
{
    const std::string pfx = ExtractAlphaPrefixUpper(aRefDes);
    const std::string lib = ToUpperAscii(aLibName);
    const std::string val = ToUpperAscii(aValue);

    // Explicitly exclude connectors, headers, sockets, testpoints, switches, passives, crystals, diodes
    static const char* const kNonIcPrefixes[] = {
        "J", "P", "CN", "CON", "CONN", "H", "HDR", "TP", "X", "Y", "SW", "S", "K",
        "R", "C", "L", "FB", "B", "F", "FU", "D", "LED", "TVS", "ESD", "Z", "JP", "SJ", "NT", "BT", "MK", "LS"
    };
    for (const char* np : kNonIcPrefixes)
    {
        if (pfx == np)
            return true;
    }

    // Check library name and value for connector/header/socket/USB/terminal keywords
    const std::vector<const char*> kConnHints = {
        "CONN_", "CONNECTOR", "PINHEADER", "PINSOCKET", "HEADER", "SOCKET",
        "TERMINAL", "JACK", "TESTPOINT", "USB_C", "USB_A", "USB_B", "USB_MICRO",
        "USB_MINI", "DB9", "RJ45", "FPC", "FFC", "JST", "PH2.0", "XH2.54", "DUPONT"
    };
    if (ContainsAnySubstr(lib, kConnHints) || ContainsAnySubstr(val, kConnHints))
        return true;

    // Require genuine multi-pin chip (>= 4 pins) to avoid discrete 2/3-pin parts
    if (aPinCount > 0 && aPinCount < 4)
        return true;

    return false;
}

UartPinRole ClassifyUartPinRole(std::string_view aPinName)
{
    const std::string raw = Trim(aPinName);
    if (raw.empty())
        return UartPinRole::None;

    const std::string up = ToUpperAscii(raw);

    // Exclude non-UART protocols where TX->TXD or differential pairs are standard (CAN, Ethernet, PCIe, USB, SPI, I2S)
    if (ContainsAnySubstr(up, {
            "CAN", "LIN", "ETH", "RMII", "RGMII", "MII", "SGMII", "MDIO",
            "PCIE", "SATA", "USB", "HDMI", "LVDS", "MIPI", "DP", "DM",
            "SPI", "QSPI", "MOSI", "MISO", "I2C", "I2S", "SAI", "JTAG", "SWD",
            "TXP", "TXN", "RXP", "RXN", "TX+", "TX-", "RX+", "RX-",
            "TX_P", "TX_N", "RX_P", "RX_N", "TX_EN", "RX_EN", "TX_CLK", "RX_CLK",
            "TX_DV", "RX_DV", "TX_ER", "RX_ER", "TX_CTL", "RX_CTL", "TXD_EN", "RXD_EN",
            "CTS", "RTS", "DTR", "DSR", "DCD", "RI"
        }))
    {
        return UartPinRole::None;
    }

    const auto tokens = SplitAlphaNumTokensUpper(raw);
    if (tokens.empty())
        return UartPinRole::None;

    bool hasTx = false;
    bool hasRx = false;

    for (const std::string& tok : tokens)
    {
        // Exact standalone UART TX / RX tokens
        if (tok == "TX" || tok == "TXD" || tok == "UTX" || tok == "UTXD" || tok == "UARTTX"
            || tok == "UARTTXD" || tok == "USARTTX")
        {
            hasTx = true;
        }
        else if (tok == "RX" || tok == "RXD" || tok == "URX" || tok == "URXD" || tok == "UARTRX"
                 || tok == "UARTRXD" || tok == "USARTRX")
        {
            hasRx = true;
        }
        // Indexed UART TX / RX tokens: TX0..TX9, TXD0..TXD9, U0TX, U1TXD, UART1TX, USART2TX
        else if (tok.size() >= 3)
        {
            const bool txPrefix = (tok.rfind("TXD", 0) == 0 && tok.size() <= 5
                                   && std::all_of(tok.begin() + 3, tok.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                                  || (tok.rfind("TX", 0) == 0 && tok.size() <= 4
                                      && std::all_of(tok.begin() + 2, tok.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                                  || (tok.rfind("UTX", 0) == 0 && tok.size() <= 5
                                      && std::all_of(tok.begin() + 3, tok.end(), [](unsigned char c) { return std::isdigit(c) != 0; }));
            const bool rxPrefix = (tok.rfind("RXD", 0) == 0 && tok.size() <= 5
                                   && std::all_of(tok.begin() + 3, tok.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                                  || (tok.rfind("RX", 0) == 0 && tok.size() <= 4
                                      && std::all_of(tok.begin() + 2, tok.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                                  || (tok.rfind("URX", 0) == 0 && tok.size() <= 5
                                      && std::all_of(tok.begin() + 3, tok.end(), [](unsigned char c) { return std::isdigit(c) != 0; }));

            const bool uartSuffixTx = (tok.find("UART") != std::string::npos || tok.find("USART") != std::string::npos)
                                      && (tok.size() >= 6 && (tok.compare(tok.size() - 2, 2, "TX") == 0
                                                              || tok.compare(tok.size() - 3, 3, "TXD") == 0));
            const bool uartSuffixRx = (tok.find("UART") != std::string::npos || tok.find("USART") != std::string::npos)
                                      && (tok.size() >= 6 && (tok.compare(tok.size() - 2, 2, "RX") == 0
                                                              || tok.compare(tok.size() - 3, 3, "RXD") == 0));

            if (txPrefix || uartSuffixTx)
                hasTx = true;
            if (rxPrefix || uartSuffixRx)
                hasRx = true;
        }
    }

    if (hasTx && !hasRx)
        return UartPinRole::Tx;
    if (hasRx && !hasTx)
        return UartPinRole::Rx;
    return UartPinRole::None;
}

UartReversalDiagnostic AnalyzeNetUartReversal(std::string_view                    aNetName,
                                              const std::vector<UartPinEndpoint>& aEndpoints)
{
    UartReversalDiagnostic diag;
    diag.net_name = Trim(aNetName);

    const std::string upNet = ToUpperAscii(StripHierPrefix(aNetName));
    // Skip CAN, Ethernet, RS485, SPI, I2S, USB nets where TX->TXD is normal
    if (ContainsAnySubstr(upNet, { "CAN", "ETH", "RMII", "RGMII", "MII", "RS485", "SPI", "I2S", "USB", "PCIE", "LVDS" }))
        return diag;

    std::set<std::string>    txRefs;
    std::set<std::string>    rxRefs;
    std::vector<std::string> txLabels;
    std::vector<std::string> rxLabels;

    for (const UartPinEndpoint& ep : aEndpoints)
    {
        if (IsConnectorOrNonIcReference(ep.ref_des, ep.lib_name, ep.value, ep.symbol_pin_count))
            continue;

        const UartPinRole role = ClassifyUartPinRole(ep.pin_name);
        if (role == UartPinRole::None)
            continue;

        const std::string refUp = ToUpperAscii(Trim(ep.ref_des));
        const std::string desc  = ep.ref_des + "." + ep.pin_number + " (" + ep.pin_name + ")";
        if (role == UartPinRole::Tx)
        {
            txRefs.insert(refUp);
            txLabels.push_back(desc);
        }
        else if (role == UartPinRole::Rx)
        {
            rxRefs.insert(refUp);
            rxLabels.push_back(desc);
        }
    }

    auto joinLabels = [](const std::vector<std::string>& v)
    {
        std::ostringstream os;
        for (size_t i = 0; i < v.size(); ++i)
        {
            if (i > 0) os << " 与 ";
            os << v[i];
        }
        return os.str();
    };

    if (txRefs.size() >= 2 && rxRefs.empty())
    {
        diag.kind           = UartReversalKind::TxToTx;
        diag.offending_pins = txLabels;
        diag.summary_zh     = "[芯片间串口疑似反接] 网络 '" + diag.net_name + "' 直连了多个芯片发送脚（"
                              + joinLabels(txLabels) + "），缺少接收脚 RX（已自动排除连接器/排针）";
    }
    else if (rxRefs.size() >= 2 && txRefs.empty())
    {
        diag.kind           = UartReversalKind::RxToRx;
        diag.offending_pins = rxLabels;
        diag.summary_zh     = "[芯片间串口疑似反接] 网络 '" + diag.net_name + "' 直连了多个芯片接收脚（"
                              + joinLabels(rxLabels) + "），缺少发送脚 TX（已自动排除连接器/排针）";
    }

    return diag;
}

} // namespace lixteen::sch
