// stdafx.h - gesture 插件预编译头（自包含，不依赖宿主的 src\stdafx.h）
// 目标系统: Windows 7 SP1 及以上
#pragma once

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
#include <commctrl.h>
#include <tchar.h>
// WIN32_LEAN_AND_MEAN 会把 ole2/wtypes 排除在 windows.h 之外，而 GDI+
// 头（GdiplusBitmap/Imaging）依赖 PROPID/DEFINE_GUID —— 宿主 stdafx 靠
// shlobj.h 间接补齐，这里必须显式引入（否则 GDI+ 头大面积语法错误）
#include <ole2.h>

// GDI+（轨迹 overlay；插件 Init 内自行 GdiplusStartup，与宿主独立）
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

#include <atlbase.h>
#include <atlapp.h>

// 插件私有模块对象（WTL 窗口创建 / 资源实例解析用；随 DLL 独立于宿主）
__declspec(selectany) CAppModule _Module;

#include <atlwin.h>
#include <atlframe.h>
#include <atlcrack.h>
#include <atlmisc.h>
#include <atldwm.h>
#include <atlgdi.h>
#include <atlctrls.h>
#include <atlctrlw.h>
#include <atlwinx.h>

#include <string>
#include <vector>
#include <map>

#include "Theme.h"      // 共享 UI 工具的插件本地副本（与 src\ 同名文件同步）
#include "DlgSkin.h"
#include "IniUtil.h"
#include "DebugLog.h"

#include "../plugin_api/AlmrunPluginApi.h"
