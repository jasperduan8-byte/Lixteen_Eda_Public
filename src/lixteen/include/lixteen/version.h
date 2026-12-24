#pragma once

#include <string_view>

#if defined(__has_include)
#if __has_include(<lixteen/version_generated.h>)
#include <lixteen/version_generated.h>
#endif
#endif

#ifndef LIXTEEN_GENERATED_VERSION_STR
#define LIXTEEN_GENERATED_VERSION_STR "1.0.24"
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MAJOR
#define LIXTEEN_GENERATED_VERSION_MAJOR 1
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MINOR
#define LIXTEEN_GENERATED_VERSION_MINOR 0
#endif
#ifndef LIXTEEN_GENERATED_VERSION_PATCH
#define LIXTEEN_GENERATED_VERSION_PATCH 24
#endif

namespace lixteen
{

inline constexpr std::string_view kVersion = LIXTEEN_GENERATED_VERSION_STR;
inline constexpr int              kVersionMajor = LIXTEEN_GENERATED_VERSION_MAJOR;
inline constexpr int              kVersionMinor = LIXTEEN_GENERATED_VERSION_MINOR;
inline constexpr int              kVersionPatch = LIXTEEN_GENERATED_VERSION_PATCH;
inline constexpr std::string_view kBaseKiCadVersion = "10.0.6";
inline constexpr std::string_view kBaseKiCadCommit = "caf7377e9cb6fa1535ec3596dcb8c99bf44a996e";
inline constexpr std::string_view kReleaseNotes =
    "大幅提高软件的运行速度和稳定度，推荐更新";

}  // namespace lixteen
