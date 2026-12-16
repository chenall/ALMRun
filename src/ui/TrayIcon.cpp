// TrayIcon.cpp - 系统托盘实现
#include "stdafx.h"
#include <strsafe.h>
#include "TrayIcon.h"
#include "AppMessages.h"

bool CTrayIcon::Add(HWND hWnd, HICON hIcon, LPCTSTR tip)
{
    m_hWnd = hWnd;
    NOTIFYICONDATA nid = { sizeof(nid) };
    nid.hWnd = hWnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_ALMRUN_TRAY;
    nid.hIcon = hIcon;
    if (tip && *tip)
    {
        StringCchCopy(nid.szTip, _countof(nid.szTip), tip);
    }
    m_added = (::Shell_NotifyIcon(NIM_ADD, &nid) != FALSE);
    DbgLog(_T("[TRAY] NIM_ADD result=%d\n"), m_added ? 1 : 0);

    // 用 VERSION_3（Win2000+ 通用）：右键回调 lParam 为事件类型 WM_RBUTTONUP
    // 不用 VERSION_4：其右键回调 WM_CONTEXTMENU 的 lParam 是屏幕坐标，无法用事件 ID 匹配
    if (m_added)
    {
        NOTIFYICONDATA nidv = { sizeof(nidv) };
        nidv.hWnd = hWnd;
        nidv.uID = 1;
        nidv.uVersion = NOTIFYICON_VERSION;   // = 3
        BOOL okVer = ::Shell_NotifyIcon(NIM_SETVERSION, &nidv);
        DbgLog(_T("[TRAY] NIM_SETVERSION(3) result=%d\n"), okVer ? 1 : 0);
    }
    return m_added;
}

void CTrayIcon::Remove()
{
    if (m_added && m_hWnd)
    {
        NOTIFYICONDATA nid = { sizeof(nid) };
        nid.hWnd = m_hWnd;
        nid.uID = 1;
        ::Shell_NotifyIcon(NIM_DELETE, &nid);
        m_added = false;
    }
}

int CTrayIcon::ShowMenu(HWND hWnd)
{
    DbgLog(_T("[TRAY] ShowMenu enter\n"));
    HMENU hMenu = ::CreatePopupMenu();
    ::AppendMenu(hMenu, MF_STRING, IDM_TRAY_SHOW,   _T("显示主界面(&S)"));
    ::AppendMenu(hMenu, MF_STRING, IDM_TRAY_CMDMGR, _T("命令管理器(&M)..."));
    ::AppendMenu(hMenu, MF_STRING, IDM_TRAY_CONFIG, _T("参数配置(&O)..."));
    ::AppendMenu(hMenu, MF_SEPARATOR, 0, NULL);
    ::AppendMenu(hMenu, MF_STRING, IDM_TRAY_REFRESH, _T("刷新命令(&R)"));
    ::AppendMenu(hMenu, MF_SEPARATOR, 0, NULL);
    ::AppendMenu(hMenu, MF_STRING, IDM_TRAY_EXIT,   _T("退出(&X)"));

    POINT pt;
    ::GetCursorPos(&pt);
    ::SetForegroundWindow(hWnd);

    int cmd = (int)::TrackPopupMenu(hMenu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
        pt.x, pt.y, 0, hWnd, NULL);
    DbgLog(_T("[TRAY] TrackPopupMenu cmd=%d\n"), cmd);
    ::DestroyMenu(hMenu);
    // 菜单关闭后发送无害消息，确保窗口焦点状态正确（托盘菜单标准做法）
    ::PostMessage(hWnd, WM_NULL, 0, 0);
    return cmd;
}
