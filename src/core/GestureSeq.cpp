// GestureSeq.cpp - 手势序列纯工具实现（宿主与 gesture 插件各自编译一份）
#include "GestureSeq.h"

int GestureDirCode(TCHAR c)
{
    switch (c)
    {
    case _T('U'): case _T('u'): return 0;   // GDIR_U
    case _T('D'): case _T('d'): return 1;   // GDIR_D
    case _T('L'): case _T('l'): return 2;   // GDIR_L
    case _T('R'): case _T('r'): return 3;   // GDIR_R
    }
    return -1;
}

CString GestureNormalize(const CString& input)
{
    CString out;
    for (int i = 0; i < input.GetLength(); ++i)
    {
        const TCHAR c = input[i];
        // 箭头（UNICODE 构建）也接受，方便用户粘贴/手填
        if (c == L'\x2191') { out += _T('U'); continue; }   // ↑
        if (c == L'\x2193') { out += _T('D'); continue; }   // ↓
        if (c == L'\x2190') { out += _T('L'); continue; }   // ←
        if (c == L'\x2192') { out += _T('R'); continue; }   // →
        const int code = GestureDirCode(c);
        if (code >= 0)
            out += (TCHAR)_totupper(c);
    }
    if (out.GetLength() > GESTURE_MAX_SEGMENTS)
        out = out.Left(GESTURE_MAX_SEGMENTS);
    return out;
}

bool GestureIsValid(const CString& seq)
{
    if (seq.IsEmpty() || seq.GetLength() > GESTURE_MAX_SEGMENTS)
        return false;
    for (int i = 0; i < seq.GetLength(); ++i)
    {
        if (GestureDirCode(seq[i]) < 0)
            return false;
    }
    return true;
}

CString GestureToArrows(const CString& seq)
{
    CString out;
    for (int i = 0; i < seq.GetLength(); ++i)
    {
        switch (GestureDirCode(seq[i]))
        {
        case 0: out += L'\x2191'; break;   // ↑
        case 1: out += L'\x2193'; break;   // ↓
        case 2: out += L'\x2190'; break;   // ←
        case 3: out += L'\x2192'; break;   // →
        default: break;
        }
    }
    return out;
}

WPARAM GestureEncode(const CString& seq)
{
    int len = seq.GetLength();
    if (len > GESTURE_MAX_SEGMENTS)
        len = GESTURE_MAX_SEGMENTS;
    DWORD bits = 0;
    for (int i = 0; i < len; ++i)
    {
        const int code = GestureDirCode(seq[i]);
        if (code < 0)
            continue;
        bits |= (static_cast<DWORD>(code) & 0x3u) << (i * 2);
    }
    return static_cast<WPARAM>((static_cast<DWORD>(len) << 16) | bits);
}

CString GestureDecode(WPARAM wp)
{
    const DWORD v = static_cast<DWORD>(wp);
    const int len = static_cast<int>((v >> 16) & 0xFF);
    CString out;
    static const TCHAR kChars[4] = { _T('U'), _T('D'), _T('L'), _T('R') };
    for (int i = 0; i < len && i < GESTURE_MAX_SEGMENTS; ++i)
        out += kChars[(v >> (i * 2)) & 0x3];
    return out;
}
