#pragma once

#include <string_view>

#if defined(__has_include)
#if __has_include(<lixteen/version_generated.h>)
#include <lixteen/version_generated.h>
#endif
#endif

#ifndef LIXTEEN_GENERATED_VERSION_STR
#define LIXTEEN_GENERATED_VERSION_STR "1.0.20"
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MAJOR
#define LIXTEEN_GENERATED_VERSION_MAJOR 1
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MINOR
#define LIXTEEN_GENERATED_VERSION_MINOR 0
#endif
#ifndef LIXTEEN_GENERATED_VERSION_PATCH
#define LIXTEEN_GENERATED_VERSION_PATCH 20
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
    "• 复杂多层 PCB 加载与 4K 缩放大幅提速：重构覆铜分区三角化与多核 LPT 并行调度，新增 OpenGL VBO 合并上传、4K 高分屏智能抗锯齿与双显卡高性能导出，14 层复杂板载入/DRC 提速近 4 倍、缩放与退场响应更跟手，彻底解决关闭后任务栏图标残留\n"
    "• 对象抓取点浮层与全框文字拾取：原理图与 PCB 底栏新增「抓取点」快捷浮层（常用/中心/端点/仅栅格预设及独立/联动切换），优化字符包围盒实现任意字母单击直选与左键直接拖拽，并升级 PCB 图框/标题栏设置与属性检查器零闪烁排版\n"
    "• 离线帮助中心与全局 Sequoia 体验打磨：内置离线交互帮助与文档中心（F1 含核心模块图解与实时自定义快捷键表），修复重载大工程白屏残影、检查器 KPI 截断与原生进度条样式，并优化统一设置中心与云端账号同步体验";

}  // namespace lixteen
