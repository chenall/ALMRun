// [插件本地副本] 与 src\IniUtil.cpp 保持同步；独立于宿主 stdafx，保证 gesture.dll 自包含。
// IniUtil.cpp - ALMRun.ini 固定 UTF-8 编码的 INI 读写实现
#include "stdafx.h"
#include "IniUtil.h"

#include <string>

namespace
{
    CString Utf8ToWide(const char* s)
    {
        int n = ::MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
        if (n <= 1)
            return CString();
        CString out;
        ::MultiByteToWideChar(CP_UTF8, 0, s, -1, out.GetBuffer(n), n);
        out.ReleaseBuffer(n - 1);
        return out;
    }

    std::string WideToUtf8(LPCTSTR s)
    {
        std::string out;
        if (s == NULL)
            return out;
        int n = ::WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
        if (n > 1)
        {
            out.resize(static_cast<size_t>(n));
            ::WideCharToMultiByte(CP_UTF8, 0, s, -1, &out[0], n, NULL, NULL);
        }
        return out;
    }
}


CString IniReadString(LPCTSTR section, LPCTSTR key, LPCTSTR def,
                      LPCTSTR file)
{
    CStringA sa(static_cast<LPCSTR>(CT2A(section)));
    CStringA ka(static_cast<LPCSTR>(CT2A(key)));
    CStringA da(static_cast<LPCSTR>(CT2A(def)));
    CStringA fa(static_cast<LPCSTR>(CT2A(file)));
    static const DWORD kCap = 512;
    std::string buf(kCap, '\0');
    ::GetPrivateProfileStringA(sa, ka, da, &buf[0], kCap, fa);
    // ALMRun.ini 固定 UTF-8：直接按 UTF-8 解码
    return Utf8ToWide(buf.c_str());
}

int IniReadInt(LPCTSTR section, LPCTSTR key, int def, LPCTSTR file)
{
    char d[32] = { 0 };
    _itoa_s(def, d, 10);
    char buf[64] = { 0 };
    ::GetPrivateProfileStringA(CT2A(section), CT2A(key), d, buf, 64,
                               CT2A(file));
    return atoi(buf);
}

BOOL IniWriteString(LPCTSTR section, LPCTSTR key, LPCTSTR value,
                    LPCTSTR file)
{
    // ALMRun.ini 固定 UTF-8：section/key/value 全部转 UTF-8 字节，用 A 版写入
    // （A 版对未修改的行按原始字节保留，不破坏已有 UTF-8 内容；新建文件也是 UTF-8）
    std::string s = WideToUtf8(section);
    std::string k = WideToUtf8(key);
    if (value == NULL)
        return ::WritePrivateProfileStringA(s.c_str(), k.c_str(), NULL,
                                            CT2A(file));
    std::string v = WideToUtf8(value);
    return ::WritePrivateProfileStringA(s.c_str(), k.c_str(), v.c_str(),
                                        CT2A(file));
}

BOOL IniWriteInt(LPCTSTR section, LPCTSTR key, int value, LPCTSTR file)
{
    CString v;
    v.Format(_T("%d"), value);
    return IniWriteString(section, key, v, file);
}
