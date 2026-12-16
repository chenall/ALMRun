// stdafx.h - cmdsample 示例插件预编译头（纯 Win32，不用 WTL —— 演示插件
// 不依赖宿主运行库，接口层只有 C ABI + wchar_t）
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tchar.h>

#include "../plugin_api/AlmrunPluginApi.h"
