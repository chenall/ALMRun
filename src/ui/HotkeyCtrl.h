// HotkeyCtrl.h - 热键录制控件（D4）
// 子类化 Button：点击进入录制，捕获组合键，回调父窗口
#pragma once

#include "stdafx.h"
#include "HotkeyManager.h"
#include "Theme.h"

// 录制完成通知（wParam: vk, lParam: mod）
#define WM_ALMRUN_HOTKEY_RECORDED (WM_APP + 50)

class CHotkeyCtrl : public CWindowImpl<CHotkeyCtrl>
{
public:
    DECLARE_WND_SUPERCLASS(NULL, _T("BUTTON"))

    BEGIN_MSG_MAP(CHotkeyCtrl)
        MSG_WM_LBUTTONDOWN(OnLButtonDown)
        MSG_WM_KEYDOWN(OnKeyDown)
        MSG_WM_SYSKEYDOWN(OnSysKeyDown)
        MSG_WM_SETFOCUS(OnSetFocus)
        MSG_WM_KILLFOCUS(OnKillFocus)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MSG_WM_PAINT(OnPaint)
    END_MSG_MAP()

    BOOL CreateHotkeyCtrl(HWND hParent, int x, int y, int w, int h, UINT id)
    {
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
        CRect rc(x, y, x + w, y + h);
        return Create(hParent, rc, NULL, style, 0, id) != NULL;
    }

    void SetHotkey(UINT vk, UINT mod)
    {
        m_vk = vk; m_mod = mod;
        UpdateText();
    }
    void GetHotkey(UINT& vk, UINT& mod) const { vk = m_vk; mod = m_mod; }

    bool IsRecording() const { return m_recording; }

private:
    UINT m_vk = 0, m_mod = 0;
    bool m_recording = false;
    CString m_lastText;

    void UpdateText()
    {
        if (m_vk)
        {
            CString s = CHotkeyManager::ToString(m_vk, m_mod);
            SetWindowText(s);
        }
        else
        {
            SetWindowText(_T("点击设置..."));
        }
    }

    void BeginRecord()
    {
        m_recording = true;
        CString tmp;
        GetWindowText(tmp);
        m_lastText = tmp;
        SetWindowText(_T("按下组合键..."));
        SetFocus();
        Invalidate();
    }

    void FinishRecord(UINT vk, UINT mod)
    {
        m_recording = false;
        m_vk = vk; m_mod = mod;
        UpdateText();
        ::SendMessage(GetParent(), WM_ALMRUN_HOTKEY_RECORDED,
                      (WPARAM)m_vk, (LPARAM)m_mod);
    }

    void CancelRecord()
    {
        m_recording = false;
        SetWindowText(m_lastText);
    }

    // 组合修饰键状态
    UINT CurrentMods()
    {
        UINT mod = 0;
        if (::GetAsyncKeyState(VK_CONTROL) & 0x8000) mod |= MOD_CONTROL;
        if (::GetAsyncKeyState(VK_MENU)    & 0x8000) mod |= MOD_ALT;
        if (::GetAsyncKeyState(VK_SHIFT)   & 0x8000) mod |= MOD_SHIFT;
        if (::GetAsyncKeyState(VK_LWIN)    & 0x8000) mod |= MOD_WIN;
        if (::GetAsyncKeyState(VK_RWIN)    & 0x8000) mod |= MOD_WIN;
        return mod;
    }

    bool IsModifier(UINT vk)
    {
        return vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT ||
               vk == VK_LWIN || vk == VK_RWIN;
    }

    void OnLButtonDown(UINT /*nFlags*/, CPoint /*pt*/)
    {
        if (m_recording)
            CancelRecord();
        else
            BeginRecord();
    }

    void OnKeyDown(UINT nChar, UINT /*nRepCnt*/, UINT /*nFlags*/)
    {
        if (!m_recording)
        {
            SetMsgHandled(FALSE);
            return;
        }
        if (nChar == VK_ESCAPE) { CancelRecord(); return; }
        if (nChar == VK_TAB || nChar == VK_RETURN) { SetMsgHandled(FALSE); return; }
        if (IsModifier(nChar))
            return;
        // 组合键（需至少一个修饰键，避免单个普通键占用）
        UINT mods = CurrentMods();
        if (mods == 0)
            return;   // 要求带修饰键
        FinishRecord(nChar, mods);
    }

    void OnSysKeyDown(UINT nChar, UINT /*nRepCnt*/, UINT /*nFlags*/)
    {
        if (!m_recording)
        {
            SetMsgHandled(FALSE);
            return;
        }
        if (nChar == VK_ESCAPE) { CancelRecord(); return; }
        if (IsModifier(nChar))
            return;
        UINT mods = CurrentMods();
        if (mods == 0)
            return;
        FinishRecord(nChar, mods);
    }

    void OnSetFocus(CWindow /*wndOld*/) { SetMsgHandled(FALSE); }
    void OnKillFocus(CWindow /*wndFocus*/)
    {
        if (m_recording)
            CancelRecord();
        SetMsgHandled(FALSE);
    }

    BOOL OnEraseBkgnd(CDCHandle /*dc*/) { return TRUE; }

    void OnPaint(CDCHandle /*dc*/)
    {
        CPaintDC dc(m_hWnd);
        CRect rc;
        GetClientRect(&rc);

        CTheme& t = Theme::Get();
        dc.FillSolidRect(&rc, t.bgPanel);
        // 边框（录制时高亮）
        COLORREF border = m_recording ? t.accent : t.border;
        // 注意：WTL 的 CBrush 即 CBrushT<true>（托管型），析构会自动 DeleteObject。
        // 此处不能再手动 ::DeleteObject，否则同一 HBRUSH 被释放两次（每次重绘触发一次）。
        CBrush br;
        br.CreateSolidBrush(border);
        dc.FrameRect(&rc, br);

        // 文本
        CString s;
        GetWindowText(s);
        dc.SetBkMode(TRANSPARENT);
        dc.SetTextColor(m_recording ? t.accentText : t.text);
        CFont font;
        font.CreateFont(-Theme::S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, _T("Microsoft YaHei"));
        dc.SelectFont(font);
        dc.DrawText(s, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
    }
};
