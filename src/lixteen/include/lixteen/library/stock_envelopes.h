#pragma once
#include <string>
#include <string_view>

namespace lixteen::library::stock
{
// Nominal top above the seating plane, in mm. Not a tolerance maximum.
// C_0603 uses the fitted C14663 / CC0603KRX7R9BB104 as representative.
// Connector dimensions describe the built-in WRL, not a vendor-certified part.
inline constexpr double ceramic0603 = 0.80;
inline constexpr double usbShell = 3.16;
inline constexpr double postTop = 6.20;
inline constexpr double postBottom = -2.40;
inline constexpr double postWidth = 0.64;
inline constexpr double headerBase = 2.54;

std::string ConnectorStep(std::string_view stem, bool usb, int pins, double pitch);
}
