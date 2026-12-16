// HotkeyManager.cpp - 全局热键实现
#include "stdafx.h"
#include "HotkeyManager.h"

void CHotkeyManager::UnregisterAll()
{
    for (UINT a = HK_TOGGLE; a <= HK_EXIT; ++a)
        Unregister(a);
}

bool CHotkeyManager::Register(HWND hWnd, UINT action, UINT vk, UINT mod)
{
    m_hWnd = hWnd;
    return ::RegisterHotKey(hWnd, action, mod, vk) != FALSE;
}

void CHotkeyManager::Unregister(UINT action)
{
    // 与 Register 使用同一 hWnd 配对注销（不再依赖按 NULL 查找的隐含契约）
    ::UnregisterHotKey(m_hWnd, action);
}

CString CHotkeyManager::KeyName(UINT vk)
{
    // 特殊键名
    switch (vk)
    {
    case VK_SPACE:  return _T("Space");
    case VK_RETURN: return _T("Enter");
    case VK_ESCAPE: return _T("Esc");
    case VK_TAB:    return _T("Tab");
    case VK_LEFT:   return _T("←");
    case VK_RIGHT:  return _T("→");
    case VK_UP:     return _T("↑");
    case VK_DOWN:   return _T("↓");
    case VK_BACK:   return _T("Backspace");
    case VK_DELETE: return _T("Del");
    case VK_HOME:   return _T("Home");
    case VK_END:    return _T("End");
    case VK_PRIOR:  return _T("PageUp");
    case VK_NEXT:   return _T("PageDown");
    }
    // 普通键
    if (vk >= _T('A') && vk <= _T('Z'))
    {
        CString s;
        s.Format(_T("%c"), vk);
        return s;
    }
    if (vk >= _T('0') && vk <= _T('9'))
    {
        CString s;
        s.Format(_T("%c"), vk);
        return s;
    }
    if (vk >= VK_F1 && vk <= VK_F24)
    {
        CString s;
        s.Format(_T("F%d"), vk - VK_F1 + 1);
        return s;
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
    {
        CString s;
        s.Format(_T("NUMPAD%d"), vk - VK_NUMPAD0);
        return s;
    }
    CString s;
    s.Format(_T("Key%u"), vk);
    return s;
}

CString CHotkeyManager::ToString(UINT vk, UINT mod)
{
    CString s;
    if (mod & MOD_CONTROL) s += _T("Ctrl+");
    if (mod & MOD_ALT)     s += _T("Alt+");
    if (mod & MOD_SHIFT)   s += _T("Shift+");
    if (mod & MOD_WIN)     s += _T("Win+");
    s += KeyName(vk);
    return s;
}

// 按键名 → VK（支持单字符 / F1-F24 / 特殊键名，含原版 ALMRun 命名）
static bool ParseKeyName(const CString& key, UINT& vk)
{
    if (key.GetLength() == 1)
    {
        vk = (UINT)(TCHAR)toupper(key[0]);
        return vk != 0;
    }
    if (key[0] == _T('F') || key[0] == _T('f'))
    {
        int n = _ttoi(key.Mid(1));
        if (n >= 1 && n <= 24) { vk = VK_F1 + n - 1; return true; }
    }
    // 小键盘数字：NUMPAD0..NUMPAD9（与原版 ALMRun 命名一致）
    if (key.GetLength() >= 7 && key.Left(6).CompareNoCase(_T("NUMPAD")) == 0)
    {
        int n = _ttoi(key.Mid(6));
        if (n >= 0 && n <= 9) { vk = VK_NUMPAD0 + n; return true; }
    }
    static const struct { LPCTSTR name; UINT vk; } s_keys[] = {
        { _T("Space"), VK_SPACE }, { _T("Enter"), VK_RETURN }, { _T("Return"), VK_RETURN },
        { _T("Esc"), VK_ESCAPE }, { _T("Escape"), VK_ESCAPE },
        { _T("Tab"), VK_TAB }, { _T("Back"), VK_BACK }, { _T("Backspace"), VK_BACK },
        { _T("Del"), VK_DELETE }, { _T("Delete"), VK_DELETE },
        { _T("Home"), VK_HOME }, { _T("End"), VK_END },
        { _T("PageUp"), VK_PRIOR }, { _T("PageDown"), VK_NEXT },
        { _T("PgUp"), VK_PRIOR }, { _T("PgDn"), VK_NEXT },
        { _T("Left"), VK_LEFT }, { _T("Right"), VK_RIGHT },
        { _T("Up"), VK_UP }, { _T("Down"), VK_DOWN },
        { _T("Insert"), VK_INSERT }, { _T("Ins"), VK_INSERT },
        { _T("Snapshot"), VK_SNAPSHOT }, { _T("PrintScreen"), VK_SNAPSHOT },
        { _T("Pause"), VK_PAUSE }, { _T("NumLock"), VK_NUMLOCK }, { _T("CapsLock"), VK_CAPITAL },
    };
    for (size_t i = 0; i < sizeof(s_keys) / sizeof(s_keys[0]); ++i)
        if (key.CompareNoCase(s_keys[i].name) == 0) { vk = s_keys[i].vk; return true; }
    return false;
}

bool CHotkeyManager::FromString(const CString& str, UINT& vk, UINT& mod)
{
    vk = 0;
    mod = 0;
    CString s = str;
    s.Trim();
    if (s.IsEmpty())
        return false;

    // 统一按 '+' 或 '-' 拆分为 token（支持:
    //   我们的格式 "Alt+Ctrl+Y"
    //   原版长格式  "Alt + Ctrl + Y"
    //   原版压缩格式 "C-S-R" / "A-C-c" / "W-x"
    //   裸键 "F9" / "Space" / "c"）
    CString tokens[8];
    int nTokens = 0;
    CString cur;
    for (int i = 0; i < s.GetLength(); ++i)
    {
        TCHAR c = s[i];
        if (c == _T('+') || c == _T('-'))
        {
            cur.Trim();
            if (!cur.IsEmpty() && nTokens < 8) tokens[nTokens++] = cur;
            cur.Empty();
        }
        else cur += c;
    }
    cur.Trim();
    if (!cur.IsEmpty() && nTokens < 8) tokens[nTokens++] = cur;
    if (nTokens == 0)
        return false;

    // 最后一段为按键，其余为修饰键
    CString key = tokens[nTokens - 1];
    for (int i = 0; i < nTokens - 1; ++i)
    {
        CString m = tokens[i];
        if (m.CompareNoCase(_T("Ctrl")) == 0 || m.CompareNoCase(_T("Control")) == 0 ||
            m.CompareNoCase(_T("C")) == 0)        { mod |= MOD_CONTROL; continue; }
        if (m.CompareNoCase(_T("Alt")) == 0 ||
            m.CompareNoCase(_T("A")) == 0)        { mod |= MOD_ALT; continue; }
        if (m.CompareNoCase(_T("Shift")) == 0 ||
            m.CompareNoCase(_T("S")) == 0)        { mod |= MOD_SHIFT; continue; }
        if (m.CompareNoCase(_T("Win")) == 0 ||
            m.CompareNoCase(_T("W")) == 0 ||
            m.CompareNoCase(_T("M")) == 0)        { mod |= MOD_WIN; continue; }
        return false;   // 未知修饰键
    }

    return ParseKeyName(key, vk);
}
