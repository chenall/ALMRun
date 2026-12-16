// [插件本地副本] 与 src\DebugLog.h 保持同步；独立于宿主 stdafx，保证 gesture.dll 自包含。
// DebugLog.h - 调试日志
// 由环境变量 ALMRUN_DEBUG 控制：设置后追加写入 exe 目录下的 almrun_debug.log，
// 每行带 YYYY-MM-DD HH:MM:SS 时间戳；未设置则不产生任何日志。
#pragma once
#include "stdafx.h"
#include <cstdarg>
#include <stdlib.h> // _tdupenv_s / free

// 调试日志是否开启（环境变量 ALMRUN_DEBUG 存在即开启）
// 用 _tdupenv_s 替代 _tgetenv：无静态缓冲上限、无 C4996 弃用警告。
// 变量不存在时返回 0 且 *env == NULL；存在时返回 0 且 *env 为新分配串（需 free）。
inline bool IsDebugLogEnabled()
{
    TCHAR* env = NULL;
    const errno_t e = _tdupenv_s(&env, NULL, _T("ALMRUN_DEBUG"));
    const bool on = (e == 0 && env != NULL);
    if (env) free(env);
    return on;
}

// 写入一行日志：exe 同目录 almrun_debug.log，带 YYYY-MM-DD HH:MM:SS 时间戳
// 日志未开启时直接返回 false（不产生文件）
inline bool ALMRunWriteLog(const CString& text)
{
    if (!IsDebugLogEnabled())
        return false;
    TCHAR path[MAX_PATH] = { 0 };
    ::GetModuleFileName(NULL, path, MAX_PATH);
    TCHAR* slash = _tcsrchr(path, _T('\\'));
    if (slash) *(slash + 1) = 0;
    _tcscat_s(path, MAX_PATH, _T("almrun_debug.log"));

    // 时间戳 YYYY-MM-DD HH:MM:SS
    SYSTEMTIME st;
    ::GetLocalTime(&st);
    TCHAR line[2048];
    _stprintf_s(line, _T("%04u-%02u-%02u %02u:%02u:%02u %s\r\n"),
                (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                (LPCTSTR)text);

    HANDLE h = ::CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    ::SetFilePointer(h, 0, NULL, FILE_END);
    DWORD written = 0;
    ::WriteFile(h, line, (DWORD)(_tcslen(line) * sizeof(TCHAR)), &written, NULL);
    ::CloseHandle(h);
    return true;
}

// 格式化调试日志（对齐原 DbgLog 调用点，接口不变）
inline void DbgLog(const TCHAR* fmt, ...)
{
    TCHAR buf[1024] = { 0 };
    va_list ap;
    va_start(ap, fmt);
    _vstprintf_s(buf, 1024, fmt, ap);
    va_end(ap);
    // 去掉尾部换行，由写入逻辑统一补 \r\n
    size_t len = _tcslen(buf);
    while (len > 0 && (buf[len - 1] == _T('\n') || buf[len - 1] == _T('\r')))
        buf[--len] = 0;
    ALMRunWriteLog(buf);
}
