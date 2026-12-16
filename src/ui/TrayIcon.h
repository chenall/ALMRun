// TrayIcon.h - 系统托盘图标（C2）
#pragma once

#include "stdafx.h"

// 托盘回调消息（由主窗口处理 lParam: 鼠标事件）
#define WM_ALMRUN_TRAY (WM_APP + 40)

// 托盘菜单项 ID
enum TrayMenuId
{
    IDM_TRAY_SHOW   = 0x2001,
    IDM_TRAY_CMDMGR,
    IDM_TRAY_CONFIG,
    IDM_TRAY_REFRESH,
    IDM_TRAY_EXIT,
};

class CTrayIcon
{
public:
    CTrayIcon() {}
    ~CTrayIcon() { Remove(); }

    // 添加托盘图标
    bool Add(HWND hWnd, HICON hIcon, LPCTSTR tip);
    // 移除
    void Remove();
    // 是否已添加（供 ApplyConfig 判断显隐切换）
    bool IsAdded() const { return m_added; }

    // 弹出托盘右键菜单，返回用户点击的菜单项 ID（0 表示未选择）
    int ShowMenu(HWND hWnd);

private:
    HWND m_hWnd = NULL;
    bool m_added = false;
};
