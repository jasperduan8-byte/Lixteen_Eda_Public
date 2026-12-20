#pragma once

#include <string_view>

#if defined(__has_include)
#if __has_include(<lixteen/version_generated.h>)
#include <lixteen/version_generated.h>
#endif
#endif

#ifndef LIXTEEN_GENERATED_VERSION_STR
#define LIXTEEN_GENERATED_VERSION_STR "1.0.19"
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MAJOR
#define LIXTEEN_GENERATED_VERSION_MAJOR 1
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MINOR
#define LIXTEEN_GENERATED_VERSION_MINOR 0
#endif
#ifndef LIXTEEN_GENERATED_VERSION_PATCH
#define LIXTEEN_GENERATED_VERSION_PATCH 19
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
    "• 联动跳转自动切换活动铜层：原理图 ⇄ PCB 跳转、右键交叉定位与网络高亮自动识别目标所在铜层（Bottom 器件切换至 B.Cu，内层走线切换至对应 In*.Cu），自动显示隐藏层并将活动层置顶聚焦\n"
    "• 3D 视图全链路双向联动：支持 2D/F4/开窗自动同步 3D 高亮与底面翻转，3D 单击器件、焊盘、走线、过孔或铜皮即时发光高亮并双向定位原理图与 2D PCB；3D 顶部新增「原理图」按钮并放行 F4/Alt+1 直跳，双屏不重叠时不压底 3D 窗口\n"
    "• 高对比度「电光琥珀金」高亮升级：2D 选中/网络高亮、2400ms 精密准星定位框与 3D 模型自发光（GL_EMISSION）及透视穿透轮廓全面告别发白/绿油混色（黄层自动切换电光青），非目标网络压暗至 28%";

}  // namespace lixteen
