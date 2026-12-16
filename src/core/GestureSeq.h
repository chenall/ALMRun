// GestureSeq.h - 手势序列纯工具（无窗口/钩子依赖，宿主与 gesture 插件共用）
//
// 序列表示：存储/比较一律用 ASCII "UDLR"（上/下/左/右），显示时转箭头 "↑↓←→"。
// 宿主用途：命令 gesture 字段校验/规范化、Lua registerGesture、管理器列显示。
// 插件用途：识别器编码、录制浮层回显。
#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atlbase.h>
#include <atlstr.h>

// 单条手势最大段数（编码进 WPARAM：低 16 位 = 2bit×段，高 16 位 = 段数）
#define GESTURE_MAX_SEGMENTS 8

// 注入标记：补发单击时写入 MOUSEINPUT.dwExtraInfo，钩子据此放行避免递归
#define GESTURE_MAGIC_EXTRAINFO ((ULONG_PTR)0x414C4D47)   // 'ALMG'

// 字符 → 方向码（非法字符返回 -1）
int     GestureDirCode(TCHAR c);
// 规范化：允许用户输入箭头或小写字母，统一为大写 UDLR 并剔除非法字符
CString GestureNormalize(const CString& input);
// 是否为合法序列（1..GESTURE_MAX_SEGMENTS 段，纯 UDLR）
bool    GestureIsValid(const CString& seq);
// 显示形式："URD" → "↑→↓"
CString GestureToArrows(const CString& seq);
// 打包进 WPARAM（零堆分配，供 PostMessage 传递，避免堆负载泄漏）
WPARAM  GestureEncode(const CString& seq);
CString GestureDecode(WPARAM wp);

// 坐标打包进 WPARAM（供 PostMessage 跨线程传参，避免堆分配）。
// 16 位有符号足够覆盖多显示器虚拟屏幕（±32767）；LOWORD=x, HIWORD=y。
inline WPARAM GesturePackPoint(const POINT& pt)
{
    return MAKELONG((WORD)(short)pt.x, (WORD)(short)pt.y);
}
inline void GestureUnpackPoint(WPARAM wp, int& x, int& y)
{
    x = (short)LOWORD(wp);
    y = (short)HIWORD(wp);
}
