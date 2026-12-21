#pragma once

#include <string_view>

#if defined(__has_include)
#if __has_include(<lixteen/version_generated.h>)
#include <lixteen/version_generated.h>
#endif
#endif

#ifndef LIXTEEN_GENERATED_VERSION_STR
#define LIXTEEN_GENERATED_VERSION_STR "1.0.22"
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MAJOR
#define LIXTEEN_GENERATED_VERSION_MAJOR 1
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MINOR
#define LIXTEEN_GENERATED_VERSION_MINOR 0
#endif
#ifndef LIXTEEN_GENERATED_VERSION_PATCH
#define LIXTEEN_GENERATED_VERSION_PATCH 22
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
    "• 原理图智能图幅适配修复：根治「按器件自动适配图幅 (ISO)」与「紧贴器件自定义图幅」重绘漏图元（符号外框/导线/矩形框）及自定义图幅残留 A3 高亮问题\n"
    "• 画布默认字体与中文回退升级：默认画布字体调整为 Times New Roman、中文回退字体调整为 Sarasa UI SC（桌面 Sequoia 界面保持圆润字体），设置中心支持独立切换中文回退字体\n"
    "• 3D 软板弯折侧栏自适应与安装体验完善：修复 3D 外观「软板与 3D 弯折仿真」被滚动条遮挡；安装器补齐 PE 文件版本号并广播刷新 Windows 已安装应用列表\n"
    "• 内置更新器支持同版本热补丁检测：支持基于 BUILD_MANIFEST.json 热补丁修订号（hotfix_rev）识别同版本热补丁更新并完成安装后自动校验";

}  // namespace lixteen
