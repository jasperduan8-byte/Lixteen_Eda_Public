#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_ERC_API
#elif defined(LIXTEEN_BUILD_KICAD_HOST)
#include <kicommon.h>
#define LIXTEEN_ERC_API KICOMMON_API
#else
#include <kicommon.h>
#define LIXTEEN_ERC_API KICOMMON_API
#endif

#include <string>
#include <string_view>
#include <vector>

namespace lixteen::sch
{

enum class UartPinRole : int
{
    None = 0,
    Tx,
    Rx
};

enum class UartReversalKind : int
{
    None = 0,
    TxToTx,
    RxToRx
};

struct UartPinEndpoint
{
    std::string ref_des;
    std::string lib_name;
    std::string value;
    std::string pin_number;
    std::string pin_name;
    int         symbol_pin_count = 0;
};

struct UartReversalDiagnostic
{
    UartReversalKind         kind = UartReversalKind::None;
    std::string              net_name;
    std::vector<std::string> offending_pins; // e.g. "U1.9 (UART1_TX)", "U2.2 (TXD)"
    std::string              summary_zh;
};

// Standard power/ground port recognizer for smart auto-drive (eliminating boilerplate PWR_FLAG)
LIXTEEN_ERC_API bool IsStandardPowerPortName(std::string_view aName);

// Series 2-pin passive recognizer for power drive pass-through (FB*, F*, L*, JP*, 0R/low-ohm R*)
LIXTEEN_ERC_API bool IsSeriesPowerPassiveComponent(std::string_view aRefDes,
                                                   std::string_view aValue,
                                                   int              aPinCount);

// Strictly excludes connectors/headers/testpoints/passives; returns true when NOT a multi-pin IC
LIXTEEN_ERC_API bool IsConnectorOrNonIcReference(std::string_view aRefDes,
                                                 std::string_view aLibName,
                                                 std::string_view aValue,
                                                 int              aPinCount);

// Classifies a pin name as UART TX, UART RX, or None (excluding diff pairs, CAN, ETH, SPI, I2S, etc.)
LIXTEEN_ERC_API UartPinRole ClassifyUartPinRole(std::string_view aPinName);

// Evaluates a schematic net for IC-to-IC UART TX<->TX or RX<->RX reversal (strictly excluding connectors)
LIXTEEN_ERC_API UartReversalDiagnostic AnalyzeNetUartReversal(
    std::string_view                    aNetName,
    const std::vector<UartPinEndpoint>& aEndpoints);

} // namespace lixteen::sch
