// stdafx.h - ALMRun 预编译头
// 目标系统: Windows 7 SP1 及以上
#pragma once

// ============================================================
// 目标平台版本宏: 声明支持 Win7 SP1（NT 6.1）
// 必须在任何 windows.h 之前定义
// ============================================================
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x06010000
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>

// WM_DPICHANGED 为 Win8.1 SDK（WINVER 0x0603）才声明的消息常量；
// 目标平台宏固定为 Win7（0x0601），此处手动补定义以支持运行中 DPI 变化响应。
// 消息值 0x02E0 为稳定的平台常量，定义不冲突。
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

// DPI_AWARENESS_CONTEXT 常量（Win10 1607 SDK 才引入，Win7 SDK 未声明）。
// 作为 HANDLE 句柄值动态传给 SetProcessDpiAwarenessContext（user32，Win10 1607+）。
// 不支持的旧系统上该 API 不存在，降级链会跳过，不影响 Win7 运行。
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE    ((HANDLE)-3)
#endif
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((HANDLE)-4)
#endif
#include <imm.h>        // IME 状态切换（英文输入）
#include <commoncontrols.h>
#include <commctrl.h>

// LVS_EXTENDEDSEL 在部分 SDK 的 commctrl.h 中按 _WIN32_WINNT 条件声明；
// 为兼容旧 SDK 手动补定义（稳定平台常量 0x0200）
#ifndef LVS_EXTENDEDSEL
#define LVS_EXTENDEDSEL 0x0200
#endif
#include <tchar.h>

// GDI+（皮肤背景平铺图 / 图标加载；Win7 为系统组件）
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")   // 双保险：vcxproj 已链接，此处兜底

// ============================================================
// ATL / WTL
// ============================================================
#include <atlbase.h>
#include <atlapp.h>

// WTL 全局模块对象（在 App.cpp 中定义）
extern CAppModule _Module;

#include <atlwin.h>
#include <atlframe.h>
#include <atlcrack.h>
#include <atlmisc.h>
#include <atldwm.h>     // DWM 支持（阴影 / 毛玻璃）
#include <atlgdi.h>
#include <atlctrls.h>   // CEdit / CListViewCtrl 等控件
#include <atlctrlw.h>
#include <atlwinx.h>
#include <atlfile.h>

// 使用 ATL 的 CString
#include <atlstr.h>
#include <atlconv.h>

// 自定义消息
#include "AppMessages.h"

// 调试日志（环境变量 ALMRUN_DEBUG 控制，写 exe 目录 almrun_debug.log）
#include "DebugLog.h"

// Ctrl 组合键检测：GetKeyState（消息队列状态，Ctrl 先按下的常规时序）
// 与 GetAsyncKeyState（实时物理状态，Ctrl 刚按下消息未入队的快速时序）互补，
// 覆盖两种按键顺序，避免 Ctrl+D / Ctrl+N 偶发不生效。
inline bool IsCtrlPressed()
{
    return (::GetKeyState(VK_CONTROL) & 0x8000) != 0 ||
           (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
}

// Alt 组合键检测（同 Ctrl 的双状态互补策略）
inline bool IsAltPressed()
{
    return (::GetKeyState(VK_MENU) & 0x8000) != 0 ||
           (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
}
