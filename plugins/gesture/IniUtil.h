// [插件本地副本] 与 src\IniUtil.h 保持同步；独立于宿主 stdafx，保证 gesture.dll 自包含。
// IniUtil.h - ALMRun.ini 固定 UTF-8 编码的 INI 读写
//
// Win32 的 WritePrivateProfileStringW 在中文系统会把内容按 ANSI(GBK) 写入，
// 导致 UTF-8 文件产生 GBK 混合乱码。ALMRun.ini 固定为 UTF-8（无 BOM）：
//   - 读取：一律按 UTF-8 字节解码（GetPrivateProfileStringA 返回原始字节）
//   - 写入：一律用 A 版按 UTF-8 字节写回（不破坏其他 UTF-8 行，新建亦为 UTF-8）
#pragma once

#include "stdafx.h"

// 读取字符串：ALMRun.ini 固定 UTF-8（无 BOM），一律按 UTF-8 解码
CString IniReadString(LPCTSTR section, LPCTSTR key, LPCTSTR def,
                      LPCTSTR file);

// 读取整数（内部用 A 版读取，避免 UTF-8 文件错位）
int IniReadInt(LPCTSTR section, LPCTSTR key, int def, LPCTSTR file);

// 写入字符串；value 为 NULL 时删除该键。UTF-8 文件保持 UTF-8 写回
BOOL IniWriteString(LPCTSTR section, LPCTSTR key, LPCTSTR value,
                    LPCTSTR file);

// 写入整数
BOOL IniWriteInt(LPCTSTR section, LPCTSTR key, int value, LPCTSTR file);
