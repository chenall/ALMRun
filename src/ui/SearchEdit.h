// SearchEdit.h - 自绘搜索输入框（B2）
// 采用"透明背景 + 父窗口绘制圆角背景"方案：
// - 父窗口在 WM_CTLCOLOREDIT 中返回空心画刷并设置文字色
// - 保证 EDIT 原生文本/光标/选区与 IME 中文输入完全兼容
#pragma once

#include "stdafx.h"

class CSearchEdit : public CWindowImpl<CSearchEdit>
{
public:
    DECLARE_WND_SUPERCLASS(NULL, _T("EDIT"))

    BEGIN_MSG_MAP(CSearchEdit)
        MSG_WM_SETFOCUS(OnSetFocus)
        MSG_WM_KILLFOCUS(OnKillFocus)
        MESSAGE_HANDLER(WM_KEYDOWN, OnKeyDownMsg)
        MESSAGE_HANDLER(WM_CHAR, OnCharMsg)
    END_MSG_MAP()

    // 创建输入框（无边框、透明、自动横向滚动）
    BOOL CreateSearchEdit(HWND hParent, int x, int y, int w, int h, UINT id)
    {
        // 无边框，背景由父窗口绘制圆角矩形
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                      ES_AUTOHSCROLL | ES_LEFT;
        m_outerRect = CRect(x, y, x + w, y + h);
        return Create(hParent, m_outerRect, NULL, style, 0, id) != NULL;
    }

    // 在给定逻辑矩形内放置输入框：控件高度收缩为字体行高并垂直居中，
    // 使文字视觉居中（EDIT 原生单行文本在过高控件内会偏上显示）。
    // 字体变化后也需重新调用以按新行高收缩。
    void MoveInRect(const CRect& rc)
    {
        m_outerRect = rc;
        ApplyHeight();
    }

    // 设置提示文字（占位符）
    void SetPlaceholder(LPCTSTR text)
    {
        m_placeholder = text;
        if (GetWindowTextLength() == 0)
            Invalidate();
    }

    CString GetPlaceholder() const { return m_placeholder; }

    // 聚焦时父窗口刷新边框光晕
    void NotifyFocusChange(bool focused)
    {
        ::SendMessage(GetParent(), WM_ALMRUN_EDITFOCUS, focused ? 1 : 0, 0);
    }

    // 读取文本（保证 NUL 截断正确）
    BOOL GetTextString(CString& out) const
    {
        int len = GetWindowTextLength();
        if (len <= 0)
        {
            out.Empty();
            return TRUE;
        }
        ::GetWindowText(m_hWnd, out.GetBuffer(len + 1), len + 1);
        out.ReleaseBuffer();
        return TRUE;
    }

    // 设置事件掩码（启用 EN_CHANGE 等通知）
    void SetEventMask(DWORD mask)
    {
        ::SendMessage(m_hWnd, EM_SETEVENTMASK, 0, mask);
    }

    // ---- Tab 参数模式（原版兼容）：----
    // 按 Tab 后命令名 + ">>" 填入输入框，m_argPos 指向参数起点（">>" 之后）。
    // 后续输入为参数，回车执行"命令+参数"。-1 表示非参数模式。
    int  GetArgPos() const { return m_argPos; }
    void SetArgPos(int pos) { m_argPos = pos; }
    void ResetArgMode() { m_argPos = -1; }

    // 空格键启动开关（由父窗口按配置 spaceKey 设置）
    void SetSpaceLaunch(bool on) { m_spaceLaunch = on; }
    // 设置文本选区（Edit 用 EM_SETSEL；CWindow 基类无 SetSel 封装）
    void SetSelRange(int start, int end)
    {
        ::SendMessage(m_hWnd, EM_SETSEL, (WPARAM)start, (LPARAM)end);
    }

    // 设置文字左右边距（EM_SETMARGINS，单位像素）：避免输入文字/光标贴边
    void SetMargins(int left, int right)
    {
        ::SendMessage(m_hWnd, EM_SETMARGINS,
                      EC_LEFTMARGIN | EC_RIGHTMARGIN,
                      MAKELONG(left, right));
    }

    // 按当前字体行高收缩控件高度并在逻辑矩形内垂直居中
    void ApplyHeight()
    {
        if (!m_hWnd)
            return;
        HDC dc = ::GetDC(m_hWnd);
        HFONT f = (HFONT)::SendMessage(m_hWnd, WM_GETFONT, 0, 0);
        HFONT of = (HFONT)::SelectObject(dc,
                    f ? f : (HFONT)::GetStockObject(SYSTEM_FONT));
        TEXTMETRIC tm;
        ::GetTextMetrics(dc, &tm);
        ::SelectObject(dc, of);
        ::ReleaseDC(m_hWnd, dc);
        // 行高减 1：EDIT 单行文字在此控件高度下视觉居中（实测 tmHeight=24→23 最佳）
        int lineH = tm.tmHeight - 1;
        if (lineH < 20) lineH = 20;   // 下限保护，避免文字被裁
        int outerH = m_outerRect.Height();
        if (lineH > outerH) lineH = outerH;
        int useY = m_outerRect.top + (outerH - lineH) / 2;
        ::SetWindowPos(m_hWnd, NULL, m_outerRect.left, useY,
                       m_outerRect.Width(), lineH,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }

private:
    CRect   m_outerRect;   // 逻辑显示矩形（控件实际高度收缩后居中于此）
    CString m_placeholder;
    int     m_argPos = -1;    // 参数起点（-1 非参数模式）
    bool    m_spaceLaunch = false;  // 空格键启动选中项（配置 spaceKey）
    HIMC m_hImcPrev = NULL;   // 获得焦点前的 IME 上下文（用于失焦恢复）

    void OnSetFocus(CWindow /*wndOld*/)
    {
        NotifyFocusChange(true);
        // 强制英文输入：断开本编辑框的 IME 上下文
        // （ImmSetConversionStatus 对 Win8+ 的 TSF 输入法无效，断开上下文对所有输入法均生效）
        HIMC hImc = ::ImmGetContext(m_hWnd);
        m_hImcPrev = hImc;
        if (hImc)
        {
            ::ImmAssociateContext(m_hWnd, NULL);
            ::ImmReleaseContext(m_hWnd, hImc);
        }
        SetMsgHandled(FALSE);   // 交由 EDIT 默认处理，保证光标正常
    }
    void OnKillFocus(CWindow /*wndFocus*/)
    {
        NotifyFocusChange(false);
        // 恢复 IME 上下文（中文输入法可再次使用）
        if (m_hImcPrev)
        {
            ::ImmAssociateContext(m_hWnd, m_hImcPrev);
            m_hImcPrev = NULL;
        }
        SetMsgHandled(FALSE);
    }

    // 拦截回车/ESC 的 WM_CHAR（VK_RETURN/VK_ESCAPE 经 TranslateMessage 生成）：
    // 单行 EDIT 收到 WM_CHAR(0x0D) 且父窗口无默认按钮时会自动 MessageBeep 发声
    // （WM_KEYDOWN 已转发父窗口执行，这里消费掉字符避免多余提示音）；
    // 其余字符放行 EDIT 默认处理（正常输入 / IME）。
    LRESULT OnCharMsg(UINT /*uMsg*/, WPARAM wParam, LPARAM /*lParam*/,
                      BOOL& bHandled)
    {
        if (wParam == 0x0D || wParam == 0x1B)
            return 0;   // 已处理（bHandled 保持 TRUE）
        bHandled = FALSE;   // 其他字符放行 EDIT（正常输入 / IME）
        return 0;
    }

    // 当前是否处于中文输入法转换状态（中文时方向键留给候选框选字）
    bool IsImeNative() const
    {
        HIMC hImc = ::ImmGetContext(m_hWnd);
        if (hImc)
        {
            DWORD conv = 0, sentence = 0;
            ::ImmGetConversionStatus(hImc, &conv, &sentence);
            ::ImmReleaseContext(m_hWnd, hImc);
            return (conv & IME_CMODE_NATIVE) != 0;
        }
        return false;
    }

    // 功能键/组合键转发给父窗口（列表导航、启动、隐藏、Ctrl+N、Ctrl+D 等）
    LRESULT OnKeyDownMsg(UINT /*uMsg*/, WPARAM wParam, LPARAM lParam,
                         BOOL& bHandled)
    {
        switch (wParam)
        {
        case VK_UP:
        case VK_DOWN:
            // 中文输入法候选框打开时方向键留给选字，不转发
            if (IsImeNative())
                break;
            // 否则转发给父窗口移动列表选中项
            ::SendMessage(GetParent(), WM_KEYDOWN, wParam, lParam);
            return 0;
        case VK_RETURN:
        case VK_ESCAPE:
        case VK_TAB:
        case VK_F5:
        case VK_F1:      // 关于
        case VK_F2:      // 编辑当前命令
        case VK_INSERT:  // 添加新命令
            ::SendMessage(GetParent(), WM_KEYDOWN, wParam, lParam);
            return 0;   // 已处理
        case VK_SPACE:
            // 空格键启动选中项（原版 SpaceKey）：仅非参数模式且开启时转发给父窗口
            if (m_spaceLaunch && m_argPos < 0 && IsImeNative() == false)
            {
                ::SendMessage(GetParent(), WM_KEYDOWN, wParam, lParam);
                return 0;
            }
            break;   // 否则放行给 EDIT 正常输入（搜索/参数中的空格）
        default:
            // Ctrl 组合检测：双通道互补，覆盖两种按键时序
            if (IsCtrlPressed())
            {
                // 仅转发父窗口会处理的 Ctrl 组合（Ctrl+D 定位 / Ctrl+0..9 启动，含数字键盘）
                bool handledByParent =
                    (wParam == _T('D') || wParam == _T('d')) ||
                    (wParam >= _T('0') && wParam <= _T('9')) ||
                    (wParam >= VK_NUMPAD0 && wParam <= VK_NUMPAD9);
                if (handledByParent)
                {
                    ::SendMessage(GetParent(), WM_KEYDOWN, wParam, lParam);
                    return 0;
                }
            }
            break;
        }
        bHandled = FALSE;   // 其他按键放行给 EDIT 默认处理（正常输入 / Ctrl+C/V/X/A 等）
        return 0;
    }
};
