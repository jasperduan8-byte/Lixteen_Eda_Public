#pragma once

#include <string_view>

#if defined(__has_include)
#if __has_include(<lixteen/version_generated.h>)
#include <lixteen/version_generated.h>
#endif
#endif

#ifndef LIXTEEN_GENERATED_VERSION_STR
#define LIXTEEN_GENERATED_VERSION_STR "1.0.23"
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MAJOR
#define LIXTEEN_GENERATED_VERSION_MAJOR 1
#endif
#ifndef LIXTEEN_GENERATED_VERSION_MINOR
#define LIXTEEN_GENERATED_VERSION_MINOR 0
#endif
#ifndef LIXTEEN_GENERATED_VERSION_PATCH
#define LIXTEEN_GENERATED_VERSION_PATCH 23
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
    "• 跨工程无缝热切与自定义弹性内存热驻留：编辑器窗口原位常驻复用（消除切换期灰白色块、欢迎页闪回与重复「筛选 ▾」按钮，双屏分屏下保持双屏同步热切）；支持按物理内存动态弹性驻留（首次默认 8% 安全水位，设置中心支持 2%–50% 自定义滑块/精确输入并永久保存记忆不回退）\n"
    "• 切换已打开工程与退出防崩加固：工程树后台线程与文件监控提前静默，修复原理图延迟析构与模态框退出时的生命周期悬垂隐患，高频跨工程切换与关闭退出稳定零闪退\n"
    "• 底栏左下角 12 瓣花朵非阻塞加载指示：取消居中弹窗遮挡进度条，统一收敛至底栏左下角旋转花朵胶囊，加载完成柔和提示「✓ xxx 已打开」并自动消隐\n"
    "• 3D 外观与层管理三主题精修：消除标题与层标签灰色底块，升级高 DPI 圆润字体与抗锯齿圆角微胶囊色块，支持亮色 / 护眼 / 暗色主题实时同步\n"
    "• AI 对话框快捷键升级与 CLI 全静默执行：调整为 Enter 直接发送、Ctrl+Enter 换行、Backspace 删除、Shift+Backspace 反选整行；外部 CLI 与 MCP 桥接进程全面无控制台静默运行，彻底消除黑框弹窗";

}  // namespace lixteen
