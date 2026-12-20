#pragma once

// Pure C++20 single source of truth for canonical Lixteen standard library nicknames,
// engineering part category keys, and IPC package family identifiers.
// Eliminates cross-task string literal drift (e.g. crystal_clock vs crystal_osc,
// LX_SYM_Analog_Interface vs LX_SYM_Analog_Logic, sop_soic vs soic_tssop).

#include <string>
#include <string_view>

namespace lixteen::contracts
{

// ============================================================================
// Canonical 8 Built-in Footprint Library Nicknames (matches naming_standard & PartsDatabase)
// ============================================================================
inline constexpr std::string_view kFpLibChip      = "LX_FP_Chip";
inline constexpr std::string_view kFpLibDiscrete  = "LX_FP_Discrete";
inline constexpr std::string_view kFpLibIcDual    = "LX_FP_IC_Dual";
inline constexpr std::string_view kFpLibIcQuad    = "LX_FP_IC_Quad";
inline constexpr std::string_view kFpLibPowerInd  = "LX_FP_Power_Ind";
inline constexpr std::string_view kFpLibConn      = "LX_FP_Conn";
inline constexpr std::string_view kFpLibCrystalSw = "LX_FP_Crystal_Sw";
inline constexpr std::string_view kFpLibUser      = "LX_FP_User";

// ============================================================================
// Canonical 8 Built-in Symbol Library Nicknames (matches naming_standard & PartsDatabase)
// ============================================================================
inline constexpr std::string_view kSymLibPowerNet    = "LX_SYM_PowerNet";
inline constexpr std::string_view kSymLibPassive     = "LX_SYM_Passive";
inline constexpr std::string_view kSymLibDiscrete    = "LX_SYM_Discrete";
inline constexpr std::string_view kSymLibPowerIc     = "LX_SYM_PowerIC";
inline constexpr std::string_view kSymLibMcuMpu      = "LX_SYM_MCU_MPU";
inline constexpr std::string_view kSymLibAnalogLogic = "LX_SYM_Analog_Logic";
inline constexpr std::string_view kSymLibConnMech    = "LX_SYM_Conn_Mech";
inline constexpr std::string_view kSymLibUser        = "LX_SYM_User";

// ============================================================================
// Canonical 15 Engineering Part Category Keys
// ============================================================================
inline constexpr std::string_view kCatResistor      = "resistor";
inline constexpr std::string_view kCatCapacitor     = "capacitor";
inline constexpr std::string_view kCatInductor      = "inductor";
inline constexpr std::string_view kCatDiscrete      = "discrete";
inline constexpr std::string_view kCatPowerIc       = "power_ic";
inline constexpr std::string_view kCatMcuMpu        = "mcu_mpu";
inline constexpr std::string_view kCatMemory        = "memory";
inline constexpr std::string_view kCatAnalogLogic   = "analog_logic";
inline constexpr std::string_view kCatSensor        = "sensor";
inline constexpr std::string_view kCatCrystalClock  = "crystal_clock";
inline constexpr std::string_view kCatSwitchRelay   = "switch_relay";
inline constexpr std::string_view kCatRfAntenna     = "rf_antenna";
inline constexpr std::string_view kCatMotorAudio    = "motor_audio";
inline constexpr std::string_view kCatConnectorMech = "connector_mech";
inline constexpr std::string_view kCatOptoIsolator  = "opto_isolator";

// ============================================================================
// Canonical 7 IPC / Library Package Family Keys
// ============================================================================
inline constexpr std::string_view kPkgFamChip      = "chip";
inline constexpr std::string_view kPkgFamSotSod    = "sot_sod";
inline constexpr std::string_view kPkgFamSoicTssop = "soic_tssop";
inline constexpr std::string_view kPkgFamQfnQfp    = "qfn_qfp";
inline constexpr std::string_view kPkgFamPowerInd  = "power_ind";
inline constexpr std::string_view kPkgFamConnector = "connector";
inline constexpr std::string_view kPkgFamCrystalSw = "crystal_sw";

// Backward-compatible aliases (prefer kCatCrystalClock / kPkgFamSoicTssop in new code)
inline constexpr std::string_view kCatSoicTssop = kPkgFamSoicTssop;

inline std::string NormalizeCanonicalSymbolLibName(std::string_view aRaw)
{
    if (aRaw == "LX_SYM_Analog_Interface")
    {
        return std::string(kSymLibAnalogLogic);
    }
    return std::string(aRaw);
}

inline std::string NormalizeCanonicalFootprintLibName(std::string_view aRaw)
{
    if (aRaw == "LX_FP_Chip_Passive") return std::string(kFpLibChip);
    if (aRaw == "LX_FP_Diode_Transistor") return std::string(kFpLibDiscrete);
    if (aRaw == "LX_FP_SOIC_TSSOP") return std::string(kFpLibIcDual);
    if (aRaw == "LX_FP_QFN_DFN" || aRaw == "LX_FP_QFP" || aRaw == "LX_FP_BGA_CSP")
        return std::string(kFpLibIcQuad);
    if (aRaw == "LX_FP_Conn_Mech") return std::string(kFpLibConn);
    return std::string(aRaw);
}

inline std::string NormalizeCanonicalCategoryKey(std::string_view aRaw)
{
    if (aRaw == kCatResistor || aRaw == "res") return std::string(kCatResistor);
    if (aRaw == kCatCapacitor || aRaw == "cap") return std::string(kCatCapacitor);
    if (aRaw == kCatInductor || aRaw == "ind" || aRaw == "ferrite") return std::string(kCatInductor);
    if (aRaw == kCatDiscrete || aRaw == "diode_protection" || aRaw == "mos_bjt" || aRaw == "led")
        return std::string(kCatDiscrete);
    if (aRaw == kCatPowerIc || aRaw == "power" || aRaw == "ldo" || aRaw == "dcdc")
        return std::string(kCatPowerIc);
    if (aRaw == kCatMcuMpu || aRaw == "mcu" || aRaw == "mpu" || aRaw == "processor" ||
        aRaw == "soc" || aRaw == "fpga")
        return std::string(kCatMcuMpu);
    if (aRaw == kCatMemory || aRaw == "ddr" || aRaw == "emmc" || aRaw == "flash" || aRaw == "eeprom")
        return std::string(kCatMemory);
    if (aRaw == kCatAnalogLogic || aRaw == "analog" || aRaw == "interface" || aRaw == "logic")
        return std::string(kCatAnalogLogic);
    if (aRaw == kCatSensor || aRaw == "detector") return std::string(kCatSensor);
    if (aRaw == kCatCrystalClock || aRaw == "crystal_osc" || aRaw == "crystal" || aRaw == "clock")
        return std::string(kCatCrystalClock);
    if (aRaw == kCatSwitchRelay || aRaw == "switch" || aRaw == "relay")
        return std::string(kCatSwitchRelay);
    if (aRaw == kCatRfAntenna || aRaw == "rf" || aRaw == "antenna")
        return std::string(kCatRfAntenna);
    if (aRaw == kCatMotorAudio || aRaw == "motor" || aRaw == "audio")
        return std::string(kCatMotorAudio);
    if (aRaw == kCatConnectorMech || aRaw == "connector" || aRaw == "conn")
        return std::string(kCatConnectorMech);
    if (aRaw == kCatOptoIsolator || aRaw == "optocoupler" || aRaw == "isolator")
        return std::string(kCatOptoIsolator);
    return std::string(aRaw);
}

inline std::string NormalizeCanonicalPackageFamily(std::string_view aRaw)
{
    if (aRaw == kPkgFamChip) return std::string(kPkgFamChip);
    if (aRaw == kPkgFamSotSod || aRaw == "discrete") return std::string(kPkgFamSotSod);
    if (aRaw == kPkgFamSoicTssop || aRaw == "ic_dual" || aRaw == "sop_soic")
        return std::string(kPkgFamSoicTssop);
    if (aRaw == kPkgFamQfnQfp || aRaw == "ic_quad") return std::string(kPkgFamQfnQfp);
    if (aRaw == kPkgFamPowerInd) return std::string(kPkgFamPowerInd);
    if (aRaw == kPkgFamConnector || aRaw == "conn") return std::string(kPkgFamConnector);
    if (aRaw == kPkgFamCrystalSw) return std::string(kPkgFamCrystalSw);
    return std::string(aRaw);
}

}  // namespace lixteen::contracts
